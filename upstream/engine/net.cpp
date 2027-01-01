#include "net.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <utility>
#include <cstdlib>
#include <cstring>

namespace obf::net {

// --- bits ---

void BitWriter::u(uint32_t v, int bits) {
    for (int k = 0; k < bits; ++k, ++n_) {
        if ((n_ & 7) == 0) d_.push_back(0);
        if (v >> k & 1) d_.back() = static_cast<uint8_t>(d_.back() | 1u << (n_ & 7));
    }
}
void BitWriter::s(int32_t v, int bits) {
    u(v < 0 ? 1 : 0, 1);
    u(static_cast<uint32_t>(v < 0 ? -static_cast<int64_t>(v) : v), bits - 1);
}
void BitWriter::f32(float v) {
    uint32_t w;
    std::memcpy(&w, &v, 4);
    u(w, 32);
}
void BitWriter::ufloat(float v, int bits) {
    const double most = static_cast<double>((uint64_t{1} << bits) - 1);
    u(static_cast<uint32_t>(std::lround(std::clamp(static_cast<double>(v), 0.0, 1.0) * most)), bits);
}
void BitWriter::sfloat(float v, int bits) { ufloat((v + 1) / 2, bits); }
void BitWriter::string(const std::string& s) {
    const size_t n = std::min<size_t>(s.size(), 255);
    u(static_cast<uint32_t>(n), 8);
    for (size_t i = 0; i < n; ++i) u(static_cast<uint8_t>(s[i]), 8);
}

uint32_t BitReader::u(int bits) {
    if (static_cast<size_t>(bits) > left()) {
        ok_ = false, at_ = end_;
        return 0;
    }
    uint32_t v = 0;
    for (int k = 0; k < bits; ++k, ++at_) v |= static_cast<uint32_t>(d_[at_ >> 3] >> (at_ & 7) & 1) << k;
    return v;
}
int32_t BitReader::s(int bits) {
    const bool neg = u(1);
    const int32_t v = static_cast<int32_t>(u(bits - 1));
    return neg ? -v : v;
}
float BitReader::f32() {
    const uint32_t w = u(32);
    float v;
    std::memcpy(&v, &w, 4);
    return v;
}
float BitReader::ufloat(int bits) { return static_cast<float>(static_cast<double>(u(bits)) / static_cast<double>((uint64_t{1} << bits) - 1)); }
float BitReader::sfloat(int bits) { return ufloat(bits) * 2 - 1; }
std::string BitReader::string() {
    std::string s(u(8), '\0');
    for (char& c : s) c = static_cast<char>(u(8));
    return ok_ ? s : std::string();
}
void BitReader::skip(size_t bits) {
    if (bits > left()) ok_ = false, at_ = end_;
    else at_ += bits;
}

// --- the query ---

std::string query_status() { return "\\status\\"; }
std::string query_players() { return "\\players\\"; }

bool read_answer(const std::string& packet, ServerInfo& info) {
    if (packet.empty() || packet[0] != '\\') return false;
    std::vector<std::string> part;
    for (size_t at = 1; at <= packet.size();) {
        const size_t next = std::min(packet.find('\\', at), packet.size());
        part.push_back(packet.substr(at, next - at));
        at = next + 1;
    }
    bool any = false;
    auto number = [](const std::string& s) { return std::atoi(s.c_str()); };
    for (size_t i = 0; i < part.size(); i += 2) {
        std::string key = part[i];
        std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const std::string value = i + 1 < part.size() ? part[i + 1] : std::string();
        if (key.empty()) continue;
        any = true;
        if (key == "final") {
            info.final = true;
            continue;
        }
        if (const size_t under = key.rfind('_'); under != std::string::npos && under + 1 < key.size() && std::isdigit(static_cast<unsigned char>(key[under + 1]))) {
            const std::string what = key.substr(0, under);
            const int n = number(key.substr(under + 1));
            const bool players = what == "playername" || what == "team" || what == "score" || what == "kills" || what == "deaths" || what == "ping";
            if (players && n >= 0 && n < 256) {
                if (info.list.size() <= static_cast<size_t>(n)) info.list.resize(static_cast<size_t>(n) + 1);
                ServerPlayer& p = info.list[static_cast<size_t>(n)];
                if (what == "playername") p.name = value;
                else (what == "team" ? p.team : what == "score" ? p.score : what == "kills" ? p.kills : what == "deaths" ? p.deaths : p.ping) = number(value);
                continue;
            }
        }
        info.keys[key] = value;
        if (key == "hostname") info.name = value;
        else if (key == "mapname") info.map = value;
        else if (key == "gametype") info.mode = value;
        else if (key == "gamever") info.version = value;
        else if (key == "gameid") info.mod = value;
        else if (key == "hostport") info.game_port = number(value);
        else if (key == "numplayers") info.players = number(value);
        else if (key == "maxplayers") info.most = number(value);
        else if (key == "tickets1") info.tickets[0] = number(value);
        else if (key == "tickets2") info.tickets[1] = number(value);
        else if (key == "password") info.password = number(value) != 0;
        else if (key == "dedicated") info.dedicated = number(value) != 0;
        else if (key == "sv_punkbuster") info.punkbuster = number(value) != 0;
    }
    return any;
}

// --- the transport ---

namespace {
void put32(Bytes& d, size_t at, uint32_t v) {
    for (int k = 0; k < 4; ++k) d[at + static_cast<size_t>(k)] = static_cast<uint8_t>(v >> (8 * k));
}
uint32_t get32(const uint8_t* d) { return d[0] | d[1] << 8 | d[2] << 16 | static_cast<uint32_t>(d[3]) << 24; }
std::string chars(const uint8_t* d, size_t most) {
    size_t n = 0;
    while (n < most && d[n]) ++n;
    return std::string(reinterpret_cast<const char*>(d), n);
}
}  // namespace

Bytes write(const Packet& p) {
    const size_t size = p.type == kConnect ? 84 : p.type == kAccepted ? 13 : p.type == kDenied ? 16 : p.type == kAcknowledge ? 8 : p.type == kDisconnect ? 524
                        : p.type == kPing ? 13 : p.type == kPong ? 17 : 9 + p.payload.size();
    Bytes d(size, 0);
    const unsigned h = (p.seq & 63u) | (p.ack & 63u) << 6 | (p.type & 15u) << 12;
    d[0] = p.type == kConnect ? 1 : p.id, d[1] = static_cast<uint8_t>(h), d[2] = static_cast<uint8_t>(h >> 8);
    put32(d, 3, p.ackbits);
    switch (p.type) {
        case kConnect:
            put32(d, 8, kTransportVersion), put32(d, 12, 0x64a);  // the second: as recorded, meaning unknown
            std::memcpy(&d[16], p.text.data(), std::min<size_t>(p.text.size(), 63));
            break;
        case kAccepted: d[8] = p.given, put32(d, 9, p.clock); break;
        case kDenied: put32(d, 8, p.reason); break;
        case kDisconnect:
            put32(d, 8, p.reason);
            std::memcpy(&d[12], p.text.data(), std::min<size_t>(p.text.size(), 511));
            break;
        case kPing: put32(d, 8, p.clock), d[12] = p.flag; break;
        case kPong: put32(d, 8, p.echo), put32(d, 12, p.clock), d[16] = p.flag; break;
        case kData:
            d[7] = static_cast<uint8_t>(p.payload.size()), d[8] = static_cast<uint8_t>(p.payload.size() >> 8);
            std::copy(p.payload.begin(), p.payload.end(), d.begin() + 9);
            break;
        default: break;
    }
    return d;
}

bool read(const uint8_t* d, size_t n, Packet& p) {
    if (n < 7) return false;
    const unsigned h = d[1] | d[2] << 8;
    p = Packet{};
    p.id = d[0], p.seq = h & 63, p.ack = h >> 6 & 63, p.type = static_cast<uint8_t>(h >> 12), p.ackbits = get32(d + 3);
    switch (p.type) {
        case kConnect:
            if (n != 84 || get32(d + 8) != kTransportVersion) return false;
            p.text = chars(d + 16, 64);
            return true;
        case kAccepted:
            if (n != 13) return false;
            p.given = d[8], p.clock = get32(d + 9);
            return true;
        case kDenied:
            if (n < 12) return false;
            p.reason = get32(d + 8);
            return true;
        case kAcknowledge: return n == 8;
        case kDisconnect:
            if (n < 12) return false;
            p.reason = get32(d + 8), p.text = chars(d + 12, n - 12);
            return true;
        case kPing:
            if (n != 13) return false;
            p.clock = get32(d + 8), p.flag = d[12];
            return true;
        case kPong:
            if (n != 17) return false;
            p.echo = get32(d + 8), p.clock = get32(d + 12), p.flag = d[16];
            return true;
        case kData:
            if (n < 9 || static_cast<size_t>(d[7] | d[8] << 8) != n - 9) return false;
            p.payload.assign(d + 9, d + n);
            return true;
        default: return false;
    }
}

const char* denied(uint32_t reason) {
    switch (reason) {
        case 2: return "the server is full";
        case 7: return "the server has no free place";
        case 17: return "wrong password";
        case 19: return "this key is in use on the server";        // 19 to 27: the original's own table (GameClient::processReceivedPackets)
        case 20: return "the server did not take the key";
        case 21: return "kicked from the server";
        case 22: return "banned from this server";
        case 23: return "this game's version is too old for the server";
        case 24: return "this game's version is too new for the server";
        case 26: return "disconnected from the server";
        case 27: return "the game's files differ from the server's";  // seen 2026-12-28: a wrong program or level checksum
        case 30: return "only reserved places are left";
        default: return "the server refused";
    }
}

// --- a connection ---

Packet Connection::head(uint8_t type) const {
    Packet p;
    p.id = id_, p.type = type, p.seq = seq_, p.ack = their_, p.ackbits = ackbits_;
    return p;
}

void Connection::open(const std::string& password, uint32_t now) {
    *this = [&] {
        Connection fresh;
        fresh.send = send, fresh.data = data, fresh.report = report;
        return fresh;
    }();
    password_ = password, state_ = kAsking, asked_at_ = heard_at_ = now, asks_ = 1;
    Packet p;
    p.type = kConnect, p.text = password_;
    if (send) send(write(p));
}

void Connection::tick(uint32_t now) {
    clock_ = now;
    if (state_ == kAsking && now - asked_at_ >= 1000) {
        // shortcut: ours, the original's waiting time and number of requests are not in the recording (it was answered at once)
        if (asks_ >= 5) {
            state_ = kClosed, why_ = 0, message_ = "no answer from the server";
            return;
        }
        ++asks_, asked_at_ = now;
        Packet p;
        p.type = kConnect, p.text = password_;
        if (send) send(write(p));
    }
    if (state_ != kOpen) return;
    if (now - heard_at_ >= 15000) {  // shortcut: ours; the server pings every 3 s, so five were missed
        state_ = kClosed, why_ = 0, message_ = "the server fell silent";
        return;
    }
    for (size_t i = 0; i < out_.size();)  // shortcut: ours, the original's waiting time for an acknowledgement is unread
        if (now - out_[i].at >= 1500) {
            const uint8_t s = out_[i].seq;
            out_.erase(out_.begin() + static_cast<long>(i));
            if (report) report(s, false);
        } else ++i;
    if (now - pinged_at_ >= 3000) {  // as recorded: a ping every 3 s from each side
        pinged_at_ = now;
        Packet p = head(kPing);
        p.clock = now, p.flag = sent_data_;
        if (send) send(write(p));
    }
}

void Connection::got(const uint8_t* d, size_t n, uint32_t now) {
    Packet p;
    clock_ = now;
    if (state_ == kIdle || state_ == kClosed || !read(d, n, p)) return;
    if (state_ == kAsking) {
        if (p.type == kAccepted) {
            id_ = p.given, state_ = kOpen, heard_at_ = now, pinged_at_ = now - 3000;
            if (send) send(write(head(kAcknowledge)));
        } else if (p.type == kDenied) {
            state_ = kClosed, why_ = p.reason, message_ = denied(p.reason);
        }
        return;
    }
    heard_at_ = now;
    // every packet's header says which of ours came: the last one's number and a bit for each of the 31 before it
    for (size_t i = 0; i < out_.size();) {
        const unsigned back = (p.ack - out_[i].seq) & 63u;
        const bool came = back < 32 && (p.ackbits >> back & 1);
        const bool gone = !came && back >= 1 && back < 32 && now - out_[i].at >= 250;  // a later one came first: lost (250 ms: ours, for packets that overtake)
        if (came || gone) {
            const uint8_t s = out_[i].seq;
            out_.erase(out_.begin() + static_cast<long>(i));
            if (report) report(s, came);
        } else ++i;
    }
    switch (p.type) {
        case kData: {
            const unsigned ahead = (p.seq - their_) & 63u;
            bool fresh = true;
            if (!any_) any_ = true, their_ = p.seq, ackbits_ = 1;
            else if (ahead == 0) fresh = false;  // the same one again
            else if (ahead < 32) {
                lost_ += ahead - 1;
                ackbits_ = ahead >= 32 ? 1 : ackbits_ << ahead | 1, their_ = p.seq;
            } else {  // an older one, late
                const unsigned back = (their_ - p.seq) & 63u;
                if (back >= 32 || (ackbits_ >> back & 1)) fresh = false;
                else ackbits_ |= 1u << back, lost_ -= lost_ > 0;
            }
            if (fresh && data) data(p.payload);
            break;
        }
        case kPing: {
            Packet a = head(kPong);
            a.echo = p.clock, a.clock = now, a.flag = sent_data_;
            if (send) send(write(a));
            break;
        }
        case kPong: ping_ = static_cast<int>(now - p.echo); break;
        case kDisconnect: state_ = kClosed, why_ = p.reason, message_ = p.text.empty() ? denied(p.reason) : p.text; break;
        default: break;
    }
}

bool Connection::write_data(const Bytes& payload) {
    if (state_ != kOpen || payload.size() > 0xFFFF) return false;
    seq_ = (seq_ + 1) & 63, sent_data_ = true;  // +1 for each data packet, pings carry the last one's
    Packet p = head(kData);
    p.payload = payload;
    if (report) out_.push_back({seq_, clock_});
    if (send) send(write(p));
    return true;
}

void Connection::close(uint32_t reason) {
    if (state_ == kOpen) {
        Packet p = head(kDisconnect);
        p.reason = reason;
        for (int i = 0; i < 3 && send; ++i) send(write(p));  // three times, as the original
    }
    state_ = kClosed, why_ = reason;
}

// --- joining ---

namespace {
struct Md5 {
    uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    void block(const uint8_t* p) {
        static const uint32_t k[64] = {
            0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122,
            0xfd987193, 0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6,
            0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60,
            0xbebfbc70, 0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665, 0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039,
            0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
        static const int r[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
                                  4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
        uint32_t w[16], a = h[0], b = h[1], c = h[2], d = h[3];
        for (int i = 0; i < 16; ++i) w[i] = get32(p + 4 * i);
        for (int i = 0; i < 64; ++i) {
            uint32_t f;
            int g;
            if (i < 16) f = (b & c) | (~b & d), g = i;
            else if (i < 32) f = (d & b) | (~d & c), g = (5 * i + 1) & 15;
            else if (i < 48) f = b ^ c ^ d, g = (3 * i + 5) & 15;
            else f = c ^ (b | ~d), g = (7 * i) & 15;
            const uint32_t x = a + f + k[i] + w[g];
            a = d, d = c, c = b, b = b + (x << r[i] | x >> (32 - r[i]));
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d;
    }
};
}  // namespace

std::string md5_hex(const void* data, size_t n) {
    Md5 m;
    Bytes d(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + n);
    d.push_back(0x80);
    while (d.size() % 64 != 56) d.push_back(0);
    for (int k = 0; k < 8; ++k) d.push_back(static_cast<uint8_t>(static_cast<uint64_t>(n) * 8 >> (8 * k)));
    for (size_t at = 0; at < d.size(); at += 64) m.block(&d[at]);
    static const char hex[] = "0123456789abcdef";
    std::string out;
    for (uint32_t v : m.h)
        for (int k = 0; k < 4; ++k) out += hex[v >> (8 * k + 4) & 15], out += hex[v >> (8 * k) & 15];
    return out;
}

uint32_t file_crc(const uint8_t* d, size_t n) {
    static uint32_t table[256];
    if (!table[1])
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t v = i << 24;
            for (int k = 0; k < 8; ++k) v = v & 0x80000000 ? v << 1 ^ 0x04c11db7 : v << 1;
            table[i] = v;
        }
    uint32_t c = 0xffffffff;
    for (size_t i = 0; i < n; ++i) c = c << 8 ^ table[c >> 24 ^ d[i]];
    return ~c;
}

bool read_challenge(const Bytes& payload, Challenge& c) {
    BitReader r(payload);
    const uint32_t mask = r.u(6);
    if (!(mask & 2) || (mask & 1)) return false;  // events, and no player actions before them (a server sends none)
    const uint32_t count = r.u(8);
    r.u(5), r.u(1);  // the block's number, a flag
    for (uint32_t i = 0; i < count && r.ok(); ++i) {
        const uint32_t id = r.u(7);
        if (id == 26) c.game = r.string(), c.mod = r.string(), c.game2 = r.string();
        else if (id == 27) c.server = r.string();
        else if (id == 20) {
            for (uint8_t& b : c.word) b = static_cast<uint8_t>(r.u(8));
            c.xpack = r.s(32), c.mod_name = r.string();
            for (uint8_t& b : c.extra) b = static_cast<uint8_t>(r.u(8));
            c.there = r.ok();
        } else return c.there;
    }
    return c.there;
}

std::string challenge_text(const Challenge& c, const std::string& key, uint32_t random) {
    // gcd_compute_response: the key's MD5, the random number in hex, the MD5 of key + (random mod 65535) + the word
    const std::string word(reinterpret_cast<const char*>(c.word), strnlen(reinterpret_cast<const char*>(c.word), sizeof c.word));
    char hex[16];
    std::snprintf(hex, sizeof hex, "%.8x", static_cast<unsigned>(random));
    const std::string both = key + std::to_string(random % 0xffff) + word;
    return md5_hex(key.data(), key.size()) + hex + md5_hex(both.data(), both.size());  // 72 letters
}

uint32_t challenge_mix(const Challenge& c) { return get32(c.word); }

Bytes write_challenge_answer(const Challenge& c, const std::string& key, uint32_t random, uint32_t objects_crc, uint8_t block) {
    const std::string answer = challenge_text(c, key, random);
    const uint32_t mix = get32(c.word);  // the two checksums are mixed with the word's first four letters
    BitWriter w;
    w.u(2, 6);  // events only
    w.u(1, 8), w.u(block & 31u, 5), w.u(0, 1);
    w.u(21, 7);
    for (size_t i = 0; i < 73; ++i) w.u(i < answer.size() ? static_cast<uint8_t>(answer[i]) : 0, 8);
    w.u(kProgramCrc ^ mix, 32), w.u(objects_crc ^ mix, 32), w.u(0, 32);  // the third: the original sends what lay on its stack
    w.s(-1, 32);
    for (int i = 0; i < 32; ++i) w.u(0, 8);
    w.u(0, 1);  // PunkBuster's client is not running
    return w.bytes();
}

// --- the master's list ---

std::string master_challenge(const std::string& greeting) {
    static const char kKey[] = "\\secure\\";
    const size_t at = greeting.find(kKey);
    if (at == std::string::npos) return {};
    const size_t from = at + sizeof kKey - 1, to = greeting.find('\\', from);
    return greeting.substr(from, to == std::string::npos ? std::string::npos : to - from);
}

// GameSpy's "secure/validate" answer as its SDK's clients make it (described in Luigi Auriemma's GameSpy papers):
// the word is scrambled with a table shuffled by the game's key, then written in a base-64 alphabet.
std::string master_validate(const std::string& word, const std::string& key, int enctype) {
    if (word.empty() || key.empty()) return {};
    uint8_t table[256];
    for (int i = 0; i < 256; ++i) table[i] = static_cast<uint8_t>(i);
    uint8_t a = 0, b = 0;
    for (int i = 0; i < 256; ++i) {
        a = static_cast<uint8_t>(a + table[i] + static_cast<uint8_t>(key[static_cast<size_t>(i) % key.size()]));
        std::swap(table[a], table[i]);
    }
    a = 0;
    Bytes mixed;
    for (char ch : word) {
        a = static_cast<uint8_t>(a + static_cast<uint8_t>(ch) + 1);
        const uint8_t x = table[a];
        b = static_cast<uint8_t>(b + x);
        const uint8_t y = table[b];
        table[b] = x, table[a] = y;
        mixed.push_back(static_cast<uint8_t>(static_cast<uint8_t>(ch) ^ table[static_cast<uint8_t>(x + y)]));
    }
    while (mixed.size() % 3) mixed.push_back(0);
    if (enctype == 2)
        for (size_t i = 0; i < mixed.size(); ++i) mixed[i] ^= static_cast<uint8_t>(key[i % key.size()]);
    auto letter = [](uint32_t v) -> char { return static_cast<char>(v < 26 ? v + 'A' : v < 52 ? v + 'G' : v < 62 ? v - 4 : v == 62 ? '+' : '/'); };
    std::string out;
    for (size_t i = 0; i < mixed.size(); i += 3) {
        const uint32_t x = mixed[i], y = mixed[i + 1], z = mixed[i + 2];
        out += letter(x >> 2), out += letter((x & 3) << 4 | y >> 4), out += letter((y & 15) << 2 | z >> 6), out += letter(z & 63);
    }
    return out;
}

std::string master_request(const std::string& word, const std::string& game, const std::string& key, int enctype) {
    return "\\gamename\\" + game + "\\enctype\\" + std::to_string(enctype) + "\\validate\\" + master_validate(word, key, enctype) + "\\final\\\\queryid\\1.1\\\\list\\cmp\\gamename\\" + game +
           "\\final\\";
}

bool read_master_list(const std::string& bytes, std::vector<MasterEntry>& out) {
    static const char kEnd[] = "\\final\\";
    out.clear();
    // entries are 6 bytes and may hold any value, so the end is looked for only where an entry would begin
    for (size_t at = 0; at + sizeof kEnd - 1 <= bytes.size(); at += 6) {
        if (!bytes.compare(at, sizeof kEnd - 1, kEnd)) return true;
        if (at + 6 > bytes.size()) break;
        const uint8_t* p = reinterpret_cast<const uint8_t*>(bytes.data()) + at;
        MasterEntry e;
        e.ip = static_cast<uint32_t>(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3], e.port = static_cast<uint16_t>(p[4] << 8 | p[5]);
        out.push_back(e);
    }
    out.clear();
    return false;
}

}  // namespace obf::net

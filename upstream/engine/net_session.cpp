#include "net_session.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <sstream>

namespace obf::net {

namespace {
std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
}  // namespace

std::string key_from_text(const std::string& text) {
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        std::string word, last;
        for (char ch : line + " ") {  // spaces and a carriage return after the key do not hide it
            if (std::isalnum(static_cast<unsigned char>(ch))) word += ch;
            else if (std::isspace(static_cast<unsigned char>(ch)) && !word.empty()) last = word, word.clear();
            else if (std::isspace(static_cast<unsigned char>(ch))) word.clear();
        }
        if (!last.empty()) return last;
    }
    return {};
}

bool content_crc(const std::string& text, const std::string& level, const std::string& mode, uint32_t& crc) {
    // "bf1942/levels/berlin/" -> "berlin"
    std::string lv = lower(level);
    while (!lv.empty() && (lv.back() == '/' || lv.back() == '\\')) lv.pop_back();
    if (const size_t at = lv.find_last_of("/\\"); at != std::string::npos) lv = lv.substr(at + 1);
    // "conquest.con" -> "gpm_cq" (the modes' files and names as the game has them)
    std::string md = lower(mode);
    if (const size_t at = md.find_last_of("/\\"); at != std::string::npos) md = md.substr(at + 1);
    if (const size_t dot = md.find('.'); dot != std::string::npos) md = md.substr(0, dot);
    static const char* const kModes[][2] = {{"conquest", "gpm_cq"}, {"coop", "gpm_coop"}, {"ctf", "gpm_ctf"}, {"tdm", "gpm_tdm"}, {"objectivemode", "gpm_objectivemode"}};
    for (const auto& m : kModes)
        if (md == m[0]) md = m[1];
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream words(line);
        std::string cmd, mod, lvl, mde, num;
        if (!(words >> cmd >> mod >> lvl >> mde >> num) || lower(cmd) != "game.addcontentcrc32") continue;
        if (lower(lvl) != lv || lower(mde) != md) continue;
        crc = static_cast<uint32_t>(std::strtoul(num.c_str(), nullptr, 10));
        return true;
    }
    return false;
}

void Session::open(const std::string& password, uint32_t now) {
    world = World{}, challenge_ = Challenge{};
    queue_.clear(), flying_.clear(), again_.clear(), held_.clear(), waiting_.clear(), late_.clear();
    next_block_ = want_block_ = 0, sent_any_ = false, blocks_sent_ = blocks_again_ = dropped_ = 0;
    acts_.clear(), frame_ = 0, act_new_ = false;
    link.data = [this](const Bytes& d) { payload(d); };
    link.report = [this](uint8_t seq, bool came) {
        const auto it = flying_.find(seq);
        if (it == flying_.end()) return;
        if (!came) again_.push_back(std::move(it->second));
        flying_.erase(it);
    };
    clock_ = now, stage_ = kAsking;
    link.open(password, now);
}

void Session::got(const uint8_t* d, size_t n, uint32_t now) {
    clock_ = now;
    link.got(d, n, now);
    if (stage_ == kAsking && link.state() == Connection::kOpen) {
        // GameClient::createPlayer -> GameEventManager::createPlayerRequest: the name, everything else 0
        Event e(8);
        e.num(0).num(0).num(0).num(0).num(0).num(0).num(0).num(0).num(0).bytes(name.substr(0, 31));
        queue_.push_front(e);
        // Before it, as GameClient::connectToServer does once it has its connection: setConnectionType with the
        // client's stored type, which says ConnectionType to the server. The recorded client says 0 here (and 5 in
        // the game, net_game.cpp).
        // The order is the original's; this port asked for its player first before 2026-12-30.
        queue_.push_front(Event(15).num(0));
        stage_ = kJoining;
    }
    if (link.state() == Connection::kClosed) stage_ = kClosed;
}

void Session::payload(const Bytes& d) {
    Payload p;
    read_payload(d, p);  // what could be read is used: a later section's fault does not take the events with it
    if (p.mask & 2u) {
        // GameEventManager::processReceivedPacket: blocks are numbered 0-31 round and round, and their events are
        // taken in that order; one that comes early waits for those before it.
        const int ahead = (p.block - want_block_) & 31;
        if (ahead >= 16 || held_.count(p.block)) ++dropped_;  // ours: the original takes any number not waiting (a late copy would then wait a whole round)
        else held_[p.block] = p.events;
        for (auto it = held_.find(want_block_); it != held_.end(); it = held_.find(want_block_)) {
            const std::vector<Event> events = std::move(it->second);
            held_.erase(it);
            want_block_ = (want_block_ + 1) & 31;
            waiting_.insert(waiting_.end(), events.begin(), events.end());
        }
    }
    // The original loads the level inside its SetLevel handler: everything the server says meanwhile is taken
    // afterwards, in order, and the load's answer goes out before any answer to those. (Answering the server's
    // DataBaseComplete first made the 1.61 server close the line with reason 27, seen 2026-12-28.)
    while (!waiting_.empty() && stage_ != kLoading) {
        const Event e = std::move(waiting_.front());
        waiting_.pop_front();
        event(e);
    }
    if (stage_ == kLoading) {
        if (late_.size() < 8192) late_.push_back(d);  // ours: a load longer than that loses the oldest states' successors, which the server repeats
        return;
    }
    p.events.clear();
    world.apply(p, d);  // the object updates
}

void Session::event(const Event& e) {
    if (seen) seen(e);
    world.apply(e);
    switch (e.id) {
        case 20: {  // Challenge: the word, the expansion wanted (-1 none), the mod, 8 bytes
            challenge_.there = true;
            const std::string& w = e.f.empty() ? std::string() : e.f[0].b;
            std::memset(challenge_.word, 0, sizeof challenge_.word);
            std::memcpy(challenge_.word, w.data(), std::min(w.size(), sizeof challenge_.word));
            challenge_.xpack = static_cast<int32_t>(e.n(1)), challenge_.mod_name = e.text(2);
            challenge_.game = world.game, challenge_.mod = world.mod, challenge_.server = world.server;
            if (key.empty()) break;  // nothing to answer with: the server will wait and then close
            // GameClient: the answer's letters, the program's and objects.rfa's checksums mixed with the word, a
            // number the original leaves unset, -1, 32 bytes, whether PunkBuster's client runs.
            // shortcut: an expansion's second answer (its own key and archive) is not sent.
            const uint32_t mix = challenge_mix(challenge_);
            Event a(21);
            a.bytes(challenge_text(challenge_, key, random)).num(kProgramCrc ^ mix).num(objects_crc ^ mix).num(0).num(-1).bytes("").num(0);
            say(a);
            break;
        }
        case 8:  // CreatePlayer: the flag is clear on the one that is this client's own
            if (e.n(2) == 0) {
                world.me = static_cast<int>(e.n(3));
                say(Event(17).num(e.n(3)));
            }
            break;
        case 54:  // SetLevel: the caller loads it
            if (stage_ == kJoining || stage_ == kWaiting || stage_ == kIn) stage_ = kLoading;
            break;
        case 52:  // DataBaseComplete
            say(Event(53));
            if (stage_ == kWaiting || stage_ == kLoading) stage_ = kIn;
            break;
        default: break;
    }
}

void Session::loaded(uint32_t crc) {
    if (stage_ != kLoading) return;
    // GameClient (SetLevel): AckEvent(word ^ 0x61314213 ^ (checksum ^ 0x61314213)); the server compares it, mixed
    // back, with its contentCrc32.con (or with what it worked out itself when it has no such file)
    say(Event(2).num(challenge_mix(challenge_) ^ crc));
    stage_ = kWaiting;
    while (!waiting_.empty() && stage_ != kLoading) {  // what the server said during the load
        const Event e = std::move(waiting_.front());
        waiting_.pop_front();
        event(e);
    }
    if (stage_ == kLoading) return;  // the next level already: its load takes these
    const std::vector<Bytes> late = std::move(late_);
    late_.clear();
    for (const Bytes& d : late) {
        Payload p;
        read_payload(d, p);
        p.events.clear();
        world.apply(p, d);
    }
}

void Session::act(const Input& in) {
    if (stage_ != kIn) return;
    // floatToFixed(value, 12 bits, 16): -16..16 onto 0..4095. guessed: rounded down (the original's conversion routine is unread)
    auto fixed = [](float v) {
        const float f = std::clamp(v / 16.0f, -1.0f, 1.0f);
        return static_cast<uint16_t>((f + 1.0f) * 0.5f * 4095.0f);
    };
    Action a;
    a.v[0] = fixed(in.yaw), a.v[1] = fixed(in.pitch), a.v[2] = fixed(in.roll), a.v[3] = fixed(in.throttle), a.v[4] = fixed(in.look_x), a.v[5] = fixed(in.look_y);
    a.w = in.buttons;
    acts_.push_back(a);
    if (acts_.size() > 3) acts_.pop_front();  // PlayerActionManager::add keeps three
    ++frame_, act_new_ = true;
}

void Session::tick(uint32_t now) {
    clock_ = now;
    link.tick(now);
    if (link.state() == Connection::kClosed) {
        stage_ = kClosed;
        return;
    }
    if (link.state() != Connection::kOpen || (sent_any_ && now - sent_at_ < 33)) return;  // one block a frame of 30
    Block b;
    bool again = false, events = true;
    if (!again_.empty()) {
        b = std::move(again_.front()), again_.pop_front(), again = true;
    } else if (!queue_.empty() && flying_.size() < 8) {  // shortcut: ours, the original's limit of unconfirmed blocks is unread
        b.index = next_block_;
        while (!queue_.empty() && b.events.size() < 255) {
            b.events.push_back(queue_.front());
            Payload p;
            p.block = b.index, p.events = b.events;
            if (b.events.size() > 1 && write_payload(p).size() > 1100) {  // shortcut: ours, one datagram's worth
                b.events.pop_back();
                break;
            }
            queue_.pop_front();
        }
        next_block_ = (next_block_ + 1) & 31;
    } else if (act_new_) events = false;
    else return;
    Payload p;
    if (events) p.block = b.index, p.events = b.events;
    if (!acts_.empty() && stage_ == kIn) {  // the actions go in every packet once there are any
        p.actions.assign(acts_.begin(), acts_.end());
        p.first_frame = frame_ - static_cast<int32_t>(acts_.size());
    }
    if (!link.write_data(write_payload(p))) {
        if (events) again_.push_front(std::move(b));
        return;
    }
    sent_any_ = true, sent_at_ = now, act_new_ = false;
    if (!events) return;
    ++blocks_sent_, blocks_again_ += again;
    flying_[link.last_seq()] = std::move(b);
}

void Session::close() {
    link.close();
    stage_ = kClosed;
}

}  // namespace obf::net

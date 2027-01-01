// The original game's network protocol, client side: the server query (GameSpy v1), the game port's transport layer
// and the payload's bit stream. Layouts as docs/formats/network.md has them, from recorded sessions between an
// original 1.61 client and server; nothing here opens a socket (net_udp.h does), so all of it runs in the tests.
// What is not here yet: the payload itself (actions, game events, ghosts), so no game can be joined with this alone.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace obf::net {

using Bytes = std::vector<uint8_t>;

// Least-significant bit first across bytes, multi-byte values little-endian (dice::ref2::io::BitStream).
class BitWriter {
public:
    void u(uint32_t v, int bits);
    void s(int32_t v, int bits);  // a sign bit, then bits - 1 of magnitude
    void f32(float v);
    void ufloat(float v, int bits);  // 0..1 as an integer of 2^bits - 1 steps
    void sfloat(float v, int bits);  // -1..1
    void string(const std::string& s);  // an 8-bit length, then the characters
    const Bytes& bytes() const { return d_; }
    size_t bits() const { return n_; }

private:
    Bytes d_;
    size_t n_ = 0;
};

class BitReader {
public:
    BitReader(const uint8_t* d, size_t bytes, size_t at = 0) : d_(d), end_(bytes * 8), at_(at) {}
    explicit BitReader(const Bytes& d) : BitReader(d.data(), d.size()) {}
    size_t left() const { return end_ - at_; }
    size_t at() const { return at_; }
    bool ok() const { return ok_; }  // false once something was read past the end (it then reads as 0)
    uint32_t u(int bits);
    int32_t s(int bits);
    float f32();
    float ufloat(int bits);
    float sfloat(int bits);
    std::string string();
    void skip(size_t bits);

private:
    const uint8_t* d_;
    size_t end_, at_;
    bool ok_ = true;
};

// --- The server query (UDP, the server's game.gameSpyPort, 23000 by default; a LAN is asked by a broadcast to 22000) ---

struct ServerPlayer {
    std::string name;
    int team = 0, score = 0, kills = 0, deaths = 0, ping = 0;
};
struct ServerInfo {
    std::map<std::string, std::string> keys;  // everything the server said, keys in lower case
    std::string name, map, mode, version, mod;
    int game_port = 0, players = 0, most = 0, tickets[2] = {0, 0};
    bool password = false, dedicated = false, punkbuster = false, final = false;  // final: its last packet has come
    std::vector<ServerPlayer> list;
};
std::string query_status();   // "\status\"
std::string query_players();  // "\players\"
// One answer packet into info (an answer may come in several). False if it is not a query answer.
bool read_answer(const std::string& packet, ServerInfo& info);

// --- The game port's transport ---

enum Type : uint8_t { kConnect = 1, kAccepted = 2, kDenied = 3, kAcknowledge = 4, kDisconnect = 5, kPing = 7, kPong = 8, kData = 15 };
constexpr uint32_t kTransportVersion = 0x1002;

struct Packet {
    uint8_t id = 0;        // byte 0: the connection id the server gave (1 in a connection request)
    uint8_t seq = 0, ack = 0;  // 6 bits each
    uint8_t type = 0;
    uint32_t ackbits = 0;  // one bit for each of the other side's last 32 packets that came
    Bytes payload;         // kData
    uint32_t clock = 0, echo = 0;  // kPing: the sender's clock; kPong: the ping's clock and the sender's; kAccepted: the server's
    uint8_t flag = 0;      // kPing, kPong: 1 once the sender has sent data
    uint8_t given = 0;     // kAccepted: the connection id given
    uint32_t reason = 0;   // kDenied, kDisconnect
    std::string text;      // kConnect: the server's password; kDisconnect: the message
};
Bytes write(const Packet& p);
bool read(const uint8_t* d, size_t n, Packet& p);  // false: not a packet of this layout
inline bool read(const Bytes& d, Packet& p) { return read(d.data(), d.size(), p); }
const char* denied(uint32_t reason);  // what a kDenied reason means, in words

// One client's connection to a server. The caller owns the socket: it hands in what came with got() and sends what
// send() is called with. Clocks are the caller's milliseconds.
class Connection {
public:
    enum State { kIdle, kAsking, kOpen, kClosed };
    std::function<void(const Bytes&)> send;       // a datagram for the server
    std::function<void(const Bytes&)> data;       // a payload that came, each once and in order of arrival
    // What became of a data packet of ours: came (the server's acknowledgement names it) or lost (a later one was
    // acknowledged and it was not, or 1.5 s passed). Reliable senders (the events) send a lost one's content again.
    std::function<void(uint8_t seq, bool came)> report;
    uint8_t last_seq() const { return seq_; }      // the sequence number write_data gave its last packet
    void open(const std::string& password, uint32_t now);
    void got(const uint8_t* d, size_t n, uint32_t now);
    void tick(uint32_t now);                       // asks again, pings, gives up; call every frame
    bool write_data(const Bytes& payload);         // false while not open
    void close(uint32_t reason = 13);              // 13: the player left (the original's own)
    State state() const { return state_; }
    uint32_t why() const { return why_; }          // kClosed: the server's reason, 0 if it fell silent
    const std::string& message() const { return message_; }
    int ping_ms() const { return ping_; }          // the last ping's way there and back, -1 before the first
    uint8_t id() const { return id_; }
    // The other side's packets, for the caller's bookkeeping
    unsigned lost() const { return lost_; }        // sequence numbers of the server's that never came

private:
    Packet head(uint8_t type) const;
    State state_ = kIdle;
    std::string password_, message_;
    uint8_t id_ = 0, seq_ = 0, their_ = 0;
    bool any_ = false, sent_data_ = false;
    uint32_t ackbits_ = 0, asked_at_ = 0, heard_at_ = 0, pinged_at_ = 0, why_ = 0;
    int asks_ = 0, ping_ = -1;
    unsigned lost_ = 0;
    struct Out {
        uint8_t seq;
        uint32_t at;
    };
    std::vector<Out> out_;  // our data packets not yet reported on
    uint32_t clock_ = 0;    // the caller's clock at the last got() or tick()
};

// --- Joining: the server's first events and the client's answer (GameClient::handleGameEventManagerEvent) ---

std::string md5_hex(const void* d, size_t n);
uint32_t file_crc(const uint8_t* d, size_t n);  // Crc32::calcFileCheckSum: polynomial 04C11DB7, high bit first, all ones in and out
// The checksum a 1.61 server expects for the game's program: the Windows dedicated server (19 Oct 2004) compares
// with A14AAC64 (read from its data, 2026-12-28); the Mac client sends ABE75410, which that server refuses (reason 27).
constexpr uint32_t kProgramCrc = 0xA14AAC64;

struct Challenge {
    bool there = false;
    std::string game, mod, game2, server;  // ServerInfo and ServerInfo2
    uint8_t word[10] = {};                 // the challenge: a word of letters and its end
    int32_t xpack = -1;                    // not -1: a second answer for an expansion is wanted
    std::string mod_name;
    uint8_t extra[8] = {};
};
// A payload's events, as far as they are the three a server begins with. False if the payload has no event section
// or another event comes first (it then stops there).
bool read_challenge(const Bytes& payload, Challenge& c);
// The answer's 72 letters, and the number both checksums (and the level acknowledgement) are mixed with: the word's
// first four letters, low byte first.
std::string challenge_text(const Challenge& c, const std::string& key, uint32_t random);
uint32_t challenge_mix(const Challenge& c);
// The payload that answers: one event block with ChallengeResponse. key: the CD key as the registry has it (no dashes);
// random: any number (the original takes its clock's); objects_crc: file_crc of Mods/BF1942/Archives/objects.rfa.
Bytes write_challenge_answer(const Challenge& c, const std::string& key, uint32_t random, uint32_t objects_crc, uint8_t block);

// --- The master server's list (GameSpy's 2002 protocol, TCP 28900; docs/formats/network.md) ---

// The master speaks first: "\\basic\\\\secure\\<word>". Empty: that was not it.
std::string master_challenge(const std::string& greeting);
// GameSpy's answer to the word, made with the game's own key ("validate"). enctype 0: the list comes plain.
std::string master_validate(const std::string& word, const std::string& game_key, int enctype = 0);
// What the client then sends: who it is, the answer, and the request for the packed list of one game.
std::string master_request(const std::string& word, const std::string& game = "bfield1942", const std::string& game_key = "HpWx9z", int enctype = 0);
struct MasterEntry {
    uint32_t ip = 0;    // host byte order
    uint16_t port = 0;  // the server's query port
};
// A plain (enctype 0) packed list: 6-byte entries, then "\\final\\". False while the end has not come yet.
bool read_master_list(const std::string& bytes, std::vector<MasterEntry>& out);

}  // namespace obf::net

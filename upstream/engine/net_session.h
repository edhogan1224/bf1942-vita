// A client's part in joining a server and staying in its game: the original's GameClient and GameEventManager as
// far as the network sees them (read from the Mac client and the Linux server; docs/formats/network.md, "Joining").
//
// The order, each step an event in a numbered, reliable block:
//   client: CreatePlayer with its name (the server makes the player; it must exist before the answer below)
//   server: ServerInfo, ServerInfo2, Challenge        client: ChallengeResponse (net.h)
//   server: CreatePlayer naming this client's player  client: CreatePlayerAck
//   server: SetLevel (level and game mode)            client: loads it, then Ack with the level's content checksum
//   server: DataBaseComplete                          client: DataBaseCompleteAck
// The caller owns the socket and the clock, as with Connection, and loads the level when asked.
#pragma once

#include <deque>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "net_events.h"

namespace obf::net {

// The checksum a server wants for a level and game mode: the line "game.addContentCrc32 <mod> <level> <mode> <n>" of
// the game's own Mods/<mod>/contentCrc32.con. text: that file; level: "berlin" or the path "bf1942/levels/berlin/";
// mode: "GPM_CQ" or the mode's file "conquest.con". False if the file has no such line.
bool content_crc(const std::string& text, const std::string& level, const std::string& mode, uint32_t& crc);
// The key out of the owner's key file: the last word of its first line that has one, letters and digits only
// (the dashes go). Empty: none there. The key itself is never sent; see Session::key.
std::string key_from_text(const std::string& text);

class Session {
public:
    enum Stage {
        kIdle,
        kAsking,    // the connection is asked for
        kJoining,   // open: the player is asked for, the challenge answered
        kLoading,   // the server named its level: the caller loads it and calls loaded()
        kWaiting,   // loaded and said so: the server sends what is in the level
        kIn,        // the server's objects are all here: in the game (not yet spawned)
        kClosed
    };
    Connection link;  // set link.send before open(); data and report are this class's
    World world;
    std::string name = "Player";  // 31 letters at most
    std::string key;              // the CD key as the registry has it (no dashes); never sent itself
    uint32_t objects_crc = 0;     // file_crc of Mods/BF1942/Archives/objects.rfa
    uint32_t random = 1;          // any number, for the challenge answer (the original takes its clock's)
    std::function<void(const Event&)> seen;  // every event of the server's, in the server's order (for the caller's log)

    void open(const std::string& password, uint32_t now);
    void got(const uint8_t* d, size_t n, uint32_t now);
    void tick(uint32_t now);                 // sends what is waiting (one data packet at most), pings, gives up
    void loaded(uint32_t content_crc);       // kLoading: the level is loaded
    void say(const Event& e) { queue_.push_back(e); }  // an event for the server, in the next block
    // In the game (GameClient::setTeam, setSpawnGroup, changeKit): the team (1 Axis, 2 Allies), then where and as what
    // to come in. group: a spawn group of that team, from 1 (0 takes the choice back); kit: 0-4 in the team's order.
    // The server brings the player in with its next spawn wave.
    void team(int t) { say(Event(57).num(t).num(0)); }
    void spawn(int group, int kit) { say(Event(47).num(group).num(kit)); }
    void line(int kind) { say(Event(15).num(kind)); }  // ConnectionType, 0 to 6: the recorded client says 5 once in the game
    static constexpr float kLookDegrees = 3;  // a soldier turns so far for one unit of look, an action (measured: 10 units 30.0, 660 units 1980)
    // What the player presses, 30 times a second (GameClient::updatePlayers): six values of -16 to 16 and the
    // buttons. Each packet carries the last three, so one lost packet loses none.
    struct Input {
        float yaw = 0, pitch = 0, roll = 0, throttle = 0, look_x = 0, look_y = 0;  // c_PIYaw ... c_PIMouseLookY
        uint32_t buttons = 0;                                                      // bit n: input 8 + n (kFire ...)
    };
    enum Button : uint32_t {  // the original's PlayerInputMap, numbers 8 to 39
        kFire = 1u << 0, kAction = 1u << 1, kUse = 1u << 2, kMouseLook = 1u << 3, kWalk = 1u << 4, kRun = 1u << 5,
        kSelect1 = 1u << 6,  // kSelect1 << n: weapon place n + 1 (to 9)
        kAltFire = 1u << 15, kReload = 1u << 16, kDrop = 1u << 17, kCameraMode = 1u << 18, kCamera = 1u << 19, kLie = 1u << 20, kCrouch = 1u << 21,
    };
    void act(const Input& in);               // kIn: one frame's input
    int32_t frame() const { return frame_; } // the number the next action gets
    void close();
    Stage stage() const { return stage_; }
    const Challenge& challenge() const { return challenge_; }
    unsigned blocks_sent() const { return blocks_sent_; }
    unsigned blocks_again() const { return blocks_again_; }   // sent again after a loss
    unsigned blocks_dropped() const { return dropped_; }      // the server's, come twice or far out of order

private:
    void payload(const Bytes& d);
    void event(const Event& e);
    struct Block {
        int index = 0;
        std::vector<Event> events;
    };
    Stage stage_ = kIdle;
    Challenge challenge_;
    std::deque<Event> queue_;          // not yet sent
    std::map<uint8_t, Block> flying_;  // sent, by the data packet's sequence number, until the server says it came
    std::deque<Block> again_;          // lost: sent again under the same block number, before anything new
    std::map<int, std::vector<Event>> held_;  // the server's blocks that came before an earlier one
    std::deque<Event> waiting_;  // the server's events not taken yet: those that came while the level loads
    std::vector<Bytes> late_;     // the packets whose object states wait for the same
    int next_block_ = 0, want_block_ = 0;
    uint32_t sent_at_ = 0, clock_ = 0;
    bool sent_any_ = false;
    std::deque<Action> acts_;  // the last three actions
    int32_t frame_ = 0;        // ActionBuffer: +1 with each action
    bool act_new_ = false;
    unsigned blocks_sent_ = 0, blocks_again_ = 0, dropped_ = 0;
};

}  // namespace obf::net

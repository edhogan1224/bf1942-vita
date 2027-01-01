# Network (roadmap E0, research in progress)

Status: **two client/server sessions recorded (2026-11-10, 5 min; 2026-11-13, 14 min with three rounds, vehicles and deaths, plus the server's XML event log). Discovery and query protocols identified; the game transport layer decoded and checked on every packet of the recording (`tools/bfnet.py`); payload structure read from the Mac client decompilation and checked on the second recording: every action, game event and ghost section is walked to its last byte.** Goal and rules: [ADR 0005](../architecture/adr/0005-network-compatibility.md).

## Programs

| Program | Notes |
|---|---|
| `BF1942.exe` | client; the maintainer's install is a community-patched v1.61 (window title "Ver: Henk, 23 Feb. 2022") |
| `BF1942_w32ded.exe` | dedicated server; `DedicatedServer.exe` (GUI launcher) starts it with `+game <mod> +restart 1 +dedicated 1` |
| `pb/` | PunkBuster (`pbcl.dll`, `pbsv.dll`); off in the maintainer's `ServerSettings.con` (`game.serverPunkBuster 0`) |

## Observed (2026-11-10, Berlin conquest, client and server on one Windows machine)

- The server reads `Mods/<mod>/Settings/ServerSettings.con` and `MapList.con` at start; `+config` / `+mapList` on its command line were ignored. `game.serverPort` sets the game port (14567 by default; 14570 tested).
- Server sockets: UDP game port on all interfaces; on one interface address only (here the WSL virtual adapter): the GameSpy query port (`game.gameSpyPort`, 23000 when 0) and the ASE port, game port + 123 (14690, 14693). `game.gameSpyLANPort` 23005 opened no socket.
- The client's command line builds `+joinServer <ip>:<port> +isInternet 0|1` (strings in the exe). With `+joinServer` pointing at a relay, the client still reached the server **directly**, even with the server on a non-default port: it apparently finds LAN servers through the query port and connects to the address and port the server reports.
- Connecting twice with the same CD key after killing a client gives "CD KEY IN USE" until the server is restarted: the server keeps the old session.

- Second attempt: server on game port 14570 with its query on 23006, relays on 23000 (query, rewriting the reported port) and 14567 (game) on all interfaces. The client again loaded the server's level without sending a single packet to either relay: it neither queries port 23000 nor uses the `+joinServer` address.

## Third attempt (2026-11-10, maintainer present)

How it was captured:
- **Elevated `pktmon`:** it records only the client's LAN broadcasts. Client and server on one machine talk over loopback, which `pktmon` does not see.
- **What worked:** a UDP relay inside WSL. WSL is a separate virtual machine, so its address is a real network hop. The client joined with `+joinServer <WSL address>:14567`, the relay forwarded to the server on the Windows host and logged every datagram.
- **Why the earlier relays failed:** they sat on Windows addresses (a second loopback address, the query port), not on a reachable separate host.
- **Where the recording is:** it stays outside the repository, because it carries the player's name and CD-key hash.

**LAN discovery.** The client broadcasts the GameSpy (v1) query `\status\` to the UDP broadcast address, port 22000, about every second. *Unverified which port:* the 1.61 Linux dedicated server started with `+dedicated 1` and no public address binds its query socket to 255.255.255.255:23000 and answers a `\status\` broadcast sent there (seen 2027-01-01), and nothing of it listens on 22000. `engine/net_browser.h` therefore asks both ports.

**Query protocol.** The server answers GameSpy queries on `game.gameSpyPort` (23000 when 0).

| Query | Answer (backslash-separated key/value pairs) |
|---|---|
| `\status\` | `gamename bfield1942`, `gamever v1.61`, `hostname`, `hostport`, `mapname`, `gametype conquest`, `numplayers`, `maxplayers`, `tickets1/2`, `password`, `dedicated`, server options (`spawn_wave_time`, `soldier_friendly_fire`, …) |
| `\players\` | per player N: `playername_N`, `keyhash_N`, `team_N`, `score_N`, `kills_N`, `deaths_N`, `ping_N`; `teamname_0/1`; ends with `\final\\queryid\<n>.1` |

**Master server (internet server list).** GameSpy 2002 SDK. **Unverified:** taken from keowu's reverse engineering of BF1942 v1.61 ([references.md](../references.md)), not yet seen in our captures. GameSpy's own master (`master.gamespy.com`) is gone. That is why the original client's internet list is empty, while servers joined by address still work.

1. The client opens TCP port 28900 on the master. The master speaks first: `\basic\\secure\<challenge>`.
2. The client sends its query: `gamename bfield1942`, `gamever`, `location 0`, `validate <response>`, `enctype 2`, `\final\`, `queryid 1.1`. Then it sends the list request for `bfield1942`. The validate response is computed from the challenge and a secret key per game held in the executable; algorithm and key are open (see Luigi Auriemma's GameSpy papers).
3. The master answers with one buffer of at most 2,047 bytes, encrypted with **enctype 2** (GameSpy's "GOA": per-session XOR keys and shuffle rounds).
   - The first byte XOR `0xEC` is non-zero. Zero means the master refused.
   - Once decrypted, the buffer holds a header (13 bytes in keowu's parser, `0x13` in his paper's text), then 6-byte entries (IPv4 address and port, network byte order), then `\final\`.
   - The ports in keowu's sample are 23000, so the entries name each server's **query port**, not its game port.
4. The client sends `\status\` over UDP to every entry. It shows the server's answer and drops servers whose `gamever` differs from its own.

How a server registers with the master (heartbeat) is not covered by that research. GameSpy v1 servers usually send UDP heartbeats to port 27900, but that is unverified for BF1942. For E2 there are two routes: a master of our own, which needs enctype 2 and the validate algorithm, or a community master that already speaks the protocol.

**CD-key hash.** `keyhash` (in `\players\` answers and in the client's first data packets) is the MD5 of the CD key, in hex; the key itself is in the registry. The duplicate-key check compares these hashes, so the same key twice on one server blocks the second player. Our recording confirms the blocking; the MD5 claim comes from keowu's paper.

**Game traffic.** UDP on the game port. Rates in the recording:

| Phase | Packets |
|---|---|
| Connect | one 84-byte connection request (first byte 01), one type-2 / type-4 exchange, then pings and the first data packets |
| Keep-alive | a ping every 3 s from each side (13 bytes), answered by a pong (17 bytes) |
| Play | client about 30 data packets/s, mostly 54 bytes; server about 20/s, mostly 72 bytes, up to 587 |
| 5 minutes in total | client 8,863 packets / 468 KB; server 5,844 / 675 KB |

### Transport (checked on all 14,707 packets of the recording)

Little-endian. Byte 0: `01` in the connection request; otherwise, per the received spec (references.md), the connection id the server gave the client (0 for the only client of the recording, so a fixed `00` here; two clients would settle it).

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | connection id (`00` in the recording) |
| 1 | 2 | bits 0–5 sequence (+1 per data packet, wraps at 64); bits 6–11 acknowledgement: the last sequence received from the other side; bits 12–15 type |
| 3 | 4 | received bitmask: one bit per recent packet from the other side (`ffffffff` once 32 have arrived; `01`, `03`, `07` … at the start) |
| 7 | … | by type, below |

| Type | Rest of the packet |
|---|---|
| 15 data | u16 payload length (always the bytes that follow), payload |
| 7 ping | u8 padding, u32 sender's clock (ms), u8 flag (1 once the sender has sent data; 0 in the very first) |
| 8 pong | u8 padding (the server leaves 5 there, the client junk), u32 the ping's clock echoed, u32 own clock (ms), u8 flag |
| 2 accepted (13 bytes, server) | u8 padding, u8 the connection id given (0), u32 server clock (ms; 12,650, the clock its next ping carries) |
| 4 acknowledge (8 bytes, client) | header only; byte 0 is the id received |
| 5 disconnect (524 bytes) | u8 padding, u32 reason (13 both ways when the client quits), 512 bytes of NUL-terminated message (empty; the client's copy carries junk after the NUL); sent three times each way |
| 3 denied (16 bytes) | u32 reason at 8 (received spec: 2 full, 7 no free id, 17 wrong password, 22 banned, 23 / 24 version too old / new, 30 reserved slots); 17 seen on a public server 2027-01-01 |

Connection request (type 1, 84 bytes): header with sequence and acknowledgements 0, u8 padding, u32 transport version `0x1002` at 8, a u32 at 12 (`0x64a`, meaning unknown), the server password at 16 (64 bytes, NUL-terminated; empty here, junk after the NUL), a 4-character reconnect password at 80 (empty). Layouts from the received spec, each field checked on the recording.

Every data packet in the recording had the next sequence number (no loss on one machine); 89 of 14,163 acknowledgements lagged the latest packet sent, the ones in flight. Pings and pongs do not advance the sequence.

### Payload

Read from the symbol-named Mac client decompilation ([references.md](../references.md): `dice::ref2::io::BitStream`, `dice::bf::ClientConnection`, the stream managers) and decoded by `tools/bfnet.py` `payload`. **Checked on the 2026-11-13 recording:** all 24,223 client action payloads and all 15,924 ghost-only server payloads end in their last byte, with no decoding error; field meanings inside the sections stay unverified unless stated.

**Bit stream.** Least-significant bit first, multi-byte values little-endian. Signed integers are a sign bit then an (n − 1)-bit magnitude. Unsigned floats are an n-bit integer divided by 2ⁿ − 1, signed floats that times 2 minus 1. A unit quaternion is a sign bit for w, then x, y, z as signed floats; w is rebuilt. Strings are an 8-bit length and 8-bit characters at any bit offset.

**Vectors.** A full vector is three 32-bit floats. A compressed vector is a 2-bit mode: 0 = full vector; 1–3 = three signed integers of a width taken from an engine table (values not in the decompilation, open), times a scale, plus a base vector set by the reader (the stream's compression vector).

**Packet.** An optional u32 (only on connections with a flag set; not seen yet), then a **6-bit mask** of the stream managers that wrote into the packet, then their sections in id order:

| Id | Manager | Section |
|---|---|---|
| 0 | PlayerAction (client → server) | u4 count; if any, s32 frame of the first action; per action six u12 values and a u32 (meaning open) |
| 1 | GameEvent (reliable) | u8 count, u5 block index, a flag; per event a 7-bit event id, then the event's own fields (see [Game events](#game-events)) |
| 2 | Ghost (server → client) | u32 server tick, u8 entry count, a flag; when set the player's **control object state**; then the entries |
| 3 | Download | open |

So the client's 11 constant bits are mask 1, count 3 and the sign of the first frame: each client packet carries three actions. Server prefix 4 is ghosts only (ordinary updates), 6 is events and ghosts, 2 events only.

The server tick counts at 30 Hz from the start of each round: it reached 9,001 at the end of each 5-minute round and restarted at 0.

**Control object state** (the player's own soldier or vehicle): u12 bit length of the rest, s32, a flag, a compressed vector with scale 1 (mode 0 puts the full position at bit 94 of an ordinary update, the floats seen in the recording), then a u16 networkable id and its state (not walked; the length skips it).

**Ghost entries:** u2 kind, u16 networkable id. Kind 0: nothing more. Kind 1: a flag and a u11 bit length, then the object's update (read by its networkable; skipped by the length). Kind 3: the ghost is removed. Kind 2: invalid.

### Ghost updates (in progress)

What a kind-1 ghost entry carries, from the Mac client (`NetworkManager::setNetUpdate`, the `*Networkable::setNetUpdate` readers). `bfnet.py` decodes players, the score and spawn managers, soldiers, whole vehicles (Berlin's layouts), stationary MGs, grenades, flags and kits; other objects are still skipped by their length.

- An object is a **descriptor**: a list of unique net properties, each served by one or more networkable components (soldier, engine, firearms, rotational bundle, spring, kit, projectile, control point…). For each property the reader rewinds to the property's first bit, and every component sharing it reads from there; the next property starts where they stopped.
- Each component starts with its own state mask and reads only the fields whose bit is set. Positions are compressed vectors relative to the stream's compression vector (reset at the start of the ghost section, set to the player's position by the control object state). Their scale comes from the reader: 0.001 for soldier positions, so mode 2 reaches ±32.8 m and mode 3 ±2 m around the player.
- **Soldier** (`BFSoldierNetworkable`): u14 mask, a flag, then by mask bit. **Checked:** 180 soldier updates of the recording read exactly their declared length, and the own soldier's decoded position matches the control position (0 m at spawn) and the server log's death spot:

  | Bit | Field |
  |---|---|
  | 0x1 | position, compressed vector, scale 0.001 |
  | 0x4 | rotation, unit quaternion with 16-bit components |
  | 0x2 | velocity, compressed vector, scale 0.001 |
  | 0x200, 0x400 | two vectors, scale 0.0001 |
  | 0x8, 0x10 | signed floats, 16 bits, scaled by limits from the template |
  | 0x20, 0x40 | animation states, range 0 – (states − 1) of the animation state machine: 11 bits with retail bf1942 |
  | 0x1000 | 16 bits: two signed bytes, the movement input. The high byte is forward (127 walking forward, rising over five updates), the low one the step aside |
  | 0x80 | **hit points**, range 0 – the soldier's full hit points: 5 bits with retail bf1942's 30. The reader subtracts the new value from the old and calls the soldier's damage handler; 0 sets its dead flag. Checked 2026-12-31: 62,894 soldier updates of a co-op battle end on their length; values fall under fire, stand at 0 for the dead, and rise by one a step beside a medic |
  | 0x100 | u32; its low byte is the `itemIndex` of the weapon in hand (3 with the DP: `ObjectTemplate.itemIndex 3`) |
  | 0x800 | u15 state bits (`BFSoldier::setStateBits`): 0x10 under a parachute, 0x20 zoomed, 0x80 alternate fire inhibited, bits 8–12 the "recoil state". Seen: 0 at rest; 4–7 while a gun fires (the low two bits count down every frame); 2 once the magazine is empty, until the reload key; 17–19 while a medic heals |
  | 0x2000 | flag (kit part state) |

- Widths found from the update lengths (the constants are not visible in the decompilation): compressed-vector mode 1 = 20 bits per component (5,047 of 5,053 vehicle updates fit, no other width does), mode 2 = 16, mode 3 = 12; quaternion components 16 bits. Each guess is checked against every update's u11 bit length.
- **Descriptor contents** (`NetworkManager::_analyseObject`, `compareProperties`; checked bit-exactly on the recording):
  1. Only objects whose template sets a networkable info (`setNetworkableInfo` or `networkableInfo`) get a component (`*::initNetworkableComp`).
  2. The object tree is walked in order, but a child `PlayerControlObject` (a vehicle's MG seat) is not entered. It is a ghost of its own, with the next networkable id (532 → 533). A root `PlayerControlObject` reads as a body (`SimpleObjectNetworkable`); a child one reads nothing.
  3. Every networked instance is its own property, even two instances of one template. The exception is rotational bundles with the same controls and limits (input to yaw / pitch / roll, rotation limits, speeds), which count once: the Hanomag's two front wheels read one bundle, while a stationary MG's yaw and pitch bundles read two.
  4. Widths come from template values. Firearm ranges use `magSize + 1` and `numOfMag + 1`. Engine gear is range 0..`setNumberOfGears`. The body's 0x10 field was fitted: 7 bits on Berlin's tanks and Hanomag, 5 on the stationary MGs.
- **Layouts seen on Berlin**, each read to the bit by `bfnet.py` `LAYOUTS`:
  - T34-85 / T34: body, engine (5 gears), four springs, turret, gun base, gun (magSize 30), coaxial MG (400).
  - Hanomag: body, engine (4 gears), four springs, one bundle (front wheels).
  - Stationary MG: body, two bundles.
  - A vehicle's MG seat: two bundles, MG (magSize 500): 11 bits of ammunition.
- **Vehicle** (checked on 1,474 updates of the three tanks the player entered; first positions within 0.03–1.2 m of each object's `CreateObject` position):
  - Body (`SimpleObjectNetworkable`): u11 mask. 0x2 position, compressed vector, scale 0.0005. 0x1 rotation, quaternion. 0x4 velocity, scale 0.001. 0x8, scale 0.001. 0x20, 0x40, 0x100, 0x200, scale 0.0001. 0x80 flag. 0x10 a range set by the object's weapon, 7 bits on these vehicles. 0x400 u2.
  - Engine (`EngineNetworkable`): u10 mask. 0x1, 0x2, 0x4 flags. 0x8 gear, range 0 – the template's number of gears (width not settled). 0x10, 0x20, 0x40 16-bit signed floats times template limits. 0x80, 0x100, 0x200 12-bit signed floats × 1.25. Then always a u32 that rises by one per update.
  - Then the other properties (see the layouts above). At rest they are all-zero masks: 22 bits on the tanks, 11 on the Hanomag.
  - Rotational bundle: u7 mask, then a 16-bit signed float per set bit (angles ×180, speeds, the last ×41); 0x7FFF reads as 0.0.
  - Spring: u1, then when set two vectors in the separate "high" compression table (not seen set yet).
  - Weapon (`FireArmsNetworkable`): u2 mask, 0x1 rounds in the magazine + 1 (range 0 – magSize + 1), 0x2 magazines + 1, the one in the weapon counted (range 0 – numOfMag + 1). The reader takes one off each. Seen: a DP read 48 and 4 at the spawn, then 47, 46, 45 while firing, one update a round.
- **Projectile** (grenades; the three objects `CreateMultipleObjects` makes at each spawn): u8 mask. 0x2 position and 0x10 velocity, compressed vectors at scale 0.01. 0x1 rotation, quaternion with **12-bit** components. 0x4, 0x8 flags. 0x20 u4, 0x40 u8, 0x80 u2. **Checked:** 881 updates read exactly their length. Both grenades that killed the player land within 2 and 4.6 m of the death positions in the server log.
- **Control point:** u2 mask, 0x1 a 4-bit signed value, 0x2 a flag. The four Berlin flags' 13 updates fit.
- **Kit:** u4 mask, 0x1 position (full vector), 0x2 range 0–256 (9 bits), 0x4 flag, 0x8 range 0–8 (4 bits); 114 bits with all set, as in the recording.
- **Player** (`BFPlayer`; its networkable id is a u16 of the server's `CreatePlayer` event, 1 here): u24 mask, then by bit; ranges are `readUnsigned(min, max)`. 0x2 team while choosing a spawn (range 0–127, cleared on spawning). 0x4 flag. 0x8 **deaths**, 0x10–0x100 four more counters, 0x200 flag attacks, 0x400 **teamkills** (each range 0–255). 0x800 **score**, s16. 0x1000, 0x4000, 0x8000 flags; 0x4000 toggles in bursts, probably firing. 0x10000 range 0–1023, small changing values, probably ping. 0x2000 **respawn countdown**, range 0–127, falling 20 → 0 by seconds. 0x40000 range 0–18 and a flag. 0x80000–0x400000 ranges 0–255. 0x800000 **kit**, equal to each `SpawnRequest`'s kit. Then always a flag. Bold names are matched against the events and the server log: +2 score per flag attack, −2 and a teamkill per grenade suicide.
- **Score manager** (`ScoreManager`; the second id of `DataBaseComplete`, 514): u24 mask. Bits 0–10 are team 1 and 11–21 team 2, each a signed 18-bit value: +0 deaths, +6 flag attacks, +7 teamkills, +8 score, +9 **tickets**, +10 rounds won (+1–+5 open). Bits 22 and 23 are signed 3-bit values set at round end. Team 1 started at 160 tickets and team 2 at 200, falling by one every ~6 s; the log's `roundInit` says 160 for both, so which team is which is open.
- **Spawn manager** (`BFSpawnPointManager`; the first id of `DataBaseComplete`, 513): a mask with one bit per spawn group of the level (24 on Berlin, fitted from the update length), then per set bit u4 team, an active flag, and the group's x / 8 and z / 8 as bytes (225, 222 = 1800, 1776 m).
- `bfnet.py` assigns readers to networkable ids. `track_classes` reads the events: `CreatePlayer` player, `DataBaseComplete` spawn and score managers, `SetDefaultVehicle` soldier, `SetVehicle` vehicle, `HandlePickup` kit, `CreateMultipleObjects` projectiles. `classify` handles objects that no event names, and an object's next id, its MG seat. It takes the first `LAYOUTS` entry that reads the update exactly, with the body near the `CreateObject` position unless an event already named it a vehicle. Failing that, it tries body and engine near that position, then the control point reader for updates of 7 bits or less. With these, **97 % of the recording's ghost updates decode** (7,130 of 7,342).
- Still open: the "high" compression table (springs); building layouts from the templates instead of by hand, which needs the server's template numbering (`CreateObject` template 1741 is the Soviet soldier, but our script order puts it at 1735); the soldier's ammunition field; and the last 3 %: a hand weapon (550) and small objects created around spawns (541–544, 551–553, 559, 561).
- In the 2026-11-13 recording, 45 networkable ids received updates: id 1 every few ticks, 513 and 514 rarely, the level's vehicles (519–535, 544) the most (up to 1,726 updates for a driven tank), grenades (546–548, 555–557) in short bursts, and the player's soldier only 116 times, since its state travels in the control object state.

### Game events

From the Mac client's `GameEvent::initEvents` (id → class) and each class's `deSerialize`, implemented in `bfnet.py` `EVENTS`. With them every data packet of the 2026-11-13 recording decodes to its last byte (24,233 client, 16,120 server), events followed by ghosts included. Fields read with `readUnsigned(min, max)` use the smallest n with 2ⁿ − 1 ≥ max − min + 1 bits (`ScoreMsg` kind: 4 bits; `ConnectionType`: 3).

"Seen" marks the meanings matched against the server's XML event log of the same session; the rest are names and layouts only.

| Id | Event | Fields | Seen |
|---|---|---|---|
| 2 | Ack | u32 | |
| 4 | Simulation | flag, f32 | once after joining |
| 5 | CreateMultipleObjects | u32 template, u16 first networkable id, u4 count | with every spawn (the kit's weapons) |
| 6 | DestroyObject | u16 networkable id | wrecks removed, round end |
| 7 | CreateObject | u32 template, u16 networkable id, flag; when set position and rotation (full vectors) | yes: the log's vehicle positions match to the centimetre |
| 8 | CreatePlayer | u3 team, u4, flag, u8 player, 4 × u16 (the player object, its soldier, its camera = 2 × player + 2, its kit; 0 when it has none), flag, 32-byte name | client sends its name; server echoes. For a player already in the battle this event alone names the soldier and the kit (seen 2026-12-31: 67 such at a join; without reading them a fifth of all updates went unread) |
| 9 | SetDefaultVehicle | u8 player, u16 networkable id | the player's soldier at each spawn |
| 10 | SetVehicle | u8 player, u16 networkable id | yes: entering a vehicle |
| 11 | ExitVehicle | flag (1 on death), u8 player | yes |
| 12 | DestroyPlayer | u8 player | |
| 13 | SetPlayerName | u8 length, name, u8 | |
| 15 | ConnectionType | range 0–6 | client: 0 at join, 5 later |
| 16 | UpdateRate | u8 | |
| 17 | CreatePlayerAck | u8 player | |
| 19 | Map | flag, u8 and u8 lengths, u8, two strings | the server's map list (level, mod) |
| 20 | Challenge | 10 bytes, s32, u8 length + mod name, 8 bytes | server's first event |
| 21 | ChallengeResponse | 73 bytes (begins with the CD-key hash in hex), 3 × u32, s32, 32 bytes, flag | client's answer |
| 22 | GameRules | f32, flag, flag, f32, u32 (300: the round time in s), u32, flag | each round |
| 23 | WelcomeMsg | u8 length, text, s8 | |
| 24 | ResetMap | u32 | new round |
| 25 | CheckSum | u8 n, n bits, u8 m, m bits, u32 | |
| 26 / 27 | ServerInfo / ServerInfo2 | three strings (game, mod, game) / server name | at join |
| 30 | FlagHolder | flag, u8 | |
| 35 | HandlePickup | u8 player, u16 networkable id | the kit at each spawn |
| 36 | GameStatus | u8 status (5: 5 bytes and a string follow) | 3 before a round, 1 playing, 2 round over |
| 37 | ControlPointCaptured | u8, u8 | |
| 38 | ReqScoutCamera | u8, u16 | |
| 39 | SpecialGame | range 0–3 | bursts of 0 every half second, meaning open |
| 40 | ChatFragment | flag; when set three flags, u8 player unless the second flag, u8 channel; then u4 length and text | |
| 41 | TimerSync | u32, u32 | regular |
| 42 | ScoreMsg | kind (range 0–10), u8 player; kinds 3 and 6 add u8 victim, u32 weapon, u8 | 1 = flag attack, 3 = kill (5 follows for the victim), 6 = kill of one's own side (4 follows), 4 alone = death by nobody, 7 = spawn |
| 43 | PBFragment | flag; when set u32, u16 part, u16 length, data (PunkBuster) | |
| 47 | SpawnRequest | u8 spawn group, u8 kit | yes: kits 2, 0, 3, 2, 1 were AT, Scout, Medic, AT, Assault |
| 48–50 | StatsKills / Shots / Hits | u8 player, u8 count, 10 × (u32, u16) | round end |
| 51 | Suicide | none | |
| 52 / 53 | DataBaseComplete / Ack | u16, u16 / none | at join |
| 54 | SetLevel | 64-byte level path, 64-byte game mode file, u8, u8, u16, u8, u16, u16, u8, u32, u32 | `bf1942/levels/berlin/`, `conquest.con` |
| 55 | SessionId | 64 bytes (`_ClientID_<n>`) | |
| 57 | SetTeam | u8 team, u8 player | |
| 58 | RadioMessage | u16, flag, u8 | yes |
| 59 | TriggerObjectSpawner | u8 | |
| 60 | HitFromPos | u3 direction (eight sectors from where the victim looks, 0 ahead), u8 strength | yes: with each wound of the player's own |
| 61 | RemoteCommand | 9 bytes, 64 bytes | |
| 62 | ChangeKit | u8 | |

Ids 3 (Debug, s32) and 18 (Vote) are registered too. Networkable ids of the level's objects and vehicles start above 512; the template numbers are indexes into the server's template list (1741 the Soviet soldier, 2949 the T34-85 on Berlin).

A second client with the same CD key gets 20 packets of handshake and no more until the server restarts (confirmed).

## In the engine (2026-12-28, Vita port)

`engine/net.h`, `net.cpp`: the bit stream, the query (`\status\`, `\players\` and their answers), the transport's eight
packet types and a client `Connection` (request, acknowledge, pings and pongs, sequence, acknowledgement and bitmask,
goodbye). `engine/net_udp.h` is the PC's socket; `pc/bf_servers.cpp` lists a LAN's servers or asks one. Checked only
against a stand-in server in the tests (layouts byte for byte as `tools/test_bfnet.py`), never yet against an original
server. Guessed: five requests a second apart before giving up, 15 s of silence ends a connection, the first data
packet's sequence is 1. Not there: the payload (actions, events, ghosts), the master server's list, the Vita's socket.

### Against community servers (2026-12-28, with the owner's yes)

- The list: the page of the community's master server (HTTP) gave 90 servers with their game ports, 52 of them on the original
  game or its expansions. The master's own protocol (TCP 28900, enctype 2) is still not written.
- Query: `pc/bf_servers` asked eight of them on port 23000; seven answered and were read whole (name, map, mode,
  players, `gamever v1.61`, one `v1.612`).
- Transport: `pc/bf_join` on one empty server. Accepted after 113 ms (connection id 0), its pings answered and ours
  answered by it (112 ms), nothing lost, and the goodbye sent. The accepted packet's sequence, acknowledgement and
  bitmask fields held junk. The server's pings before its first data carried sequence 63, its first data packet 1.
- The server's first data, 67 bytes, was read to its last bit by `tools/bfnet.py`: mask 2 (events only) with
  `ServerInfo` ("BF1942", "bf1942", "BF1942"), `ServerInfo2` (the server's name) and `Challenge` (a 9-letter random
  word, -1, "bf1942", eight zero bytes). The client's answer to the challenge (from its CD key) is the next thing to
  write; until it comes the server sent nothing more in 6 s.
- The capture is out/sessions/net-join-1.bin (time, length, datagram; server to client only).

### The challenge answer (2026-12-28): construction verified against the Mac client, checksum gate passed on a local server

- `write_challenge_answer` in net.cpp follows the original client: the key's MD5, a random number in hex, the MD5 of
  key + (random mod 65535) + the word; then the program's checksum and the checksum of `objects.rfa`, each mixed with
  the word's first four letters; a third number, -1, 32 bytes, a flag.
- Verified field for field against the Mac client's `_gcd_compute_response` and `GameClient::handleGameEventManagerEvent`
  (out/re, read only):
  - First MD5 is of the **raw CD key** read from the registry (`ergc`), not a keyhash. The word (challenge) is the
    10-byte value of the Challenge event, appended after the decimal `random mod 0xffff`. The 8 hex digits are the
    full random; the decimal is that same random mod 0xffff. Ordering and modulus match ours.
  - The mix is the word's first four bytes read **little-endian** (the Mac code reads them native big-endian then
    byte-swaps, i.e. little-endian). `get32` already does this.
  - The program checksum is **not a constant**: the client CRC32s a file literally named `BF1942.exe`. On the Mac
    that file is absent, so it got whatever the CRC routine returned (`0xABE75410`). A Windows server bakes in the
    retail client's value and compares against it. That value is `0xA14AAC64` (read from the dedicated server's own
    data); the port now sends it. `checkClientCheckSums` compares **only** the program checksum (objects.rfa's is
    read but unused in the gate).
- Local server (D:/BF1942-Vita/bf1942-server, the Windows 1.61 dedicated server, the user's own machine): with
  `0xABE75410` the server refused with reason 27 (checksum mismatch); with `0xA14AAC64` the reason-27 gate is passed.
  So the answer is correct as far as a real server checks it.
- After accepting the answer the server process crashed (access violation, same spot in both internet and LAN mode),
  because `pc/bf_join` answers the challenge in isolation: it sends no ConnectionType and never establishes a player,
  so the server's post-checksum `getPlayer()` has nothing and faults. This is the deferred "join itself", not a fault
  in the answer. Completing a live join needs the full client sequence (ConnectionType, player name, CreatePlayer ack).
- Confirmed 2026-12-28: with the player asked for first (see "Joining" below) the same answer is taken and the server
  keeps running. An answer from a connection that has no player is what stops a 1.61 server; that is also what the
  two answers sent to a community server earlier that day did (it went silent and came back on another map).
  Never send the answer without the player request before it.
- Captures: out/sessions/net-join-2.bin, net-join-3.bin, net-local-1..4.bin.

### Joining: the client's sequence and the event blocks' reliability (2026-12-28, from the Mac client and the Linux server)

Read from `GameClient::createPlayer`, `GameClient::handleGameEventManagerEvent`, `GameClient::load`,
`GameEventManager::transmit / processReceivedPacket / handlePacketStatus` and the server's
`GameServer::handleGameEventManagerEvent`. In the engine: `engine/net_session.h/.cpp` (`Session`), `pc/bf_join`.

| Step | Server sends | Client sends |
|---|---|---|
| 0 | | `ConnectionType` with the client's stored type (0 in the recording), from `GameClient::connectToServer` as soon as the connection exists; in the same block as step 1 (added 2026-12-30; before that the port said it only in the game) |
| 1 | | `CreatePlayer` with its name (31 letters at most), every other field 0. The server makes the player and ties it to the connection. The order of steps 0 and 1 is the original's; this port had them the other way round before 2026-12-30. |
| 2 | `ServerInfo`, `ServerInfo2`, `Challenge` | `ChallengeResponse` (above) |
| 3 | `CreatePlayer` for every player; the flag is clear on this client's own | `CreatePlayerAck` with that player's number |
| 4 | `SetLevel` (level path, game mode file) | after loading: `Ack` = the challenge mix XOR the level's content checksum |
| 5 | `DataBaseComplete` (the networkable ids of the spawn point and score managers) | `DataBaseCompleteAck` |

- **Content checksum.** The original works it out while loading (`crc32merge` of a running checksum over the DDS
  textures loaded and one over the console lines run). The server compares the client's number with the line
  `game.addContentCrc32 <mod> <level> <mode> <n>` of its `Mods/<mod>/contentCrc32.con` when it has that file, else
  with what it worked out itself, and only when `game.serverContentCheck` is 1 or 2. The port cannot work the
  number out as the original does, so it sends one from such a list (`content_crc`).
  **Which list:** the 1.61 dedicated server's file (12 Nov 2004) and the file in the user's game copy name the same
  61 level and mode pairs but not one number is the same (Berlin conquest: 3012360078 on the server, 254037507 in
  the game copy). The server compares with its own file, so that is the list to send from; the game copy's looks
  like a leftover of an earlier version. **Tried on the local server (2026-12-28):** with the server list's number
  the client stays in; with the game copy's number the server closes the connection with reason 27 within 30 ms of
  the acknowledgement. So a port must carry the 1.61 server list's numbers; the player's game copy does not have them.
- **Event blocks.** A sender numbers each new block 0-31, round and round. A block is confirmed by the transport's
  acknowledgement of the data packet that carried it (no event is sent for that); when the packet is reported lost
  the block goes again under its own number, before any new block. A receiver holds a block that comes early and
  takes the events strictly in block order; a number that is already waiting is an error in the original.
- Ours, not the original's (unread): a packet counts as lost when a later one is acknowledged and 250 ms have
  passed, or after 1.5 s; at most 8 blocks unconfirmed; a block of at most about 1,100 bytes; a block number more
  than 15 ahead of the one wanted is dropped.
- Not sent yet: an expansion's second `ChallengeResponse`. (`ConnectionType` 0 at the join: sent since 2026-12-30;
  5 in the game, the player's actions, team and spawn requests: sent since 2026-12-28/29.)
- Checked without a server: the engine tests run the whole order against a stand-in, with a lost packet and with
  blocks out of order.
- **Checked on the local Windows 1.61 dedicated server (2026-12-28, LAN mode, Berlin conquest):** `pc/bf_join`
  joined in 1.1 s and stayed 30 s, until its own goodbye; the server kept running. What came, in order:
  `ServerInfo`, `ServerInfo2`, `Challenge`; then `SetLevel`, `SessionId` (`_ClientID_0`), `Map`; then 15
  `CreateObject`; then `CreatePlayer` (this client's: fields 1 0 0, player 0, u16s 1 2 2 0), `DataBaseComplete`
  (513, 514), `GameStatus` 3, `WelcomeMsg`, `GameRules`; `Simulation`; `GameStatus` 1 when the round began and
  `TimerSync` every 10 s. 111 data packets in 30 s; 146 object updates read, none skipped; the tick ran from the
  round's start. The server sends `SetLevel` before its `CreatePlayer`, so the player's acknowledgement goes out
  after the level's. Logs and captures: out/sessions/net-local-join-1 and -2.
- Not checked: internet mode (the server's key check with GameSpy, which no longer exists), a server with other
  players, loss on a real line.

### Team, spawning and the player's actions (2026-12-28, from the Mac client; checked on the local server)

- **Team:** the client sends `SetTeam` (team, 0); 1 is Axis, 2 Allies (`GameClient::setTeam`; the second byte is
  the player in the server's own messages and is left 0 by a client). The server answers with `SetTeam` (team,
  player).
- **Reasons of a disconnect (type 5) the original client knows** (`GameClient::processReceivedPackets`, PC and Mac
  alike): 10 and 13 left, 19 key in use (seen: a second client with the same key, at once), 20 key not taken, 21
  kicked, 22 banned, 25 (no message shown), 26, 27 files differ; anything else reads "disconnected from server".
  One public Windows server sent 29 a frame after a spawn request that followed its team answer at once, and took
  the same request ten seconds after the answer; 29 is not raised by the stock servers here. `NetGame` therefore
  holds the request two seconds after a change of team (ours; unverified that the pace is what that server minds).
- **Spawn request:** `SpawnRequest` (spawn group, kit): the group from 1 (`GameClient::setSpawnGroup` sends nothing
  for 0; the server takes 0 as "no choice"), the kit 0-4. The table above called the first byte "team"; the server
  stores it as the player's spawn group and the second as the kit. Group n is bit n of the spawn manager's update
  (`World::spawns[n - 1]`). `ChangeKit` (u8) changes the kit alone.
- **Player actions** (`GameClient::updatePlayers`, `PlayerActionManager`): one action a frame. The six u12 are the
  inputs 0-5 (`c_PIYaw`, `c_PIPitch`, `c_PIRoll`, `c_PIThrottle`, `c_PIMouseLookX`, `c_PIMouseLookY`), each
  `floatToFixed(value, 12, 16)` = (clamp(value / 16, -1, 1) + 1) / 2 x 4095. The u32 has bit n for input 8 + n:

  | Bit | Input | Bit | Input |
  |---|---|---|---|
  | 0 | Fire | 15 | AltFire |
  | 1 | Action (jump) | 16 | Reload |
  | 2 | Use | 17 | Drop |
  | 3 | MouseLook | 18 | ToggleCameraMode |
  | 4 | Walk | 19 | ToggleCamera |
  | 5 | Run | 20 | Lie |
  | 6-14 | MenuSelect1-9 (weapon places) | 21 | Crouch |
  | 22-25 | CameraMode1-4 | 26-31 | Radio1-6 |

  Inputs 40 and up (Radio7, Radio8, screenshot, chat, map, scoreboard, votes) live in a second word that is not
  sent. Actions are numbered from 0, +1 each (`ActionBuffer::add`); a packet carries the last three and the number
  of the first, so a lost packet loses no input. Nothing confirms them.
- **Checked on the local server:** asked for team 2 at the join, got `SetTeam 2 0` back 270 ms later; the spawn
  manager's update listed 24 groups (4 open: 1, 3, 4 Axis, 2 Allies at 1792, 1960); asked for group 2, kit 1; at
  the next spawn wave (23 s later) came `SetDefaultVehicle` (player 0, networkable 536), `ScoreMsg` 7,
  `CreateMultipleObjects` (the kit's three weapons) and `HandlePickup`, and the control object state put the
  soldier at 1793.1, 39.5, 1975.6. With throttle 1 for 5 s the server moved it 16.3 m (5.2 m/s over the open part,
  then it stood against something); with throttle 0 it stood. Log: out/sessions/net-local-join-3.log.
- Open: one object update of the 54 after spawning was not read; the rounding in `floatToFixed` (taken as rounding
  down, so 0 is 2047); looking around (the two mouse values' scale); what the server sends back to correct a
  client's own prediction.

### Payloads and game events in the engine (2026-12-28)

`engine/net_events.h/.cpp`: all 51 game events read and written (a table of layouts, ten with branches by hand),
the payload split into actions, events and ghost entries (each update's place and length; the updates themselves
are not read yet), a client's payload written, and `World`, a client's picture of the game kept from the events
(server and level names, round state, players with their soldier and vehicle, objects with template and place,
chat pieces, score messages).

- Checked: `pc/bf_events` makes 20,000 payloads (60,589 events of all 51 kinds, actions, ghost sections) and
  `tools/bfnet.py` reads every one the same, field for field; each is also read back and written again to the
  same bytes. The engine tests read a community server's real first payload.
- Read from the original's client for `World`: CreatePlayer's u8 is the player's number; SetPlayerName's last u8
  is the player's number; ScoreMsg's u32 is the weapon's template.
- Settled from the original's client the same day (they were guesses): SetTeam sends the team first, then the
  player; CreateMultipleObjects' ids run on from the first, all of one template; a chat line comes in pieces of up
  to 15 characters, the first naming the whole length (the u8 once called "channel") and the speaker (none when
  the second flag is set), and is whole when that many characters are there (64 at most).

### Object updates in the engine (2026-12-28)

`engine/net_ghosts.h/.cpp`: readers for the soldier, a vehicle's body, engine, turning parts, weapons and
springs, control points, kits, projectiles, the player's own networkable, the score and spawn managers, the four
part lists worked out on Berlin, and the control object state's position. `World` (net_events) names each
networkable id from the events as `bfnet.py` `track_classes` does, fits unnamed objects as `classify` does, and
keeps positions, rotations, velocities, each player's score, deaths and kit, the teams' tickets and the spawn groups.

- Checked: `pc/bf_ghosts` reads 100,000 runs of random bits as each of 20 kinds; `bfnet.py` reads every one the
  same to the bit and the digit (90,839 read, 9,161 refused by both for a field of unknown width).
- A count "0-255" takes 9 bits and a magazine of 30 takes 6: the original's ranges need 2^n - 1 >= max - min + 1.
- Not there, as in the reference: the soldier's ammunition field, springs when set, part lists for any object but
  Berlin's four (the template numbering they need is known now, see below), the rest of the control object state.

### The server's template numbers (2026-12-28, from the Linux server; checked on the local server)

`CreateObject` names a template by number. The server numbers object templates from 1 in the order they are
created (`ObjectTemplateManager::createTemplate`); a second `ObjectTemplate.create` of an existing name is refused,
gets no number, and the lines after it change nothing. `Game::load` runs the level's `Init.con` first, then
`Game::loadAllConFiles("objects/")`: every file under `objects/` with ".con" in its name, in the order of the whole
paths compared without case, then the game mode and `StaticObjects.con`.

- `Con::load_game` loads in that order, `Con::server_templates()` gives the names by number, `pc/bf_templates`
  prints them. The retail objects have 3,544 templates and 61 refused creates (kit parts, heads and hands that two
  armies share, a few effects and seats); Berlin conquest has 3,590 with the level's.
- Checked against the server's numbers on Berlin: 1741 RussianSoldier, 2949 T34-85, 2982 T34, 2827 PanzerIV,
  2544 Hanomag, 1784 Stationary_mg42, 1778 Stationary_Browning, 1569 MultiPlayerFreeCamera, 1498 Rus_Assault,
  1286 GrenadeAlliesProjectile, 3587-3590 the four control points.
- The engine loads `objects/` before the level, so a level `Init.con` that creates a name `objects/` also has
  takes that name's place in the numbering (ours; the original's Init runs first and wins the same way).

### The player's own state, the view and the connection type (2026-12-28, measured on the local server)

- **`ConnectionType` (event 15, u3):** until the client says its line, the server sends about 4 data packets a
  second; after `ConnectionType 5` about 19 a second (1,323 in 70 s).
- **Look input:** one unit of look x turns the soldier 3.0 degrees per action, right for a positive value (10 units
  30.0, 20 units 60.0, 660 units 1,984 and 1,970). The 12 bits give steps of 0.02 unit (0.06 degrees). Pitch: the
  state's value moves 1/38 of its range per unit of look y, down for a positive value; its scale in degrees and
  which way is up are **not verified**.
- **Yaw input on foot** is the step to the side: +1 went 90 degrees right of the view.
- **The server repeats an action when none has come in time, and drops late ones:** at 27.5 actions a second a turn
  of 240 degrees came out as 253-258; at 30 a second a few turns came out one or two actions short. A client has
  to follow the server's view, not its own sum.
- **The state** after the base position: u16 networkable id, 1 bit (whole or against a baseline), u3 baseline
  number, then the object's update. For a soldier: u14 mask, 1 flag, position (0.001), rotation as a unit
  quaternion with **32 bits a part** (ordinary updates use 16), velocity, two more vectors (0x200, 0x400, 0.0001),
  two signed 16-bit values (0x8, 0x10), then fields not walked. Before a soldier exists it is the free camera's.
  - Legs' heading in degrees = 360 - 2 atan2(q.y, q.w) (the spawn's 128.3 read back as 128.3).
  - 0x8 x -60 is the upper body's twist against the legs, clamped at 42 and -60 as seen. Standing, legs + twist is
    the view: 44 of 44 states while turning agreed with the view sent at the state's frame (the state "of frame n"
    has taken action n). The legs turn after the view in steps once the twist is at its end.
  - **Walking, the legs point where the soldier goes and the twist is 0**, so the state does not show the view.
  - 0x10 is the pitch, taken as -114 x value (unverified).
- **Too far away:** a ghost entry of kind 3 does not destroy the object. `GhostManager::readData` switches it off
  (`disableObject`) and the next update switches it on (`enableObject`). Seen: on spawning, six of ten vehicles
  170-230 m away were switched off; walking to within about 80 m brought each back, and the two guns left behind
  went off.
- **The level load:** the original loads inside its `SetLevel` handler, so everything the server says meanwhile is
  taken afterwards and the load's `Ack` goes out before any answer to it. Answering `DataBaseComplete` first made
  the server close the line with reason 27. `Session` holds events and object states while the level loads.

### The client's game (2026-12-28): the server's battle shown by the game, PC only

`GameOptions::net` and `engine/net_game.h/.cpp` (`NetGame`); `pc/bf_client` joins, loads the level the server
names, comes in through the game's own spawn screen, walks by a script and saves the HUD as pictures.

- The renderer loads its models once, after the game is built. So the game makes, at loading, every vehicle the
  level's spawners can place (for each owner of the flag) and `max_players` soldiers a side, all out of sight; the
  server's objects take them by template name, nearest spawner first, and give them back when destroyed or
  switched off.
- From the server: vehicles' and soldiers' places and rotations, the flags' owners (the spawn groups), the
  tickets, the seconds to the next spawn wave, the player's own position and life. To the server: team and spawn
  point from the spawn screen, 30 actions a second from the pad (move, turn, fire, jump, crouch, lie, reload, use,
  drop, weapon choice).
- In net mode the game decides nothing: no bots, physics, shots, damage, flags or spawn waves of its own.
- The server's soldiers stand in for by a fixed number of the game's own a side (`GameOptions::max_players`; the
  Vita takes 32). With more alive than that, `NetGame` shows the nearest to the player's eye: twice a second a
  waiting one takes a free stand-in, or that of one of its side 15 m or more farther off (ours, not the original's).
- Checked on the local server (Berlin conquest, `out/sessions/net-client-9.log`): level loaded in 9.2 s and
  joined; 10 vehicles shown at their places; spawned 4 s after Done; walked 160 m by waypoints with the position
  from the server; vehicles switched off and on with distance; tickets counted down as the server's; 115 s with no
  packet missing.
- **Not there yet** (the fighting came 2026-12-31, see the next section): prediction (the own soldier moves only
  when the server's state comes back, about 19 times a second), the pitch scale, other players' stances,
  projectiles to see (grenades, rockets, shells), kits on the ground, entering vehicles, moving vehicles other than
  Berlin's four part lists, the request to die (suicide, changing team alive), chat, a map change, the Vita's menu
  pages.

### The fighting (2026-12-31): health, shots, ammunition, deaths and the kill list, from the server

Worked out on recorded co-op battles on the local walled server (a community-patched Linux build, Berlin, its own
bots fighting; `out/sessions/net-combat/c1`–`c7`, recorded with `pc/bf_client`'s `NETDUMP`), and checked against the
Mac client's readers.

- **The player's own state** carries every soldier field (mask 0x3FFF) and ends on its length: after the two angles
  come the fields of an ordinary soldier update (animation states, movement input, hit points, weapon in hand, state
  bits, kit flag). 469 of 469 states of a living soldier read to the bit. Before a soldier exists and after its
  death the state is the free camera's (299 bits), which is not a soldier's.
- **Hit points** are told for every soldier and for the player's own (0x80 above). The player's own came 30, 26
  after a hit, and the object changed to the camera at death.
- **`HitFromPos` (60)** goes to the player who was hit (`GameServer::giveDamage`): the u3 is one of eight
  directions from where the victim looks (0 ahead, by the code's cosines 0.9238 / 0.3826 / -0.3826 / -0.9238, the
  side picked by a second dot product); the u8 is a strength (39 for 4 of 30 points, 191 for a killing shot). The
  HUD takes the direction + 1 and the strength (`BfMenu::hitFromPos`). **Unverified:** that 1–3 is the right side.
- **A death:** `ScoreMsg` 3 (killer, victim, the weapon's template number, a u8) then `ScoreMsg` 5 for the victim,
  `ExitVehicle` with its flag set, and `SetDefaultVehicle` to the victim's camera (id 2 x player + 2). A kill of
  one's own side is `ScoreMsg` 6 then 4; a 4 alone is a death by nobody. The weapon is the `HandFireArms` or
  vehicle template (`Sg44`, `GrenadeAxis`, `PanzerIV`); 0xFFFFFFFF came with some kills (cause open) and reads as
  no weapon. `ScoreMsg` 7 is a spawn.
- **The player object's counters:** 0x10 is the kills (62 of 62 kills raised it by one), beside 0x8 deaths and
  0x800 score. 0x4000 follows the fire button, not the shots.
- **A kit's weapons are objects of their own**, with the networkable ids after the kit's, in the kit's
  `addTemplate` order, for the weapons whose template sets `networkableInfo` (seen: soldier 1426, its three
  grenades 1427–1429 from `CreateMultipleObjects`, kit 1430 from `CreateObject` + `HandlePickup`, DP 1431, Colt
  1432, grenades 1433; the knife has no networkable info and no object). A client that joins a battle gets the
  kits of the soldiers already there before its level is loaded; the engine names their weapons once it can
  (`World::arm_kits`), else every shot of theirs is an update of an unknown object. Their updates are the Weapon reader above:
  11, 9 and 7 bits at the spawn fit magSize / numOfMag 47 / 3, 8 / 4 and 3 / 1.
- **The server does not reload an empty weapon by itself.** A DP fired empty stayed empty for 100 s with the fire
  button held, released or pressed again (recoil state 2); 3.6 s (`reloadtime`) after the reload button its count
  was 47 with one magazine fewer. No retail weapon sets the template's `autoReload`. A client has to send the
  reload button.
- **In the engine** (`net_ghosts`, `net_events`, `net_game`, `Game::net_*`): hit points, weapon in hand and firing
  flag of every soldier and of the player's own; the player's wounds (the HUD's direction mark), health and
  death with its kill message; the kill list with the lexicon's weapon texts; the score board from the server's
  players (name, score, kills, deaths); the rounds and magazines of the player's weapons as the server counts
  them. The player's shots are shown and heard at the pull of the trigger, and on only while the server has the
  soldier firing; other soldiers' shots come at their weapon's rate while the server has them firing, with muzzle
  flash, sound and tracer; a soldier at 0 points falls and lies until the server removes it. The reload button is
  sent by itself when the server's count is 0.
- **Checked** with `pc/bf_client` (no graphics; the HUD's values printed at each change): 47 rounds counted down
  one a shot to 0, reload asked and full again 3.6 s later with one magazine fewer, three magazines in a row with
  the trigger held; four wounds with direction and strength took the health 100, 77, 60, 27, 10 % and the fifth
  killed, with "Martin Schmidt [StG 44] VitaPort" as the own death line; in again 18 s later after the spawn
  screen's Done; 146 kill list lines in 260 s; the other soldiers' weapons heard by template (dp, mp18, mp40,
  sg44, no4, k98, bazooka, pistols) with their wound and death voices. Of the server's object updates 72 of
  55,555 and 212 of 74,832 were not read in two battles (grenades already in the air at the join, and objects
  just destroyed). On the Vita (VERIFIED.md, 2026-12-31 evening): seen in pictures, 249 of 127,000 not read.
- **A join in the middle of a battle:** the players already there come as `CreatePlayer` with their soldier and
  kit ids (event table); the grenades they carry (the three ids after the soldier) are named by no event and stay
  unknown until thrown.
- **Not there yet:** recoil on the view, the player's own rounds flying (no dust or blood where they strike),
  grenades and rockets to see, other soldiers' pitch and stance (their shots go level along their heading), the
  weapon models of other soldiers beyond their kit's primary and pistol, the out-of-ammunition click, fixed and
  vehicle weapons, damage to vehicles (their hit points), the request to die.

### On the Vita (2026-12-28 written; 2026-12-29 seen working against the local LAN server; public servers: VERIFIED.md)

- **Seen on the console, 2026-12-29** (out/sessions/net-vita/j1..j3): the socket, the thread, the request, the
  load (50 s, the server waited), being let in, the spawn, moving and turning; ping 4 to 13 ms over Wi-Fi. See
  VERIFIED.md for what was not checked. The bridge's file upload repeats nothing for a file with the same content
  as the last one sent to that path: join.txt needs a changing second line (as the self-test's file has).
- **Public internet servers, 2026-12-29**: two tried, then a sweep of four. All stalled the same way: the request
  went out, a few packets came back (3 to 11), and no level was named in 15 s, so the app returned to the menu
  ("no level named after 15.0 s"). The PC client met the same wall. At the time this was put down to the servers'
  key check, whose backend is gone; that was wrong (next paragraphs).
- **Correction, 2026-12-30: an internet-mode server does NOT hold the level for ever.** Measured on the local
  official 1.61 server set to `game.serverInternet 1` (logs out/sessions/net-vita/i2.log, i3.log, inet-pc-1.log,
  inet-dns.log), with GameSpy unreachable: at start the server looks up `master.gamespy.com`, `master.udpsoft.com`
  and `master2.udpsoft.com` (all three no longer exist; no other name is asked for, then or during a join; the
  program's only other host name is `motd.gamespy.com`). A join gets `ServerInfo`, `ServerInfo2`, `Challenge` at
  once, then nothing for 6.2 s, then `SetLevel` and the rest exactly as in LAN mode (LAN: 0.2 to 0.7 s). The Vita
  joined twice that way (level named after 6.7 s, in the game as player 0) and `pc/bf_join` once. So the
  paragraph above was wrong about the cause: the dead key backend costs six seconds, not the join, and no
  hosts-file redirect is needed. Why the public servers stalled is therefore open again. What is known: they sent
  4 packets in 15 s; the app gives up 15 s after it starts asking; no packet list was kept for those attempts.
  Not known then: whether a public server's wait is simply longer than 15 s, or whether its patched program wants
  something our client does not send (answered below: it is not the wait).
- **One timed public attempt, 2026-12-30 (`pc/bf_join`):** accepted with connection id 63; `ServerInfo`,
  `ServerInfo2`, `Challenge` (same fields as the local server's: -1, "bf1942", eight zero bytes) at 0.46 s; after
  our `ChallengeResponse` the server sent nothing at all. The local official Windows server takes the same client
  at connection ids 0, 1 and 31 (idle connections holding the lower ids; out/temp/hold_many.py), so the id is not
  it. The server's own pings and pongs carry `00` in byte 0 and its data packets the client's id (seen with ids 1,
  31, 63). Reason 19 = the same key already on the server (seen: a second client with the same key, refused within
  80 ms). No more public attempts were made until this was reproduced locally. The cause was a fault of this
  port's own in how it joined, found on local walled servers and corrected (VERIFIED.md, 2026-12-31).
- **Connection ids are handed out last-freed-first** (seen locally: after 31 idle connections went away the next
  client got 30), which is how an empty 64-place server can give 63.
- **Untested path, 2026-12-30:** a server whose GameSpy name resolves really sends its key question; the local
  one cannot look `master.gamespy.com` up and only waits. Pointing that name at this PC in the hosts file (the
  owner's step), with a listener that only counts what arrives, would run that path with our answer on a server
  nobody else uses.
- A server started with its output redirected to a file logs "couldn't change console flags" /
  "Critial error (exiting)", keeps running and answers, but did not name its level in 15 s (i1-join.log, 10
  packets in). Start it with a console of its own (`Start-Process`, or DedicatedServer.exe).


- **Socket:** `net_udp.h` has a second `Udp` for the Vita on sceNet (`sceNetSocket`, `SCE_NET_SO_NBIO`,
  `sceNetSendto`, `sceNetRecvfrom`) with the PC one's interface, and `net_start` (the system's net module,
  `sceNetInit` with 1 MiB as the SDK's samples, `sceNetCtlInit`), `net_connected`, `net_own_address`. Addresses are
  four numbers with dots; names are not looked up. No TCP (the master's list) on the Vita.
- **Line:** `vita/game/net_vita.h` `NetLine` owns the socket and the `Session` and a thread on core 1 (the physics
  thread's, idle in a server's battle) that reads the socket and ticks the session every 4 ms, also while the level
  loads. Both threads touch the session only under `NetLine::Hold`.
- **App (test builds only since release 1.0: `BF_JOIN_FILE`, `tools/build.ps1 -JoinFile`; a release reads no such
  file):** `ux0:data/bf1942/join.txt` ("address port [team] [kit] [name]", read once and removed, like the
  self-test's file) makes `vita/game/main.cpp` skip the menu, ask the server in, load the level and mode the server
  names with `GameOptions::net`, answer the load after the renderer is up, and run `NetGame` in the frame loop: as
  many actions as 30 a second need whatever the frame rate, neutral ones behind the pause menu. A closed line goes
  back to the menu with a `[bandwidth-bound]` line in the log; when the server changes level the app starts again
  and joins anew (shortcut: the original loads the next level and stays).
- **Needs on the card:** the owner's key in `ux0:data/bf1942/cdkey.txt` (their own step) and the server's
  `contentCrc32.con` beside it (shortcut: the original works the level checksums out from its files).
- **Stand-ins:** half the instant battle's soldier setting, at least 8, a side. More players than that are not
  shown (counted in the log's "net:" line every 10 s).
- **The load's answer goes out at once (2026-12-31, ours):** right after `SetLevel`, with the checksum from the
  server's list, not after the load; the session then stands in the game, unspawned, while the level loads. Why:
  the Vita takes about two minutes over a level. EA's own Linux 1.61 waits for an answer that late (let in after
  a 110 s load with the line served meanwhile); a community-patched build with a battle on does not. Measured
  locally with the PC test client (`LOAD_SECS`, `LOAD_MODE`): answer at once, in the game after 19 s, the server
  runs on; nothing read or sent for 110 s (as a program that loads inside its handler), the server closes the line
  with reason 10 after about 36 s. A level change by the server during the Vita's load starts the app again to
  join anew.
- **Checked on the PC only:** the server waits for a slow load. `bf_client` with 90 s added answered the load
  99.7 s after `SetLevel` and was let in (`out/sessions/net-client-11.log`).
- **A stall loses actions:** a packet carries only the last three, so a frame longer than 100 ms loses the ones
  before (seen: the PC tool saving a picture cost four actions and a 24 degree view correction). The Vita's long
  single frames will do the same; the view follows the server afterwards.
- **Not checked:** anything on the console: the socket calls, the pool size, the thread's core and priority, the
  frame time with the line open, memory.

### The master's list (2026-12-28): asked, answered, not yet readable

`net.h` `master_challenge`, `master_validate`, `master_request`, `read_master_list`; `pc/bf_servers master <host>`.
The community's master server (port 28900) greeted with a secure word and answered our request (game `bfield1942`, the validate
made with the game's key) with 569 and 573 bytes on two tries. So the greeting, the validate and the request are
right. But it sends the list in enctype 2 even when enctype 0 is asked, and the decoder for that is not written:
Luigi Auriemma's `enctype2_decoder.c` could not be fetched (his site and the web archive gave no file) and
keowu's repository has only the parser for a decoded list. Until then the list comes from the master's web page.
- Not there: the download section, the Vita's socket.

## Next

- The action values; the rest of the control state; layouts built from templates; the hand weapon and small spawn objects; the download section; the meaning of the unlabelled event fields.
- Record a session with a second player (or a bot crew) in vehicles, to see springs and more layouts in ghost updates.
- Record more sessions with the WSL relay (`tools/bfnet.py record`); this needs no elevation and works remotely. Wanted: two clients, vehicles, deaths, a map change.

#include "ingame.h"

#include <algorithm>
#include <cmath>

namespace obf {

namespace {
const char* const kKitNames[5] = {"Scout", "Assault", "AT", "Medic", "Engineer"};

// "menu/texture/minimap/flag_us" or "menu/texture/icon_flag_us": the nation at the end.
std::string nation(const std::string& icon) {
    for (const char* n : {"ger", "jp", "jap", "brit", "can", "rus", "us"})
        if (icon.find(std::string("_") + n) != std::string::npos) return std::string(n) == "jap" ? "jp" : n;
    return "";
}
}  // namespace

Ingame::Ingame(Menu& menu, Game& game, std::string map_name) : menu_(menu), game_(game) {
    // The file's values are the editor's: everything off; what is shown is switched on below.
    for (const char* n : {"DisconnectMessage/ShowDisconnectMessage", "Loading/ShowLoadingText", "Pause/ShowPauseMessage", "Scoreboard/ShowVoteMessageIngame", "ScoreboardMapVote/MapVoteActive",
                          "Scoreboard/SpawnScoreBoard", "StatusMessage/ShowStatusMessage", "ChaseCamera/ShowChaseCamera", "ToolTip/ShowToolTip", "ToolTip/Text/ShowToolTipText", "ToolTip/Text/Alpha",
                          "Outside/OutsideTime", "Submarine/ShowSubmarine", "KillMessage/ShowKillMessage", "ServerMessage/ShowServerMessage", "Chat/ShowIngameChat", "HitFromDir/HitFromDir", "Recover/ShowRecover",
                          "ShowLostSpawnPoint", "ShowSpawnText", "Camera/CameraTimer", "Timer", "CameraPlaced", "EngineerNeeded", "MedicNeeded", "ControlPoint/ShowControlPoints", "Time/ShowTime", "ShowTicket",
                          "Vehicle/ShowVehiclePlayers", "Vehicle/ShowVehicleIcon", "Soldier/ShowSoldierIcon", "Kit/ShowChangeKit", "Weapon/SelectingWeapon", "Weapon/ShowWeaponIcon", "Chat/ChatBoxSayTeam",
                          "Chat/ChatBoxSayAll", "Kit/ShowKit", "Coordinates/ShowMapCoordinates", "Submarine/ShowDepthHud", "ShowMap", "ShowNonTakeableFlagIcon", "ShowFlagIcon", "ShowReloadIcon",
                          "ShowMineIcon", "ShowHealIcon", "ShowRepairIcon", "ShowParachute", "AlliedFlagIcon", "AxisFlagIcon", "DirectionBar/ShowDirectionBar", "Submarine/DepthHud/ShowSubmarineCockpit",
                          "CrossHair/ShowCrossHair", "Scoreboard/EnableAddBuddy", "Scoreboard/EnableRemBuddy", "Scoreboard/EnableVoteKick", "Scoreboard/EnableVoteKickTeam", "Scoreboard/RemoteAdmin",
                          "Scoreboard/GameStatusEndGame", "Radio/ShowRadioIcons", "Radio/ShowRadioToolTip"})
        menu_.set(n, 0.0);
    menu_.set("Scoreboard/GameStatusSinglePlayer", 1.0);
    menu_.set("ChangeTeam/ShowChangeTeam", 1.0);
    menu_.set("Scoreboard/MapName", map_name);
    menu_.set("Scoreboard/ServerName", "");
    menu_.set("Scoreboard/ServerIp", "");
    const std::string flag[2] = {nation(game_.team_icon(1)), nation(game_.team_icon(2))};
    for (int t = 0; t < 2; ++t) {
        if (flag[t].empty()) continue;
        const std::string side = t ? "Allied" : "Axis";
        menu_.set("ChangeTeam/" + side + "TeamFlag", "Icon_flag_" + flag[t] + ".tga");
        menu_.set(side + "TicketFlag", "flag_ticket_" + flag[t] + ".tga");
    }
    team = game_.player_team(), kit = game_.player_kit();
    menu_.call = [this](const std::string& f) {
        if (f == "Kit/OnKitSelect") kit = std::clamp(static_cast<int>(menu_.number("Kit/SelectedKit")), 0, 4);
        else if (f == "Kit/DoneSpawnInterface") done();
        else if (f == "Kit/CloseSpawnInterface") done();
        else if (f == "Kit/ScoreboardSpawnInterface") board = true;
        else if (f == "Kit/DoneSpawnScoreboard") board = false;
        else if (f == "Suicide/Suicide") suicide();
        else if (f == "ChangeTeam/ChangeTeam") team_by();
        else if (f == "Scoreboard/ScrollUpAxis" || f == "Scoreboard/ScrollUpAllied") scroll(-1);
        else if (f == "Scoreboard/ScrollDownAxis" || f == "Scoreboard/ScrollDownAllied") scroll(1);
    };
    for (const char* l : {"Scoreboard/AxisScoreboardList", "Scoreboard/AlliedScoreboardList"}) {  // under the heading's words and pictures
        auto& list = menu_.list(l);
        list.stops = {187, 222, 257, 292, 322}, list.dx = 28, list.dy = 13;
    }
    pick_spawn();
    fill();
}

void Ingame::open() {
    if (game_.alive()) team = game_.player_team(), kit = game_.player_kit();
    spawning = true, board = false;
    pick_spawn();
}

void Ingame::pick_spawn() {
    const auto all = game_.spawn_choices(team);
    if (std::none_of(all.begin(), all.end(), [&](const Game::SpawnChoice& c) { return c.group == group; })) group = all.empty() ? -1 : all.front().group;
}

void Ingame::team_by() {
    if (one_side) return;  // the living may change too: it costs them their life when they press Done
    team = 3 - team, group = -1;
    pick_spawn();
}

void Ingame::kit_by(int by) { kit = (kit + by + 5) % 5; }

void Ingame::spawn_by(int by) {
    auto all = game_.spawn_choices(team);
    if (all.empty()) return;
    std::sort(all.begin(), all.end(), [](const Game::SpawnChoice& a, const Game::SpawnChoice& b) { return a.x < b.x; });  // left to right, as on the map
    int at = 0;
    for (size_t i = 0; i < all.size(); ++i)
        if (all[i].group == group) at = static_cast<int>(i);
    const int n = static_cast<int>(all.size());
    group = all[static_cast<size_t>(((at + by) % n + n) % n)].group;
}

void Ingame::done() {
    if (game_.alive() && team != game_.player_team()) game_.suicide();  // changing sides alive: the soldier dies, as the original
    if (!game_.alive()) game_.deploy(team, kit, group);
    spawning = false, board = false;
}

void Ingame::suicide() { game_.suicide(); }

void Ingame::scroll(int by) {
    for (const char* l : {"Scoreboard/AxisScoreboardList", "Scoreboard/AlliedScoreboardList"}) menu_.list(l).scroll(by);
}

void Ingame::weapon_shown(float seconds) { bar_until_ = clock_ + seconds; }  // 0.75: Weapon/WeaponTimeOut in the file

void Ingame::tap(float x, float y) {
    if (spawning && !board && map_.world > 0)
        for (const Game::SpawnChoice& c : game_.spawn_choices(team))
            if (std::hypot(map_.map_u(c.x) - x, map_.map_v(c.z) - y) < 22) {
                group = c.group;
                return;
            }
    if (spawning && !board && x >= 30 && x < 235 && y >= 28 && y < 56) {  // the two tabs at the top of the classes
        if ((x < 135) != (team == 1)) team_by();
        return;
    }
    menu_.point(x, y);
    menu_.tick(0);
    menu_.press(Menu::Select);
}

std::vector<Ingame::Spot> Ingame::spots() const {
    std::vector<Spot> out;
    if (map_.world > 0)
        for (const Game::SpawnChoice& c : game_.spawn_choices(team)) out.push_back({map_.map_u(c.x), map_.map_v(c.z), c.group});
    return out;
}

void Ingame::tick(float dt) {
    clock_ += dt;
    const bool alive = game_.alive();
    if (was_alive_ && !alive) open();          // down: choose again
    if (!was_alive_ && alive) spawning = false, arrow_ = 0;
    was_alive_ = alive;
    // Dead, the screen shut, and not on the way back in (anything that hid it without DONE or CLOSE): nothing else could
    // bring the player back, so it opens again. On the way in but still dead a wave and more later (no spawn point the
    // side holds): again too. (The user, 2026-12-22: the screen lost, only leaving the battle helped.)
    waiting_ = !alive && !spawning ? waiting_ + dt : 0;
    if (!alive && !spawning && !game_.rules().winner && (!game_.deploying() || waiting_ > 25)) open(), waiting_ = 0;
    if (spawning) pick_spawn();
    // The file's own timer clears the arrow after 0.2 s. At the user's wish (2026-12-30: killed "without any
    // indication of who/where/what") it stays 1 s here, and while the player lies dead it stays on the last wound.
    if (game_.hurts != hurts_) {
        hurts_ = game_.hurts, arrow_ = kArrow;
        ahead_ = game_.hurt_from == 0;  // the file has no arrow for a shot from ahead: the one for behind, turned round
    } else if (alive) arrow_ = std::max(0.0f, arrow_ - dt);
    arrow();
    struck_ = game_.strikes != strikes_ ? 1.0f : std::max(0.0f, struck_ - dt / 0.5f);  // shortcut: how long is guessed
    strikes_ = game_.strikes;
    fill();
    menu_.tick(dt);
    arrow();  // again: the file's timer may just have cleared it
    menu_.set("Kit/ShowKit", spawning && !board ? team : 0);  // its own actions may have closed it
}

void Ingame::arrow() {
    if (arrow_ <= 0 || game_.local_kill.empty() != game_.alive()) {  // dead: only of the wound that killed
        // Taken down here too: the file's timer had run out long before when the arrow was held up for a dead
        // player, and it then stayed for the whole next life (seen on the Vita, 2026-12-31).
        if (arrow_on_) arrow_on_ = false, menu_.set("HitFromDir/HitFromDirAlpha", 0.0);
        return;
    }
    arrow_on_ = true;
    menu_.set("HitFromDir/HitFromDir", ahead_ ? 5 : game_.hurt_from + 1), menu_.set("HitFromDir/HitFromDirAlpha", std::max(0.5f, game_.hurt_part));
}

void Ingame::fill() {
    // The original's local kill message: who killed the player and with what, until the player is in again.
    menu_.set("KillMessage/KillMessage", game_.local_kill), menu_.set("KillMessage/ShowKillMessage", game_.local_kill.empty() || (large_pages && (spawning || board)) ? 0.0 : 1.0);
    menu_.set("Kit/ShowKit", spawning && !board ? team : 0);
    menu_.set("Scoreboard/SpawnScoreBoard", board);
    menu_.set("Scoreboard/FromSpawnScoreboard", spawning);
    menu_.set("Kit/IsAlive", game_.alive());
    menu_.set("Kit/SelectedKit", kit);
    menu_.set("Kit/GameKit", game_.player_kit());
    if (spawning)
        for (int k = 0; k < 5; ++k) {
            menu_.set(std::string("Kit/NrOf") + kKitNames[k], game_.kit_count(team, k));
            const std::string n = std::to_string(k + 1);
            auto put = [&](const char* method, const std::string& value) {
                const auto a = game_.kit_settings(team, k, method);
                if (!a.empty() && !a.front().empty()) menu_.set(value, a.front().back());
            };
            put("setkiticon", "Kit/Icons/KitIcon" + n), put("setkitname", "Kit/Strings/KitName" + n), put("setkitactivename", "Kit/Strings/ActiveKitName" + n);
        }
    if (board)
        for (int t = 1; t <= 2; ++t) {
            const std::string side = t == 1 ? "Axis" : "Allied", at = "Scoreboard/" + side;
            auto& list = menu_.list(at + "ScoreboardList");
            const auto all = game_.scores(t);
            list.rows.clear();
            list.selected = -1;
            int points = 0, kills = 0, deaths = 0;
            for (const Game::Score& s : all) {
                if (s.me) list.selected = static_cast<int>(list.rows.size());
                points += s.points, kills += s.kills, deaths += s.deaths;
                list.rows.push_back(s.name + "\t" + std::to_string(s.points) + "\t" + std::to_string(s.kills) + "\t" + std::to_string(s.deaths) + "\t0\t" + std::to_string(list.rows.size() + 1));
            }
            auto put = [&](const char* what, int n) { menu_.set(at + what, static_cast<double>(n)), menu_.set(at + what, std::to_string(n)); };
            put("PlayerTotal", static_cast<int>(all.size())), put("ScoreTotal", points), put("KillsTotal", kills), put("DeathsTotal", deaths), put("PingTotal", 0), put("RoundWon", 0);
            menu_.set("Scoreboard/ShowScrollBar" + side, list.shown > 0 && static_cast<int>(list.rows.size()) > list.shown);
        }
    // The crosshair's lines are hud.cpp's; type 0 draws none here, only the marks of a shot that struck.
    // The submarine's own instruments (the original's HUD nodes). shortcut: the values are given in metres and the air
    // from 0 to 1; how the original scales them (setSubmarineHudDepthModifier) is not known, and the look is unchecked.
    if (float depth, wanted, deepest, periscope, air; game_.sub_info(depth, wanted, deepest, periscope, air) && !spawning && !board) {
        menu_.set("Submarine/ShowSubmarine", 1.0), menu_.set("Submarine/ShowDepthHud", 1.0);
        menu_.set("Submarine/Oxygen", air), menu_.set("Submarine/Depth", depth), menu_.set("Submarine/WantedDepth", wanted);
        menu_.set("Submarine/MaxDepth", deepest), menu_.set("Submarine/MaximumDepth", deepest), menu_.set("Submarine/PeriscopeDepth", periscope);
    } else menu_.set("Submarine/ShowSubmarine", 0.0), menu_.set("Submarine/ShowDepthHud", 0.0);
    // The warning outside the combat area: the original's message and the seconds left
    if (const int left = game_.outside_left(); left >= 0 && !spawning && !board) menu_.set("Outside/OutsideTime", 1.0), menu_.set("Outside/OutsideText", menu_.word("DESSERTION_MESSAGE") + " " + std::to_string(left));
    else menu_.set("Outside/OutsideTime", 0.0);
    // The Recover bar's third mode: a kit part's heat (the rocket pack), as the original's soldier HUD
    if (const float heat = game_.pack_heat(); heat >= 0 && !spawning && !board) menu_.set("Recover/ShowRecover", 3.0), menu_.set("Recover/Recover", heat);
    else menu_.set("Recover/ShowRecover", 0.0);
    menu_.set("CrossHair/ShowCrossHair", struck_ > 0 && game_.alive() && !spawning && !board);
    menu_.set("CrossHair/CrossHairType", 0.0), menu_.set("CrossHair/HitIndicationTime", struck_);
    const bool bar = clock_ < bar_until_ && game_.alive() && !spawning && !board;
    menu_.set("Weapon/SelectingWeapon", bar);
    menu_.set("Weapon/CurrentWeaponTimeOut", 0.0);
    if (bar) {
        const auto icons = game_.kit_settings(game_.player_team(), game_.player_kit(), "addweaponicon");
        menu_.set("Weapon/NumberOfItems", static_cast<double>(icons.size()));
        for (size_t i = 0; i < icons.size() && i < 6; ++i)
            if (!icons[i].empty()) menu_.set("Weapon/Icon/WeaponIcon" + std::to_string(i + 1), icons[i][0]);
        menu_.set("Weapon/WeaponSelect", game_.weapon_place() + 1);
    }
}

void Ingame::hud(HudInfo& h) const {
    if (board) h.bare = true, h.world = 0, h.map_big = false;
    if (!spawning) return;
    h.bare = !game_.alive();
    h.map_big = !board, h.map_left = map_left, h.map_alpha = 1;
    for (const Game::SpawnChoice& c : game_.spawn_choices(team)) h.spots.push_back({c.x, c.z, c.group == group});
    const_cast<Ingame*>(this)->map_ = h;
}

void Ingame::draw(std::vector<HudQuad>& out) {
    const size_t from = out.size();
    menu_.draw(out);
    // Ours (the user's wish, 2026-12-17): no red over the whole screen when hit, the flashing arrow alone.
    out.erase(std::remove_if(out.begin() + static_cast<std::ptrdiff_t>(from), out.end(), [](const HudQuad& q) {
        return q.tex.empty() && q.w >= 800 && q.h >= 600 && q.rgba[0] > 0.9f && q.rgba[1] < 0.1f && q.rgba[2] < 0.1f; }), out.end());
    if (ahead_)
        for (size_t i = from; i < out.size(); ++i)
            if (HudQuad& q = out[i]; q.tex.find("ingame_hit_indicator") != std::string::npos) q.x = 800 - q.x - q.w, q.y = 600 - q.y - q.h, q.angle += 3.14159265f;
}

std::string Ingame::killed_by() const { return game_.alive() ? std::string() : game_.local_kill; }

std::string Ingame::status() const {
    auto word = [&](const char* k) {
        auto w = game_.words.find(k);
        return w == game_.words.end() ? std::string(k) : w->second;
    };
    if (game_.alive()) return "";
    if (spawning && group < 0) return word("RESPAWN_SPAWN_POINT_NOT_SELECTED");
    const std::string time = word("TIME_TO_SPAWN") + " " + std::to_string(static_cast<int>(std::ceil(game_.spawn_wait())));
    if (!spawning) return time;
    for (const Game::SpawnChoice& c : game_.spawn_choices(team))
        if (c.group == group) return word("RESPAWN_SPAWN_POINT_SELECTED") + (game_.spawn_wait() > 0 ? "    " + time : "");
    return time;
}

}  // namespace obf

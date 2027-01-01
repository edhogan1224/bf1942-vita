#include "front.h"

#include "net_browser.h"

#include <algorithm>
#include <sstream>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace obf {

namespace {

// Kept between runs, with the values of the game's own Settings/Default files (SinglePlayerSettings.con, *High.con).
// On the Vita the minimap and crosshair values count in the HUD; picture quality stays the port's own.
const struct Kept { const char* name; double first; } kKept[] = {
    {"Campaign/Team", 2}, {"Skirmish/SkirmishAiSkill", 2}, {"Skirmish/SkirmishBotRatio", 2}, {"Skirmish/SkirmishNrOfLives", 2}, {"Skirmish/SkirmishDifficultyLevel", 3},
    {"Options/General/SkirmishPercentageOfBots", 200}, {"Options/General/SkirmishPercentageOfCpu", 20}, {"Options/General/CampaignPercentageOfBots", 200}, {"Options/General/CampaignPercentageOfCpu", 20},
    {"Campaign/CampaignAiSkill", 2}, {"Campaign/CampaignBotRatio", 2}, {"Campaign/CampaignNrOfLives", 2}, {"Campaign/CampaignDifficultyLevel", 3},
    {"CrossHair/CrossHairRed", 255}, {"CrossHair/CrossHairGreen", 255}, {"CrossHair/CrossHairBlue", 0}, {"Options/General/MinimapTransparency", 20}, {"Options/General/StaticMinimap", 1},
    {"Options/General/ToolTip", 0}, {"Options/General/RadioToolTip", 1},
    {"Options/Sound/MasterVolume", 75}, {"Options/Sound/MusicVolume", 50}, {"Options/Sound/MusicOnOff", 1}, {"Options/Sound/DisableSound", 0}, {"Options/Sound/Channel", 32}, {"Options/Sound/Quality", 2},
    {"Options/Sound/SoundDetail", 3}, {"Options/Sound/LocalizedDialog", 0}, {"Options/Sound/Hardware", 0}, {"Options/Sound/HardwareSupport", 0},
    {"Options/Video/Viewdistance", 100}, {"Options/Video/DetailTexture", 4}, {"Options/Video/Shadows", 1}, {"Options/Video/Lightmaps", 1}, {"Options/Video/EnvironmentMapping", 1}, {"Options/Video/EffectsQuality", 3},
    {"Options/Video/GraphicsQuality", 3}, {"Options/Video/RenderWhenSpawnMenu", 1}, {"Options/Video/Performance", 3},
    {"Options/Controls/Infantry/InfMouseSensitivity", 0.25}, {"Options/Controls/Infantry/InfMouseInvert", 0}, {"Options/Controls/LandSea/LandSeaMouseSensitivity", 0.25}, {"Options/Controls/LandSea/LandSeaMouseInvert", 0},
    {"Options/Controls/Air/AirMouseSensitivity", 0.5}, {"Options/Controls/Air/AirMouseInvert", 1}, {"Options/Controls/Air/AirKeyboardSensitivity", 0.5}, {"Options/Controls/LandSea/LandSeaKeyboardSensitivity", 0.5},
    {"Options/Controls/Air/AirInputType", 1}, {"Options/Controls/LandSea/LandSeaInputType", 1}, {"Options/Controls/Common/MenuMouseSensitivity", 0.25},
};

std::string small(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool ends(const std::string& s, const char* tail) {
    const std::string t = tail;
    return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
}

}  // namespace

std::vector<CustomGame> custom_games(const std::string& game_dir) {
    std::vector<CustomGame> out;
    std::error_code e;
    for (std::filesystem::directory_iterator it(game_dir + "/Mods", e), end; !e && it != end; it.increment(e)) {
        std::ifstream in(it->path().string() + "/init.con");
        if (!in) continue;
        CustomGame g;
        g.folder = g.name = it->path().filename().string();
        for (std::string line; std::getline(in, line);) {
            std::istringstream words(line);
            std::string key, value;
            if (!(words >> key >> value)) continue;
            key = small(key);
            if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
            // XPack1 writes game.setCustomGameVersion, XPack2 game.customGameVersion
            if (ends(key, "customgamename")) g.name = value;
            else if (ends(key, "customgameversion")) g.version = value;
            else if (ends(key, "customgameinfo")) g.info = value;
            else if (ends(key, "customgameurl")) g.url = value;
        }
        out.push_back(g);
    }
    std::sort(out.begin(), out.end(), [](const CustomGame& a, const CustomGame& b) { return small(a.folder) < small(b.folder); });
    return out;
}

Front::Front(Menu& menu, const Vfs& vfs, const std::string& game_dir, const std::string& save_dir, const std::string& mod)
    : games(custom_games(game_dir)), m_(menu), vfs_(vfs), file_(save_dir + "/options.cfg"), dir_(save_dir), mod_(mod) {
    // Read from the original: the list holds the levels with a script for one player, the expansion's and the base game's
    // together, under their names in the lexicon. The others are for several players.
    for (const std::string& n : vfs.levels()) {
        const std::string at = "bf1942/levels/" + small(n) + "/singleplayer";
        if (vfs.has(at + "axis.con") || vfs.has(at + "allied.con")) levels.push_back({n, m_.level_name(n), "../Bf1942/Levels/" + n + "/Menu/thumbnail.tga"});
    }
    std::sort(levels.begin(), levels.end(), [](const Level& a, const Level& b) { return a.name < b.name; });
    for (const Level& l : levels) m_.list("Skirmish/SkirmishLevelsList").rows.push_back(l.name);
    m_.list("Options/Video/DisplayModeList").rows = {"960x544x32"}, m_.list("Options/Video/DisplayModeList").selected = 0;

    // As the original's own start: signed in, at the main menu, the pages not fading from the files' saved state.
    m_.set("Profile/ShowMainProfile", 0), m_.set("Profile/ShowProfile", 0), m_.set("Profile/ProfileName", "Custom");
    m_.list("Profile/ProfileList").rows = {"Custom"}, m_.list("Profile/ProfileList").selected = 0;
    m_.set("IsMainMenu", 1), m_.set("InhibitMenuBehavior", 0), m_.set("PlayBink", 1), m_.set("InitEffect", 0), m_.set("Navigate", -1);
    m_.set("Options/General/PlayerName", "Player"), m_.set("Join/Disconnect/ShowDisconnect", 0);
    m_.set("Skirmish/SkirmishCustom", 0), m_.set("Campaign/CampaignCustom", 0);
    m_.set("Options/Controls/WaitForKey", 0), m_.set("Options/Controls/Conflict/MouseOverAlternate", -1);
    for (const char* box : {"Join/Internet/ShowLegend", "Join/Internet/ShowInternetJoinAddDisconnectConfirm", "Join/Internet/ShowInternetJoinDisconnectConfirm", "Join/Internet/ShowRentServerExitConfirm",
                            "Join/AddServer/ShowAddServer", "Join/Disconnect/ShowDisconnectConfirm", "Join/Lan/ShowLanJoinDisconnectConfirm", "Join/ShowFailedToJoin", "Host/Lan/ShowLanHostDisconnectConfirm",
                            "Host/Internet/ShowInternetHostDisconnectConfirm", "CustomGame/ShowCustomGameDisconnectConfirm", "Campaign/ShowCampaignDisconnectConfirm", "Campaign/ShowCampaignConfirm",
                            "Skirmish/ShowSkirmishDisconnectConfirm", "InfoErrorMessage/ShowInfoText", "InfoErrorMessage/ShowErrorText", "InfoErrorMessage/ShowBigErrorText", "Profile/ShowProfileError",
                            "Profile/ShowDeleteProfile", "Options/Controls/ShowControlsConfirmation", "Options/ShowConfirmText", "Exit/ShowExit", "Splashscreen/IsSplashscreen", "Splashscreen/IsActive"})
        m_.set(box, 0);  // the files keep the state their authors last had
    for (const Kept& k : kKept) m_.set(k.name, k.first);
    load();
    show_campaign();
    Menu::List& custom = m_.list("CustomGame/CustomGameList");
    custom.dx = 17, custom.dy = 4, custom.stops = {178};  // under the page's own headings
    for (const CustomGame& g : games) {
        const bool active = small(g.folder) == small(mod_);
        if (active) custom.selected = static_cast<int>(custom.rows.size());
        std::string name = m_.word(g.name);
        std::replace(name.begin(), name.end(), '_', ' ');
        custom.rows.push_back(name + "\t" + g.version);
        custom.tints.push_back(active ? std::array<float, 3>{0.6796f, 0.7109f, 0.5195f} : std::array<float, 3>{0.8f, 0.8f, 0.8f});  // the original's colours
    }
    show_game();
    controls();
    // The Multiplay pages: the files' own sample lines out (a test server's name, 13000 players), empty lists in.
    for (const char* text : {"Filter/FilterServerEditData", "Filter/FilterPlayersEditData", "Filter/FilterPingEditData", "Filter/FilterGameTypeEditData", "Filter/FilterMapEditData",
                             "ServerInfo/ServerInfoName", "ServerInfo/ServerIpPort", "ServerInfo/ServerPing"})
        m_.set(text, std::string());
    for (const char* count : {"Join/NumServers", "Join/TotServers", "Join/NumPlayers", "Join/ShowServerInfo"}) m_.set(count, 0);
    m_.list("Join/Internet/InternetServerList").stops = {219, 281, 325, 421};  // under the page's own headings
    m_.list("Join/Lan/LanServerList").stops = {195, 267, 323, 417};
    m_.call = [this](const std::string& f) { call(f); };
}

Front::~Front() = default;

// A list asked for anew. Internet: the addresses of servers.txt; local: one broadcast.
void Front::ask(bool lan) {
    const size_t k = lan ? 1 : 0;
    if (browse_[k] && browse_[k]->busy(now_)) return;  // the last question is still out
    std::vector<net::Address> list;
    std::vector<ServerLine> lines;
    if (!lan) {
        std::ifstream in(dir_ + "/servers.txt");
        for (std::string line; std::getline(in, line);) {
            std::istringstream words(line);
            std::string at;
            ServerLine s;
            if (!(words >> at) || at[0] == '#') continue;
            words >> s.query_port;
            if (const size_t colon = at.find(':'); colon != std::string::npos) s.port = std::atoi(at.c_str() + colon + 1), at.resize(colon);
            net::Address a;
            if (s.query_port <= 0 || s.query_port > 65535 || !net::Address::parse(at, static_cast<uint16_t>(s.query_port), a)) continue;  // names are not looked up
            s.address = at, s.name = at;
            list.push_back(a), lines.push_back(s);
        }
    }
    browse_[k] = std::make_unique<net::Browser>();
    asking_[k] = browse_[k]->start(lan, list, now_);
    if (!asking_[k]) {
        browse_[k].reset();
        if (log) log(lan ? "servers: no network for the local list" : "servers: no network for the list");
    }
    if (!lan) lines_[k] = lines;  // the local list keeps what it shows until the new answers are in (tick)
}

void Front::tick(uint32_t now_ms) {
    now_ = now_ms;
    for (size_t k = 0; k < 2; ++k) {
        if (!browse_[k]) continue;
        browse_[k]->poll(now_ms);
        // The local page asks again by itself every few seconds (the original's menu does): the servers listed stay
        // until the new answers are as many, or the asking is over, and the chosen one stays chosen by its address.
        Menu::List& l = m_.list(k ? "Join/Lan/LanServerList" : "Join/Internet/InternetServerList");
        std::vector<ServerLine> fresh = k ? std::vector<ServerLine>() : lines_[k];
        int answered = 0, players = 0;
        for (size_t i = 0; i < browse_[k]->found.size(); ++i) {
            const net::Browser::Found& f = browse_[k]->found[i];
            if (i >= fresh.size()) fresh.emplace_back(), fresh.back().address = f.at.text(), fresh.back().query_port = f.at.port;  // the local list grows as answers come
            ServerLine& s = fresh[i];
            if (!f.answered) continue;
            ++answered, players += f.info.players;
            s.answered = true, s.ping = f.ping, s.name = f.info.name.empty() ? s.address : f.info.name;
            s.map = f.info.map, s.mode = f.info.mode, s.mod = f.info.mod, s.players = f.info.players, s.most = f.info.most, s.password = f.info.password;
            if (f.info.game_port > 0) s.port = f.info.game_port;
        }
        asking_[k] = browse_[k]->busy(now_ms);
        std::vector<ServerLine>& lines = lines_[k];
        if (asking_[k] && fresh.size() < lines.size()) continue;
        const std::string chosen = l.selected >= 0 && l.selected < static_cast<int>(lines.size()) ? lines[static_cast<size_t>(l.selected)].address + ":" + std::to_string(lines[static_cast<size_t>(l.selected)].query_port) : std::string();
        lines = fresh;
        l.selected = -1;
        for (size_t i = 0; i < lines.size(); ++i)
            if (!chosen.empty() && lines[i].address + ":" + std::to_string(lines[i].query_port) == chosen) l.selected = static_cast<int>(i);
        // the original's own page behind: its list and its counts
        l.rows.clear();
        for (const ServerLine& s : lines)
            l.rows.push_back(s.name + "\t" + (s.answered ? std::to_string(s.players) + "/" + std::to_string(s.most) : std::string("-")) + "\t" + (s.ping >= 0 ? std::to_string(s.ping) : std::string("-")) + "\t" +
                             s.mode + "\t" + s.map);
        m_.set("Join/NumServers", answered), m_.set("Join/TotServers", static_cast<double>(lines.size())), m_.set("Join/NumPlayers", players);
        if (!asking_[k]) {
            const std::string say = "servers: " + std::to_string(answered) + " of " + std::to_string(lines.size()) + (k ? " on the local network" : " of servers.txt") + " answered";
            if (log && say != said_[k]) log(say);  // the local page asks every few seconds: said once
            said_[k] = say;
            browse_[k].reset();
        }
    }
}

double Front::option(const std::string& name) const { return m_.number(name); }

SingleGame Front::rules(bool of_campaign) const {
    const std::string page = of_campaign ? "Campaign/Campaign" : "Skirmish/Skirmish";
    auto n = [&](const std::string& name) { return static_cast<int>(std::lround(m_.number(name))); };
    return SingleGame::from(n(page + "AiSkill"), n(page + "BotRatio"), n(page + "NrOfLives"), n(std::string("Options/General/") + (of_campaign ? "Campaign" : "Skirmish") + "PercentageOfBots"));
}

static const char* const kCampaignSettings[] = {"Campaign/CampaignAiSkill", "Campaign/CampaignBotRatio", "Campaign/CampaignNrOfLives", "Campaign/CampaignDifficultyLevel", "Options/General/CampaignPercentageOfBots"};

Campaign Front::current() const {
    Campaign c = campaign;
    if (!c.saved)
        for (size_t i = 0; i < c.settings.size(); ++i) c.settings[i] = static_cast<int>(std::lround(m_.number(kCampaignSettings[i])));
    return c;
}

// The campaign page for the chosen side: the battles so far with the next one last; the settings can be changed until it starts.
void Front::show_campaign() {
    campaign = Campaign::load(vfs_, dir_, m_.number("Campaign/Team") == 1 ? 1 : 2);
    if (campaign.saved)
        for (size_t i = 0; i < campaign.settings.size(); ++i) m_.set(kCampaignSettings[i], campaign.settings[i]);
    m_.set("Campaign/NewCampaignFlag", !campaign.saved), m_.set("Campaign/DisableContinueCampaign", !campaign.saved);
    m_.set("Campaign/FinishedCampaign", campaign.over());
    Menu::List& l = m_.list("Campaign/CampaignLevelsList");
    l.rows.clear(), l.selected = -1, l.top = 0;
    for (int i = 0; i <= campaign.mission && i < static_cast<int>(campaign.order.size()); ++i) {
        l.rows.push_back(m_.level_name(campaign.order[static_cast<size_t>(i)])), l.selected = i;
    }
    if (l.shown) l.top = std::max(0, static_cast<int>(l.rows.size()) - l.shown);
    show_battle();
}

void Front::show_battle() {  // the chosen one's picture and how it went
    const int at = m_.list("Campaign/CampaignLevelsList").selected;
    Menu::List& s = m_.list("Campaign/CampaignStatisticsList");
    s.rows.clear(), s.selected = -1, s.top = 0;
    if (at < 0 || at >= static_cast<int>(campaign.order.size())) return;
    m_.set("Campaign/CampaignMap", "../Bf1942/Levels/" + campaign.order[static_cast<size_t>(at)] + "/Menu/thumbnail.tga");
    const Campaign::Battle& b = campaign.battles[static_cast<size_t>(at)];
    if (!b.played) return;
    const Tally& t = b.tally;
    s.stops = {140};
    s.rows = {m_.word(result_key(b.grade)), m_.word("STATISTICS_SCORE") + "\t" + std::to_string(t.score), m_.word("STATISTICS_KILLS") + "\t" + std::to_string(t.kills), m_.word("STATISTICS_DEATHS") + "\t" + std::to_string(t.deaths),
              m_.word("STATISTICS_SHOTS_FIRD") + "\t" + std::to_string(t.fired), m_.word("STATISTICS_HITS") + "\t" + std::to_string(t.hits), m_.word("STATISTICS_HITRATIO") + "\t" + std::to_string(t.fired ? t.hits * 100 / t.fired : 0) + "%",
              m_.word("STATISTICS_VEHICLES_DESTROYED") + "\t" + std::to_string(t.all_destroyed())};
}

void Front::show_game() {  // the chosen game's description
    const int at = m_.list("CustomGame/CustomGameList").selected;
    if (at < 0 || at >= static_cast<int>(games.size())) return;
    const CustomGame& g = games[static_cast<size_t>(at)];
    m_.set("CustomGame/CustomGameInfo", g.info.empty() ? std::string() : m_.word(g.info)), m_.set("CustomGame/CustomGameUrl", g.url);
}

// The controls page: each line looks its keys up by an index the page keeps beside it.
void Front::controls() {
    static const struct { const char *index, *button, *other; } kButtons[] = {
        {"Infantry/Index/Forward", "Left stick", ""}, {"Infantry/Index/Backward", "Left stick", ""}, {"Infantry/Index/StrafeLeft", "Left stick", ""}, {"Infantry/Index/StrafeRight", "Left stick", ""},
        {"Infantry/Index/Jump", "Cross", ""}, {"Infantry/Index/Walk", "Stick, gently", ""}, {"Infantry/Index/Drop", "Square, held", ""}, {"Infantry/Index/Fire", "R", ""}, {"Infantry/Index/AltFire", "L", ""},
        {"Infantry/Index/Reload", "Square", ""}, {"Infantry/Index/NextWeapon", "Right", ""}, {"Infantry/Index/PrevWeapon", "Left", ""}, {"Infantry/Index/Crouch", "Circle", ""}, {"Infantry/Index/Prone", "Circle, held", ""},
        {"Infantry/Index/Weapon1", "Left / Right", "Touch it"}, {"Infantry/Index/Weapon2", "Left / Right", "Touch it"}, {"Infantry/Index/Weapon3", "Left / Right", "Touch it"},
        {"Infantry/Index/Weapon4", "Left / Right", "Touch it"}, {"Infantry/Index/Weapon5", "Left / Right", "Touch it"}, {"Infantry/Index/Weapon6", "Left / Right", "Touch it"},
        {"LandSea/Index/SpeedUp", "Left stick", ""}, {"LandSea/Index/SlowDown", "Left stick", ""}, {"LandSea/Index/TurnLeft", "Left stick", ""}, {"LandSea/Index/TurnRight", "Left stick", ""},
        {"LandSea/Index/TurretLeft", "Right stick", ""}, {"LandSea/Index/TurretRight", "Right stick", ""}, {"LandSea/Index/Up", "Cross", ""}, {"LandSea/Index/Down", "Square", ""}, {"LandSea/Index/Fire", "R", ""},
        {"LandSea/Index/AltFire", "L", ""}, {"LandSea/Index/DepthCharge", "L", ""}, {"LandSea/Index/Pos1", "Left / Right", "Touch number"}, {"LandSea/Index/Pos2", "Left / Right", "Touch number"}, {"LandSea/Index/Pos3", "Left / Right", "Touch number"},
        {"LandSea/Index/Pos4", "Left / Right", "Touch number"}, {"LandSea/Index/Pos5", "Left / Right", "Touch number"}, {"LandSea/Index/Pos6", "Left / Right", "Touch number"},
        {"Air/Index/SpeedUp", "Left stick", ""}, {"Air/Index/SlowDown", "Left stick", ""}, {"Air/Index/StrafeLeft", "Left stick", ""}, {"Air/Index/StrafeRight", "Left stick", ""}, {"Air/Index/PitchUp", "Right stick", ""},
        {"Air/Index/PitchDown", "Right stick", ""}, {"Air/Index/RollLeft", "Right stick", ""}, {"Air/Index/RollRight", "Right stick", ""}, {"Air/Index/Fire", "R", ""}, {"Air/Index/AltFire", "L", ""},
        {"Air/Index/MouseLook", "Square, held", ""}, {"Air/Index/Pos1", "Left / Right", ""}, {"Air/Index/Pos2", "Left / Right", ""}, {"Air/Index/Pos3", "Left / Right", ""}, {"Air/Index/Pos4", "Left / Right", ""},
        {"Air/Index/Pos5", "Left / Right", ""}, {"Air/Index/Pos6", "Left / Right", ""},
        {"Common/Index/EnterExit", "Triangle", ""}, {"Common/Index/Parachute", "Cross", ""}, {"Common/Index/ShowScoreboard", "Select, held", ""}, {"Common/Index/ShowSpawninterface", "Down, held", ""},
        {"Common/Index/ShowMap", "Select", ""}, {"Common/Index/ZoomMap", "Select", "Touch the map"}, {"Common/Index/Inside", "Down", ""}, {"Common/Index/ChaseRear", "Down", ""}, {"Common/Index/ChaseFront", "Down", ""},
        {"Common/Index/FlyBy", "Down", ""}, {"Common/Index/ToggleCamera", "Down", ""}, {"Common/Index/Pause", "Start", ""}, {"Common/Index/Screenshot", "PS + Start", ""},
        {"Common/Index/Radio1", "Up, then pick", "Touch it"}, {"Common/Index/Radio2", "Up, then pick", "Touch it"}, {"Common/Index/Radio3", "Up, then pick", "Touch it"}, {"Common/Index/Radio4", "Up, then pick", "Touch it"},
        {"Common/Index/Radio5", "Up, then pick", "Touch it"}, {"Common/Index/Radio6", "Up, then pick", "Touch it"}, {"Common/Index/Radio7", "Up, then pick", "Touch it"}, {"Common/Index/Radio8", "Up, then pick", "Touch it"},
    };
    for (const char* page : {"commoncontrolspage1", "commoncontrolspage2", "commoncontrolspage3", "infantrycontrolspage1", "infantrycontrolspage2", "landseacontrolspage1", "landseacontrolspage2", "aircontrolspage1", "aircontrolspage2"})
        m_.open(page);
    for (int i = 0; i < 90; ++i) m_.set_item("Options/Controls/Key/PrimaryKeyList", i, ""), m_.set_item("Options/Controls/Key/AlternateKeyList", i, "");
    for (const auto& b : kButtons) {
        const std::string name = std::string("Options/Controls/") + b.index;
        double i = m_.number(name + "Index");
        if (i == 0) i = m_.number(name);  // the radio's are named without it
        m_.set_item("Options/Controls/Key/PrimaryKeyList", static_cast<int>(i), b.button), m_.set_item("Options/Controls/Key/AlternateKeyList", static_cast<int>(i), b.other);
    }
}

void Front::load() {
    std::ifstream in(file_);
    std::string key, value, map;
    bool known = false;
    while (in >> key && std::getline(in >> std::ws, value)) {
        if (key == "map") map = value;
        else if (key == "rules") known = std::atoi(value.c_str()) >= 3;
        else if (!known && key.find("PercentageOfBots") != std::string::npos) continue;  // the default was 100 before
        else if (key == "name") m_.set("Options/General/PlayerName", value);
        else if (std::any_of(std::begin(kKept), std::end(kKept), [&](const Kept& k) { return key == k.name; })) m_.set(key, std::atof(value.c_str()));
    }
    pick("Skirmish/SkirmishLevelsList", map.empty() ? "Battleaxe" : map);  // SinglePlayerSettings.con: setSkirmishMap
}

void Front::save() const {
    std::ofstream out(file_);
    out << "rules 3\n";
    for (const Kept& k : kKept) out << k.name << ' ' << m_.number(k.name) << '\n';
    out << "name " << m_.text("Options/General/PlayerName") << '\n';
    const int s = m_.list("Skirmish/SkirmishLevelsList").selected;
    if (s >= 0 && s < static_cast<int>(levels.size())) out << "map " << levels[static_cast<size_t>(s)].file << '\n';
}

void Front::pick(const std::string& list, const std::string& map) {
    Menu::List& l = m_.list(list);
    for (size_t i = 0; i < levels.size(); ++i)
        if (small(levels[i].file) == small(map)) l.selected = static_cast<int>(i);
    if (l.selected < 0 && !levels.empty()) l.selected = 0;
    if (l.selected >= 0) m_.set("Skirmish/SkirmishMap", levels[static_cast<size_t>(l.selected)].thumbnail);
    if (l.selected >= 0 && l.shown) l.top = std::max(0, std::min(l.selected, static_cast<int>(levels.size()) - l.shown));
}

void Front::call(const std::string& f) {
    if (f.rfind("Sound/PlayMenu", 0) == 0) {
        if (sound) sound(f.substr(14));
        return;
    }
    if (log) log("menu: " + f);
    Menu::List& sk = m_.list("Skirmish/SkirmishLevelsList");
    if (f == "Exit/Exit") quit = true;
    else if (f == "Skirmish/InitSkirmish") pick("Skirmish/SkirmishLevelsList", sk.selected >= 0 ? levels[static_cast<size_t>(sk.selected)].file : "");
    else if (f == "Skirmish/SelectSkirmishLevel") pick("Skirmish/SkirmishLevelsList", sk.selected >= 0 ? levels[static_cast<size_t>(sk.selected)].file : "");
    else if (f == "Skirmish/StartSkirmish") {
        if (sk.selected >= 0 && sk.selected < static_cast<int>(levels.size())) save(), start_campaign = false, start = levels[static_cast<size_t>(sk.selected)].file;
    } else if (f == "Campaign/InitCampaign" || f == "Campaign/SelectCampaign" || f == "Campaign/ContinueCampaign") show_campaign();
    else if (f == "Campaign/SelectCampaignLevel") show_battle();
    else if (f == "CustomGame/InitCustomGame" || f == "CustomGame/SelectCustomGame") show_game();
    else if (f == "CustomGame/ActivateCustomGame") {
        if (const int at = m_.list("CustomGame/CustomGameList").selected; at >= 0 && at < static_cast<int>(games.size())) save(), activate = games[static_cast<size_t>(at)].folder;
    }
    else if (f == "Campaign/NewCampaign") {
        if (campaign.saved && m_.number("Campaign/ShowCampaignConfirm") != 1) return m_.set("Campaign/ShowCampaignConfirm", 1);  // it would be overwritten: asked first
        m_.set("Campaign/ShowCampaignConfirm", 0);
        Campaign::erase(dir_, campaign.team);
        show_campaign();
    } else if (f == "Campaign/StartCampaign") {
        if (campaign.over()) return m_.set("Campaign/ShowCampaignConfirm", 1);
        if (!campaign.order.empty()) save(), start_campaign = true, start = campaign.map();
    } else if (f == "PostShowEvent") m_.set("IsMainMenu", 1);
    else if (f == "Join/Internet/StartInternetJoin" || f == "Join/Internet/RefreshInternetServers" || f == "Join/Internet/UpdateInternetServers") ask(false);
    else if (f == "Join/Lan/StartLanJoin" || f == "Join/Lan/UpdateLanServers") ask(true);
    else if (f == "Join/Internet/JoinInternetGame" || f == "Join/Lan/JoinLanGame") {
        const bool lan = f == "Join/Lan/JoinLanGame";
        const int at = m_.list(lan ? "Join/Lan/LanServerList" : "Join/Internet/InternetServerList").selected;
        const std::vector<ServerLine>& from = servers(lan);
        if (online_open && at >= 0 && at < static_cast<int>(from.size())) save(), join = from[static_cast<size_t>(at)].address + " " + std::to_string(from[static_cast<size_t>(at)].port);
    }
    else if (f.find("/ScrollUp") != std::string::npos || f.find("/ScrollDown") != std::string::npos) {
        const bool up = f.find("/ScrollUp") != std::string::npos;
        const size_t slash = f.find('/', f.rfind("Video/") != std::string::npos ? f.rfind("Video/") : 0);
        m_.list(f.substr(0, slash + 1) + f.substr(slash + (up ? 9 : 11))).scroll(up ? -1 : 1);
    } else if (f.rfind("Options/", 0) == 0 && f.find("/Save") != std::string::npos) save();
    else if (f.rfind("Options/", 0) == 0 && f.find("/Load") != std::string::npos && ends(f, "Options")) load();  // cancels what was not saved
}

}  // namespace obf

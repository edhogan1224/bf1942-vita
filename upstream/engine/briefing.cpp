#include "briefing.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace obf {

namespace {

// The value of game.<what> in the level's menu/init.con; "" if it is not there.
std::string level_setting(const Vfs& vfs, const std::string& level, const std::string& what) {
    const std::string path = "bf1942/levels/" + Vfs::key(level) + "/menu/init.con";
    if (!vfs.has(path)) return "";
    const std::vector<uint8_t> d = vfs.read(path);
    std::istringstream in(std::string(d.begin(), d.end()));
    for (std::string line; std::getline(in, line);) {
        std::istringstream words(line);
        std::string key, value;
        words >> key >> value;
        if (Vfs::key(key) == "game." + what) return value;
    }
    return "";
}

std::string word(const Game& g, const std::string& key) {
    const auto w = g.words.find(key);
    return w == g.words.end() ? "" : w->second;
}

void single_player(Menu& m) {  // the parts for joining a server off
    for (const char* n : {"Join/ShowFailedToJoin", "Password/ShowPassword", "TransitionEffect", "StartingGame", "InhibitMenuBehavior", "Load/ShowDefaultLoadingPicture"}) m.set(n, 0.0);
}

}  // namespace

void briefing_page(Menu& menu, const Vfs& vfs, const std::string& level, int team, bool campaign) {
    single_player(menu);
    menu.set("ShowDebriefing", 0.0), menu.set("Load/LoadState", 0.0), menu.set("StartingGame", campaign ? 1.0 : 0.0);
    const std::string side = team == 2 ? "allied" : "axis";
    auto text = [&](const std::string& what) {
        const std::string key = level_setting(vfs, level, "set" + side + what), t = menu.word(key);
        return t == key ? std::string() : t;  // the hints' keys have no text
    };
    std::string told = campaign ? text("campaign") : text("skirmish");
    if (told.empty()) told = text("campaign");
    menu.set("Briefing/BriefingText", told), menu.set("Briefing/ObjectivesText", text("objectives")), menu.set("Briefing/HintsText", text("hints"));
    menu.set("Briefing/BriefingPicture", "../Bf1942/Levels/" + level + "/Menu/briefing.tga");
    const std::string picture = level_setting(vfs, level, "setloadpicture");
    if (!picture.empty()) menu.set("Load/LoadPicture", picture);
    menu.set("Load/LevelName", menu.level_name(level));
    menu.set("Briefing/EscapeToCancel", std::string());  // loading cannot be stopped here
}

Tally tally_of(const Game& game) {
    Tally t = game.tally;
    for (const Game::Score& s : game.scores(game.player_team()))
        if (s.me) t.score = s.points, t.kills = s.kills, t.deaths = s.deaths;
    return t;
}

int grade_of(const Game& game) {
    const int g = game.rules().grade();
    return game.rules().winner == game.player_team() ? g : -g;
}

static void deeds(Menu& menu, const Tally& t) {
    auto& l = menu.list("Debriefing/DebriefingStatisticsList");
    auto row = [&](const char* key, const std::string& v) { l.rows.push_back(menu.word(key) + "\t" + v); };
    row("DEBRIEFING_BULLETS_FIRED", std::to_string(t.fired)), row("DEBRIEFING_BULLETS_HIT", std::to_string(t.hits));
    row("DEBRIEFING_HIT_RATIO", std::to_string(t.fired ? t.hits * 100 / t.fired : 0) + "%");
    row("DEBRIEFING_OVERALL_VEHICLES_DESTROYED", std::to_string(t.all_destroyed()));
    static const char* kKinds[] = {"TANKS", "AIRPLANES", "SUPPORT_VEHICLES", "STATIONARY_WEAPONS", "CARRIERS", "DESTROYERS", "BATTLESHIPS", "SUBMARINES"};
    for (size_t i = 0; i < t.destroyed.size(); ++i)
        if (t.destroyed[i]) row((std::string("DEBRIEFING_") + kKinds[i] + "_DESTROYED").c_str(), std::to_string(t.destroyed[i]));
}

void ending_text(Menu& menu, const Campaign& c) {
    const std::string t = menu.text("Debriefing/DebriefingText"), tail = "_HISTORIC";
    if (menu.number("Debriefing/ShowCampaignDebriefing") == 0 || (t.size() > tail.size() && t.compare(t.size() - tail.size(), tail.size(), tail) == 0)) menu.set("Debriefing/DebriefingText", menu.word(c.ending_key()));
}

void ending_page(Menu& menu, const Campaign& c) {
    single_player(menu);
    menu.set("StartingGame", 1.0), menu.set("ShowDebriefing", 3.0), menu.set("CampaignVictory", c.ending), menu.set("Debriefing/ShowCampaignDebriefing", 0.0), menu.set("Debriefing/ShowHeading", 1.0);
    menu.set("CampaignScore", c.percent()), menu.set("MaxCampaignScore", 100.0);
    ending_text(menu, c);
    menu.set("Debriefing/DebriefingHeading", menu.word(std::string("DEBRIEFING_") + (c.team == 2 ? "ALLIED_" : "AXIS_") + (c.ending <= 6 ? "VICTORY" : "DEFEAT")));
    auto& l = menu.list("Debriefing/DebriefingStatisticsList");
    l.rows.clear(), l.stops = {220}, l.selected = -1;
    deeds(menu, c.total());
}

void result_page(Menu& menu, const Vfs& vfs, const std::string& level, const Game& game, const Campaign* after) {
    single_player(menu);
    menu.set("StartingGame", after ? 1.0 : 0.0);
    if (after) menu.set("CampaignScore", after->percent()), menu.set("MaxCampaignScore", 100.0);
    const HudInfo h = game.hud_info();
    const int team = game.player_team();
    const int grade = grade_of(game);
    menu.set("ShowDebriefing", 1.0), menu.set("Debriefing/ShowHeading", 0.0);  // that heading is the campaign's
    menu.set("AxisTicket", std::to_string(h.tickets[0])), menu.set("AlliedTicket", std::to_string(h.tickets[1]));
    menu.set("Debriefing/DebriefingHeading", menu.word(result_key(grade)));
    const std::string key = !grade ? "" : level_setting(vfs, level, std::string("set") + (team == 2 ? "allied" : "axis") + "debriefing" + (std::abs(grade) == 1 ? "minor" : "major") + (grade > 0 ? "victory" : "defeat"));
    menu.set("Debriefing/DebriefingText", word(game, key));
    std::vector<Game::Score> all = game.scores(1);
    for (const Game::Score& s : game.scores(2)) all.push_back(s);
    std::stable_sort(all.begin(), all.end(), [](const Game::Score& a, const Game::Score& b) { return a.points > b.points; });
    auto& best = menu.list("Debriefing/DebriefingList");
    best.rows.clear(), best.stops = {233, 282, 333}, best.dx = 28, best.dy = 4, best.selected = -1;  // under the pictures at the top
    auto& mine = menu.list("Debriefing/DebriefingStatisticsList");
    mine.rows.clear(), mine.stops = {220}, mine.selected = -1;
    for (size_t i = 0; i < all.size(); ++i) {
        const Game::Score& s = all[i];
        if (i < 3) best.rows.push_back(s.name + "\t" + std::to_string(s.points) + "\t" + std::to_string(s.kills) + "\t" + std::to_string(s.deaths));
        if (!s.me) continue;
        mine.rows.push_back(word(game, "STATISTICS_SCORE") + "\t" + std::to_string(s.points));
        mine.rows.push_back(word(game, "STATISTICS_KILLS") + "\t" + std::to_string(s.kills));
        mine.rows.push_back(word(game, "STATISTICS_DEATHS") + "\t" + std::to_string(s.deaths));
    }
    deeds(menu, game.tally);
}

}  // namespace obf

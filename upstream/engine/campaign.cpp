#include "campaign.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace obf {

namespace {

// shortcut: the original has a table of each, by mission; their values are unread, so one value stands for all of them.
// Below the lowest the war is lost early, the highest caps the score. They agree with what is known: the score starts
// at 2, one lost battle costs at most 6, and the last judgement's steps run from -3 to 24.
constexpr int kLowest = -4, kHighest = 30;

std::string file_of(const std::string& dir, int team) { return dir + "/campaign" + std::to_string(team) + ".cfg"; }

}  // namespace

int Tally::all_destroyed() const {
    int n = 0;
    for (int d : destroyed) n += d;
    return n;
}

void Tally::add(const Tally& t) {
    fired += t.fired, hits += t.hits, score += t.score, kills += t.kills, deaths += t.deaths;
    for (size_t i = 0; i < destroyed.size(); ++i) destroyed[i] += t.destroyed[i];
}

SingleGame SingleGame::from(int ai_skill, int bot_ratio, int lives, int percent) {
    static const float kEnemies[] = {1, 4 / 3.0f, 2, 3};
    static const int kTickets[] = {1, 5, 10, 20};
    auto step = [](int v) { return static_cast<size_t>(std::clamp(v, 1, 4) - 1); };
    SingleGame g;
    g.skill = 0.25f * static_cast<float>(step(ai_skill) + 1);
    g.enemy = kEnemies[step(bot_ratio)];
    g.death_tickets = kTickets[step(lives)];
    g.percent = std::clamp(percent, 1, 1000);
    return g;
}

int SingleGame::players(int level_players) const { return std::clamp(level_players * percent / 100, 2, 64); }

std::vector<std::string> Campaign::read_order(const Vfs& vfs) {
    std::vector<std::string> out;
    if (!vfs.has("bf1942/game/campaignmaplist.con")) return out;
    const std::vector<uint8_t> d = vfs.read("bf1942/game/campaignmaplist.con");
    std::istringstream in(std::string(d.begin(), d.end()));
    for (std::string line; std::getline(in, line);) {
        std::istringstream words(line);
        std::string key, map;
        if (words >> key >> map && Vfs::key(key) == "game.addlevel") out.push_back(map);
    }
    return out;
}

Campaign Campaign::load(const Vfs& vfs, const std::string& dir, int team) {
    Campaign fresh;
    fresh.team = team, fresh.order = read_order(vfs), fresh.battles.resize(fresh.order.size());
    for (const char* tail : {"", ".new"}) {  // .new: switched off between writing and renaming
        std::ifstream in(file_of(dir, team) + tail);
        if (!in) continue;
        Campaign c = fresh;
        bool whole = false;
        std::string line;
        while (std::getline(in, line)) {
            std::istringstream w(line);
            std::string key;
            w >> key;
            if (key == "mission") w >> c.mission;
            else if (key == "score") w >> c.score;
            else if (key == "ending") w >> c.ending;
            else if (key == "settings") for (int& s : c.settings) w >> s;
            else if (key == "battle") {
                std::string map;
                Battle b;
                b.played = true;
                w >> map >> b.grade >> b.tally.fired >> b.tally.hits >> b.tally.score >> b.tally.kills >> b.tally.deaths;
                for (int& n : b.tally.destroyed) w >> n;
                for (size_t i = 0; w && i < c.order.size(); ++i)
                    if (Vfs::key(c.order[i]) == Vfs::key(map)) c.battles[i] = b;
            } else if (key == "end") whole = true;
        }
        if (!whole || c.mission < 0 || c.mission >= static_cast<int>(c.order.size()) || c.ending < 0 || c.ending > 12) continue;
        c.saved = true;
        return c;
    }
    return fresh;
}

bool Campaign::save(const std::string& dir) {
    const std::string file = file_of(dir, team);
    {
        std::ofstream out(file + ".new");
        out << "mission " << mission << "\nscore " << score << "\nending " << ending << "\nsettings";
        for (int s : settings) out << ' ' << s;
        out << '\n';
        for (size_t i = 0; i < battles.size(); ++i) {
            const Battle& b = battles[i];
            if (!b.played) continue;
            out << "battle " << order[i] << ' ' << b.grade << ' ' << b.tally.fired << ' ' << b.tally.hits << ' ' << b.tally.score << ' ' << b.tally.kills << ' ' << b.tally.deaths;
            for (int n : b.tally.destroyed) out << ' ' << n;
            out << '\n';
        }
        out << "end\n";
        out.close();
        if (!out) return false;
    }
    std::remove(file.c_str());  // the Vita does not rename over a file
    if (std::rename((file + ".new").c_str(), file.c_str()) != 0) return false;
    return saved = true;
}

void Campaign::erase(const std::string& dir, int team) {
    std::remove(file_of(dir, team).c_str());
    std::remove((file_of(dir, team) + ".new").c_str());
}

void Campaign::fought(int grade, const Tally& t) {
    if (over() || order.empty()) return;
    Battle& b = battles[static_cast<size_t>(mission)];
    b.played = true, b.grade = grade, b.tally = t;
    score = std::min(score + (grade > 0 ? grade : 2 * grade), kHighest);
    const int side = team == 2 ? 0 : 3;
    if (score < kLowest) ending = 7 + side;
    else if (mission + 1 < static_cast<int>(order.size())) ++mission;
    else ending = side + (score >= 24 ? 1 : score >= 19 ? 2 : score >= 10 ? 3 : score >= 4 ? 9 : score >= -3 ? 8 : 7);
}

int Campaign::percent() const { return std::clamp((score - kLowest) * 100 / (kHighest - kLowest), 0, 100); }

Tally Campaign::total() const {
    Tally t;
    for (const Battle& b : battles) t.add(b.tally);
    return t;
}

std::string Campaign::ending_key() const {
    if (!over()) return "";
    static const char* kGrade[] = {"TOTAL", "MAJOR", "MINOR"};
    const bool won = ending <= 6, allied = (ending - 1) / 3 % 2 == 0;
    return std::string("DEBRIEFING_") + (allied ? "ALLIED_" : "AXIS_") + kGrade[(ending - 1) % 3] + (won ? "_VICTORY" : "_DEFEAT");
}

std::string result_key(int grade) {
    static const char* kGrade[] = {"MINOR", "MAJOR", "TOTAL"};
    if (!grade) return "DEBRIEFING_DRAW";
    return std::string("DEBRIEFING_") + kGrade[std::min(std::abs(grade), 3) - 1] + (grade > 0 ? "_VICTORY" : "_DEFEAT");
}

}  // namespace obf

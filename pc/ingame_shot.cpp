// A battle without graphics, with the spawn screen, scoreboard and weapon bar saved as pictures:
// ingame_shot <BF1942_DIR> <map> [allied|axis]
#include <cstdio>
#include <cstdlib>
#include <iterator>

#include "big_battle.h"
#include "briefing.h"
#include "game.h"
#include "ingame.h"
#include "shot.h"
#include "terrain.h"

int main(int argc, char** argv) {
    if (argc < 3) return 1;
    const std::string dir = argv[1], map = argv[2], lvl = "bf1942/levels/" + lower(map) + "/";
    Vfs vfs;
    const char* own = std::getenv("MOD");  // an expansion: XPack1, XPack2
    const std::string mod = own ? own : "bf1942";
    vfs.mount_mod(dir, mod);
    const auto words = lexicon_load(vfs);
    auto text = [](const std::vector<uint8_t>& d) { return std::string(d.begin(), d.end()); };
    const Font font = font_parse(text(vfs.read("font/bf1942.font")));
    const TerrainInfo info = parse_terrain_con(text(vfs.read(lvl + "init/terrain.con")));
    const Heightmap hm = load_heightmap(vfs.read(info.heightmap + ".raw"), info.y_scale);
    Con con(vfs);
    con.load_game();
    con.run("bf1942/game/materialmanagersettings.con");
    con.run("animations/animationstates.con");
    const std::string side = argc > 3 ? argv[3] : "";
    con.load_level(map, side.empty() ? "conquest" : "singleplayer" + side);
    std::map<std::string, int> skipped;
    std::vector<SpawnPoint> spawns;
    std::vector<DrawItem> scene = build_scene(con, vfs, skipped, {}, &spawns);
    GameOptions opt;
    const int team = side == "axis" ? 1 : 2;
    opt.play = std::to_string(team), opt.max_players = 32, opt.choose_spawn = true;
    if (!side.empty()) opt.single_player(SingleGame::from(2, 2, 2, 100), team, con);
    Camera cam;
    Game game(vfs, con, hm, info, scene, spawns, opt, cam, true);
    game.words = words;
    game.name_soldiers(map);
    Menu menu(vfs, words, "ingame");
    Ingame in(menu, game, map);
    BigMenu big(menu);  // the Vita's pages over it
    BigBattle pages(big, &in);
    std::vector<HudQuad> drawn;
    big.page = [&](BigMenu&) { pages.build(drawn); };
    float t = 0;
    auto run = [&](float s) {
        for (const float end = t + s; t < end; t += 1 / 30.0f) {
            game.step(t, 1 / 30.0f, {}), game.pose(), in.tick(1 / 30.0f);
            game.sounds.clear();
        }
    };
    auto words_of = [](const Menu& m, const char* name, const std::vector<HudQuad>& qs) {  // WORDS=1: the controls, words and pictures the Vita pages read
        if (!std::getenv("WORDS")) return;
        std::printf("##### %s\n", name);
        for (auto& q : qs)
            if (!q.tex.empty() && q.tex.rfind("font", 0) != 0) std::printf("  pic %s %.0f,%.0f %.0fx%.0f a%.2f\n", q.tex.c_str(), q.x, q.y, q.w, q.h, q.rgba[3]);
        for (auto& k : m.controls()) std::printf("  ctl %d %.0f,%.0f %.0fx%.0f v%.2f%s %s %d\n", k.kind, k.x, k.y, k.w, k.h, k.value, k.lit ? " lit" : "", k.list.c_str(), k.row);
        for (auto& s : m.words()) std::printf("  txt %.0f,%.0f w%.0f a%.1f [%s]\n", s.x, s.y, s.w, s.alpha, s.s.substr(0, 60).c_str());
    };
    auto shot = [&](const char* name) {
        drawn.clear(), in.draw(drawn), big.update({}, 0);  // first: the Vita's spawn screen moves the map
        HudInfo h = game.hud_info();
        h.pad = true, h.cross[2] = 0;
        if (std::getenv("HURT")) h.hp = 33;
        in.hud(h);
        std::vector<HudQuad> quads = hud_layout(font, h, 960, 544), over;
        in.draw(over);
        for (HudQuad& q : over) q.x *= 1.2f, q.w *= 1.2f, q.y *= 544 / 600.0f, q.h *= 544 / 600.0f, quads.push_back(q);
        save(vfs, quads, name, 960, 544, font.texture.substr(0, font.texture.rfind('.')));
        words_of(menu, name, over);
        if (pages.laid_out) {  // the same with the Vita's page: the battle's own HUD and map, the larger page over it
            HudInfo v = game.hud_info();
            v.pad = true, v.cross[2] = 0;
            in.hud(v);
            std::vector<HudQuad> view = hud_layout(font, v, 960, 544);
            big.draw(view);
            save(vfs, view, std::string("v") + name, 960, 544, font.texture.substr(0, font.texture.rfind('.')));
            std::printf("  vita page: focus %s, %zu items\n", big.focus.c_str(), big.items.size());
        }
        std::printf("%s: alive %d, team %d, kit %d, weapon %s, hp %d, %s\n", name, game.alive(), game.player_team(), game.player_kit(), h.weapon.c_str(), h.hp, in.status().c_str());
    };
    run(1), shot("spawn1.ppm");
    if (std::getenv("PRESS")) {  // the Vita's spawn screen by input: a finger on Medic, then Right (the next spawn point), then L (the side)
        auto press = [&](BigMenu::Input i) {
            drawn.clear(), in.draw(drawn), big.update(i, 1 / 30.0f);
            drawn.clear(), in.draw(drawn), big.update({}, 1 / 30.0f), run(0.1f);
        };
        BigMenu::Input f;
        f.touch = true, f.tx = 60, f.ty = 84 + 3 * 80 + 38;
        const int group = in.group;
        press(f), std::printf("PRESS medic: kit %d (3 is Medic), focus %s\n", in.kit, big.focus.c_str());
        BigMenu::Input r;
        r.held = BigMenu::kRight, press(r), std::printf("PRESS right: spawn group %d -> %d\n", group, in.group);
        for (const Ingame::Spot& s : in.spots())  // a finger on each spawn point on the map
            if (s.group != in.group) {
                BigMenu::Input p;
                p.touch = true, p.tx = s.x * 1.2f + 9, p.ty = s.y * 544 / 600.0f - 9;  // a little off its middle
                press(p), std::printf("PRESS spot at %.0f,%.0f: group %d (wanted %d), focus %s\n", p.tx, p.ty, in.group, s.group, big.focus.c_str());
            }
        shot("vspot.ppm");  // the focus on a spawn point
        big.focus = "kit3";
        r.held = BigMenu::kL, press(r), std::printf("PRESS L: team %d (one side %d)\n", in.team, in.one_side);
        r.held = BigMenu::kUp, press(r), std::printf("PRESS up: kit %d, focus %s\n", in.kit, big.focus.c_str());
        r.held = BigMenu::kCross, press(r), std::printf("PRESS cross: spawning %d, kit %d\n", in.spawning, in.kit);
        in.open(), run(0.1f);
    }
    in.team_by(), in.kit_by(1), in.spawn_by(1), run(0.2f), shot("spawn2.ppm");
    in.team_by(), in.kit_by(-2), run(0.1f), in.done(), run(0.5f), in.weapon_shown(), run(0.1f), shot("bar.ppm");
    if (std::getenv("HITS")) {  // the game's own marks: hurt from each side, and the crosshair when a shot strikes
        auto list = [&](const char* what) {
            std::vector<HudQuad> q;
            menu.tick(0.0f), in.draw(q), std::printf("%s:", what);
            for (auto& x : q) std::printf(" [%s %.0f,%.0f %.0fx%.0f rgba %.2f %.2f %.2f %.2f]", x.tex.c_str(), x.x, x.y, x.w, x.h, x.rgba[0], x.rgba[1], x.rgba[2], x.rgba[3]);
            std::printf("\n");
        };
        list("nothing");
        for (int d = 1; d <= 8; ++d) menu.set("HitFromDir/HitFromDir", d), menu.set("HitFromDir/HitFromDirAlpha", 0.3), menu.set("CrossHair/ShowCrossHair", 1.0), menu.set("CrossHair/CrossHairType", 0.0), menu.set("CrossHair/HitIndicationTime", 1.0), list(std::to_string(d).c_str()), shot(("hit" + std::to_string(d) + ".ppm").c_str()) ;
        menu.set("HitFromDir/HitFromDir", 0.0), menu.set("CrossHair/ShowCrossHair", 1.0), menu.set("CrossHair/ShowCenterPoint", 0.0);
        for (int type = 0; type < 5; ++type)
            for (double ht : {0.0, 0.1, 1.0})
                menu.set("CrossHair/CrossHairType", type), menu.set("CrossHair/HitIndicationTime", ht), menu.set("CrossHair/Deviation", 5.0), menu.set("CrossHair/Radius", 5.0), list(("cross " + std::to_string(type) + " time " + std::to_string(ht)).c_str());
        return 0;
    }
    for (int k = 0; k < 4; ++k) {
        GameInput g;
        g.select = game.next_weapon(1);
        game.step(t, 1 / 30.0f, g), std::printf("weapon %s, place %d\n", game.hud_info().weapon.c_str(), game.weapon_place());
    }
    {  // the port's pause menu, larger (its rows as vita/game/main.cpp gives them), over the battle; Down twice, Right
        BigMenu pause(menu);
        bool hd = true, sights = true;
        pause.page = [&](BigMenu& b) {
            pause_page(b, "PAUSED", {{"Back to the battle", "", [] {}, {}}, {"Start this battle again", "", [] {}, {}}, {"Leave the battle: main menu", "", [] {}, {}}, {"Quit the game", "", [] {}, {}},
                                     {"Buttons and touch", "", [] {}, {}}, {"Larger textures (next battle)", hd ? "On" : "Off", [&] { hd = !hd; }, [&](int) { hd = !hd; }},
                                     {"Aim down sights", sights ? "On" : "Off", [&] { sights = !sights; }, [&](int) { sights = !sights; }}});
        };
        auto key = [&](unsigned k) { BigMenu::Input i; i.held = k; pause.update(i, 1 / 30.0f), pause.update({}, 1 / 30.0f); };
        pause.update({}, 0);
        for (int k = 0; k < 5; ++k) key(BigMenu::kDown);
        key(BigMenu::kRight);
        HudInfo v = game.hud_info();
        v.pad = true;
        std::vector<HudQuad> view = hud_layout(font, v, 960, 544);
        pause.draw(view);
        save(vfs, view, "vpause.ppm", 960, 544, font.texture.substr(0, font.texture.rfind('.')));
        std::printf("pause: focus %s, larger textures %d\n", pause.focus.c_str(), hd);
    }
    if (std::getenv("LOST")) {  // the spawn screen shut while dead (the old Circle): does it come back, does the player?
        game.suicide(), run(1);
        std::printf("LOST dead: alive %d, spawning %d\n", game.alive(), in.spawning);
        if (std::string(std::getenv("LOST")) == "done") in.done();  // DONE: in at the next wave
        else in.spawning = false;  // what the old Circle did
        for (int s = 0; s < 6; ++s) run(5), std::printf("LOST +%d s: alive %d, spawning %d, deploying %d\n", (s + 1) * 5, game.alive(), in.spawning, game.deploying());
        return 0;
    }
    run(90), in.board = true, run(0.2f), shot("board.ppm"), in.board = false;
    game.suicide(), run(1), shot("dead.ppm");
    in.team_by(), in.kit_by(1), in.done(), run(25), shot("other.ppm");
    Menu page(vfs, words, "loadmenu");
    std::vector<HudQuad> quads;
    BigMenu big_page(page);
    BigBattle load_pages(big_page);
    big_page.page = [&](BigMenu&) { load_pages.build(quads); };
    auto picture = [&](const char* name, float percent) {
        page.set("Load/LoadPercent", percent);
        for (int k = 0; k < 10; ++k) page.tick(0.03f), quads.clear(), page.draw(quads);
        save(vfs, quads, name);
        words_of(page, name, quads);
        big_page.update({}, 0);
        std::vector<HudQuad> view;
        for (const HudQuad& q : quads)  // the original's backdrop: its black and its pictures across the page
            if (q.tex.empty() ? (q.u0 < 0 && q.w >= 800) : q.w >= 700) view.push_back(q), view.back().x *= 1.2f, view.back().w *= 1.2f, view.back().y *= 544 / 600.0f, view.back().h *= 544 / 600.0f;
        big_page.draw(view);
        save(vfs, view, std::string("v") + name, 960, 544);
        std::printf("  vita page: focus %s, %zu items\n", big_page.focus.c_str(), big_page.items.size());
    };
    page.call = [](const std::string& f) { std::printf("missing nothing: the page calls %s\n", f.c_str()); };
    auto click = [&](float x, float y) {
        page.point(x, y), page.tick(0.03f), page.press(Menu::Select);
        for (int k = 0; k < 30; ++k) page.tick(0.03f);
        page.point(1, 1);
    };
    briefing_page(page, vfs, map, team, true), picture("brief0.ppm", 0);
    if (std::getenv("PRESS")) {
        BigMenu::Input c;
        c.held = BigMenu::kCross;
        std::printf("PRESS cross on %s:\n", big_page.focus.c_str());
        big_page.update(c, 0.03f), big_page.update({}, 0.03f);
        for (int k = 0; k < 30; ++k) page.tick(0.03f);
    } else
        click(684, 518);
    page.set("Load/LoadState", 1.0), picture("brief1.ppm", 60);
    page.set("Load/LoadState", 2.0), picture("brief2.ppm", 0), click(684, 518);
    for (auto& s : page.spots()) std::printf("missing nothing: spot %.0f,%.0f %.0fx%.0f\n", s[0], s[1], s[2], s[3]);
    Campaign war = Campaign::load(vfs, ".", team);
    war.fought(2, tally_of(game));
    result_page(page, vfs, map, game, &war), picture("result.ppm", 0);
    for (auto& s : page.spots()) std::printf("missing nothing: result spot %.0f,%.0f %.0fx%.0f\n", s[0], s[1], s[2], s[3]);
    war.ending = team == 2 ? 2 : 11;
    ending_page(page, war), picture("ending.ppm", 0), click(400, 300), ending_text(page, war), picture("ending2.ppm", 0);
    for (auto& s : page.spots()) std::printf("missing nothing: ending spot %.0f,%.0f %.0fx%.0f\n", s[0], s[1], s[2], s[3]);
    for (auto& m : page.missing) std::printf("missing %s\n", m.c_str());
    for (auto& m : menu.missing) std::printf("missing %s\n", m.c_str());
    for (auto& [s, n] : skipped) std::printf("skipped %s %d\n", s.c_str(), n);
    return 0;
}

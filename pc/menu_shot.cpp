// Runs the original menus without a console and saves pictures. Each command is one argument:
//   t<seconds>  p<x>,<y> (move)  c<x>,<y> (click)  b<button>  s<file.ppm>  d (list where the pointer can act)  =<name>=<number>
//   The Vita's pages over it (BigMenu): k<keys> (BigMenu::Key bits, pressed once)  T<x>,<y> (a finger, screen pixels)  v<file.ppm>
//   D<x>,<y>,<y2> (a finger down at x,y, dragged to y2, lifted)  N (a notice as after a crash)  i (the page's items)
//   Server lists are asked of servers.txt in the working folder and of the local network (Front::tick).
// menu_shot <BF1942_DIR> <root menu> commands...
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

#include "big_front.h"
#include "front.h"
#include "menu.h"
#include "shot.h"

using namespace obf;

int main(int argc, char** argv) {
    if (argc < 3) return 1;
    const std::string dir = argv[1];
    Vfs vfs;
    const char* own = std::getenv("MOD");  // an expansion: XPack1, XPack2
    const std::string mod = own ? own : "bf1942";
    vfs.mount_mod(dir, mod);
    const auto words = lexicon_load(vfs);
    Menu m(vfs, words, argv[2]);
    Front front(m, vfs, dir, ".", mod);
    front.sound = [](const std::string& s) { std::printf("sound %s\n", s.c_str()); };
    front.log = [](const std::string& s) { std::printf("%s\n", s.c_str()); };
    std::vector<HudQuad> quads;
    BigMenu big(m);
    BigFront pages(big, front);
    big.page = [&](BigMenu&) { pages.build(quads); };
    BigMenu::Input in;
    float clock = 0;
    auto frame = [&](float dt) { clock += dt, front.tick(static_cast<uint32_t>(clock * 1000)), m.tick(dt), quads.clear(), m.draw(quads), big.update(in, dt); };
    auto run = [&](float s) {
        for (float t = 0; t < s; t += 1 / 30.0f) frame(1 / 30.0f);
    };
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        float x = 0, y = 0;
        std::sscanf(a.c_str() + 1, "%f,%f", &x, &y);
        std::printf("> %s\n", a.c_str());
        if (a[0] == 't') run(x);
        if (a[0] == 'p') m.point(x, y), run(0.1f);
        if (a[0] == 'c') m.point(x, y), run(0.1f), m.drag(true), m.press(Menu::Select), run(0.1f), m.drag(false), run(0.6f);
        if (a[0] == 'b') m.press(static_cast<int>(x)), run(0.6f);
        if (a[0] == 's') save(vfs, quads, a.substr(1));
        if (a[0] == 'k') in.held = static_cast<unsigned>(x), frame(1 / 30.0f), in.held = 0, run(0.3f);
        if (a[0] == 'T') in.touch = true, in.tx = x, in.ty = y, frame(1 / 30.0f), frame(1 / 30.0f), in.touch = false, run(0.3f);
        if (a[0] == 'D') {
            float y2 = 0;
            std::sscanf(a.c_str() + 1, "%f,%f,%f", &x, &y, &y2);
            in.touch = true, in.tx = x;
            for (int k = 0; k <= 10; ++k) in.ty = y + (y2 - y) * static_cast<float>(k) / 10, frame(1 / 30.0f);
            in.touch = false, run(0.3f);
        }
        if (a[0] == 'N') pages.notice = {"THE GAME CLOSED UNEXPECTEDLY LAST TIME", "A report was kept: ux0:data/bf1942/reports/report_01.log", "Please send that folder to the port's maintainer."};
        if (a[0] == 'i')
            for (auto& it : big.items)
                if (it.focusable() || it.kind == BigMenu::Item::Row) std::printf("  item %-10s %4.0f,%4.0f %4.0fx%-3.0f%s%s%s [%s]\n", it.id.c_str(), it.x, it.y, it.w, it.h, it.lit ? " lit" : "", it.hidden ? " hidden" : "", it.dim ? " dim" : "", it.text.c_str());
        if (a[0] == 'v') {
            std::vector<HudQuad> view;
            if (pages.laid_out) {
                for (const HudQuad& q : quads)  // the original's backdrop: its black and its picture
                    if (q.tex.empty() ? (q.u0 < 0 && q.w >= 800) : q.tex.find("menu/background") != std::string::npos) view.push_back(q), view.back().x *= 1.2f, view.back().w *= 1.2f, view.back().y *= 544 / 600.0f, view.back().h *= 544 / 600.0f;
                big.draw(view);
            } else
                for (const HudQuad& q : quads) view.push_back(q), view.back().x *= 1.2f, view.back().w *= 1.2f, view.back().y *= 544 / 600.0f, view.back().h *= 544 / 600.0f;
            save(vfs, view, a.substr(1), 960, 544);
            std::printf("  focus %s, %zu items, laid out %d\n", big.focus.c_str(), big.items.size(), pages.laid_out);
        }
        if (a[0] == '=') m.set(a.substr(1, a.rfind('=') - 1), std::atof(a.c_str() + a.rfind('=') + 1)), run(0.1f);
        if (a[0] == 'q')  // the pictures drawn: texture, place, colour
            for (auto& q : quads)
                if (!q.tex.empty() || q.u0 < 0) std::printf("  quad %-60s %4.0f,%4.0f %4.0fx%-4.0f uv %.2f,%.2f-%.2f,%.2f rgba %.2f %.2f %.2f %.2f\n", q.tex.empty() ? "(solid)" : q.tex.c_str(), q.x, q.y, q.w, q.h, q.u0, q.v0, q.u1, q.v1, q.rgba[0], q.rgba[1], q.rgba[2], q.rgba[3]);
        if (a[0] == 'w') {  // controls and words, as the Vita pages read them
            for (auto& k : m.controls()) std::printf("  ctl %d %.0f,%.0f %.0fx%.0f v%.2f%s %s %d\n", k.kind, k.x, k.y, k.w, k.h, k.value, k.lit ? " lit" : "", k.list.c_str(), k.row);
            for (auto& s : m.words()) std::printf("  txt %.0f,%.0f w%.0f a%.1f [%s]\n", s.x, s.y, s.w, s.alpha, s.s.c_str());
        }
        if (a[0] == 'F')  // the buttons' words: their room and their widths in the game's fonts
            for (auto& it : big.items)
                if (it.kind == BigMenu::Item::Button || it.kind == BigMenu::Item::Tab)
                    std::printf("  btn %-16s room %.0f: 18 %.0f, 14 %.0f, 11 %.0f\n", it.text.c_str(), it.w - 12, m.font("trebuchet ms18.dif").width(it.text), m.font("trebuchet ms14.dif").width(it.text), m.font("trebuchet ms11.dif").width(it.text));
        if (a[0] == 'n') std::printf("  %s = %g [%s]\n", a.c_str() + 1, m.number(a.substr(1)), m.text(a.substr(1)).c_str());
        if (a[0] == 'd')
            for (auto& s : m.spots()) std::printf("  %.0f,%.0f %.0fx%.0f\n", static_cast<double>(s[0]), static_cast<double>(s[1]), static_cast<double>(s[2]), static_cast<double>(s[3]));
    }
    for (auto& s : m.missing) std::printf("missing %s\n", s.c_str());
    return 0;
}

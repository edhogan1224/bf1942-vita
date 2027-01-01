#include "menus.h"

#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>
#include <vitaGL.h>

#include <cmath>
#include <functional>
#include <memory>

#include "app.h"
#include "big_battle.h"
#include "big_front.h"
#include "big_pad.h"
#include "briefing.h"
#include "audio_out.h"
#include "con_script.h"
#include "menu.h"
#include "pad.h"
#include "render_vita.h"
#include "sound.h"

using namespace obf;

Options Options::from(const Front& f) {
    auto o = [&](const char* n) { return static_cast<float>(f.option(std::string("Options/") + n)); };
    auto speed = [](float s, float normal) { return (5 * s + 0.1f) / (5 * normal + 0.1f); };  // as Controls::scale
    Options r;
    r.volume = o("Sound/DisableSound") != 0 ? 0 : o("Sound/MasterVolume") / 100;
    r.sound_hz = o("Sound/Quality") < 0.5f ? 11025 : o("Sound/Quality") < 1.5f ? 22050 : 44100;  // the page's three buttons: 0, 1, 2
    r.look[0] = speed(o("Controls/Infantry/InfMouseSensitivity"), 0.25f), r.look[1] = speed(o("Controls/LandSea/LandSeaMouseSensitivity"), 0.25f), r.look[2] = speed(o("Controls/Air/AirMouseSensitivity"), 0.5f);
    r.invert[0] = o("Controls/Infantry/InfMouseInvert") != 0, r.invert[1] = o("Controls/LandSea/LandSeaMouseInvert") != 0, r.invert[2] = o("Controls/Air/AirMouseInvert") != 0;
    const char* const part[3] = {"CrossHair/CrossHairRed", "CrossHair/CrossHairGreen", "CrossHair/CrossHairBlue"};
    for (int i = 0; i < 3; ++i) r.cross[i] = static_cast<float>(f.option(part[i])) / 255;
    r.map_alpha = 1 - o("General/MinimapTransparency") / 100;
    return r;
}

namespace {

void to_screen(std::vector<HudQuad>& quads) {  // menu units -> 960 x 544
    for (HudQuad& q : quads) q.x *= 960 / Menu::kW, q.w *= 960 / Menu::kW, q.y *= 544 / Menu::kH, q.h *= 544 / Menu::kH;
}

void add_pointer(const Menu& menu, std::vector<HudQuad>& quads) {  // shortcut: the original's pointer picture is inside its program
    const float px = menu.x() * 960 / Menu::kW, py = menu.y() * 544 / Menu::kH;
    for (const auto& b : {std::array<float, 4>{px - 8, py - 1, 17, 3}, {px - 1, py - 8, 3, 17}}) {
        quads.push_back({b[0] - 1, b[1] - 1, b[2] + 2, b[3] + 2, -1, 0, 0, 0, {0, 0, 0, 0.7f}});
        quads.push_back({b[0], b[1], b[2], b[3], -1, 0, 0, 0, {1, 1, 1, 1}});
    }
}

// What stays of the original's page under a larger one: its black and its pictures across the whole page (the
// front end's backdrop, the campaign ending's picture), moved to the screen.
std::vector<HudQuad> backdrop(const std::vector<HudQuad>& menu_quads) {
    std::vector<HudQuad> out;
    for (const HudQuad& q : menu_quads)
        if (q.tex.empty() ? (q.u0 < 0 && q.w >= 800) : ((q.w >= 700 && q.tex.find("menu/multiplayer/") == std::string::npos) || q.tex.find("menu/background") != std::string::npos)) out.push_back(q);  // not the server list's frame, 1024 wide
    to_screen(out);
    return out;
}

void show(Screen2D& screen, const std::vector<HudQuad>& quads) {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, 960, 544);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    screen.draw(quads, 960, 544);
}

// One of the original's pages that waits for an answer: pointer, buttons and touch until done() says so. by_itself: the
// self-test presses at (x, y) after two seconds. Circle: escape().
void ask(Menu& menu, Screen2D& screen, const std::function<bool()>& done, const std::function<void()>& escape, float x, float y, bool by_itself, const char* picture = nullptr, const std::function<void()>& each = {}) {
    menu.point(x, y);
    float last = now_ms(), clock = 0;
    unsigned was = ~0u;
    bool touched = true, pressed_once = false;
    std::vector<HudQuad> quads;
    BigMenu big(menu);  // the larger page over the original's (the user, 2026-12-21)
    BigBattle pages(big);
    big.page = [&](BigMenu&) { pages.build(quads); };
    bool big_was = false;  // laid out the last frame: the pad and the finger are the larger page's
    while (!done()) {
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
        const float now = now_ms(), dt = std::min((now - last) / 1000, 0.1f);
        last = now, clock += dt;
        const Pad pad = read_pad();
        const unsigned pressed = pad.buttons & ~was;
        was = pad.buttons;
        bool select = false;
        if (big_was) {
            // the larger page answers in big.update below
        } else {
        menu.point(std::clamp(menu.x() + pad.lx * 520 * dt, 0.0f, Menu::kW - 1), std::clamp(menu.y() + pad.ly * 520 * dt, 0.0f, Menu::kH - 1));
        if (pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT)) menu.hop(pressed & SCE_CTRL_RIGHT ? 1 : -1, 0);
        select = pressed & SCE_CTRL_CROSS;
        if (pad.touch) {
            menu.point(pad.tx / 960 * Menu::kW, pad.ty / 544 * Menu::kH);
            if (!touched) menu.tick(0), select = true;
        }
        if (pressed & SCE_CTRL_CIRCLE) escape();
        }
        touched = pad.touch;
        if (by_itself && clock > 2 && !pressed_once) menu.point(x, y), menu.tick(0.001f), select = pressed_once = true;
        if (select) {
            if (by_itself && picture) save_frame(picture);
            menu.press(Menu::Select);
        }
        menu.tick(dt);
        if (each) each();
        quads.clear();
        menu.draw(quads);
        big.update(big_was && !by_itself ? big_input(pad) : BigMenu::Input{}, dt);
        big_was = pages.laid_out;
        if (pages.laid_out) {
            std::vector<HudQuad> view = backdrop(quads);
            big.draw(view);
            show(screen, view);
        } else {
            to_screen(quads);
            if (!pad.touch) add_pointer(menu, quads);
            show(screen, quads);
        }
        vglSwapBuffers(GL_FALSE);
    }
    glFinish();
}

}  // namespace

struct LoadingScreen::Impl {
    Impl(const Vfs& vfs, const std::map<std::string, std::string>& words, const std::string& level, int team, bool campaign, bool itself) : menu(vfs, words, "loadmenu"), screen(vfs), by_itself(itself), orders(campaign) {
        briefing_page(menu, vfs, level, team, campaign);
        menu.call = [this](const std::string& f) {
            if (f == "LoadSinglePlayer" || f == "StartSinglePlayer") answer = 1;
            if (f == "CancelSinglePlayer") answer = 2;
        };
    }
    bool wait(int state, const char* picture) {
        if (!orders) return true;  // a single battle's page has no buttons: the level's picture and the bar, then straight into it
        answer = 0;
        menu.set("Load/LoadState", state);
        eglSwapInterval(0, 1);
        ask(menu, screen, [this] { return answer != 0; }, [this] { answer = 2; }, 684, 518, by_itself, picture);
        eglSwapInterval(0, 0);
        return answer == 1;
    }
    Menu menu;
    BigMenu big{menu};  // the larger page while the level loads (its bar)
    BigBattle pages{big};
    std::vector<HudQuad> drawn;
    Screen2D screen;
    bool by_itself, orders;  // orders: the campaign's page with LOAD and PLAY
    int answer = 0;
    float from = 0, to = 0, begin = 0, seconds = 1, last = -1000;
    bool inside = false, pictured = false;
    float percent() const { return from + (to - from) * std::min((now_ms() - begin) / 1000 / seconds, 1.0f); }
};

LoadingScreen::LoadingScreen(const Vfs& vfs, const std::map<std::string, std::string>& words, const std::string& level, int team, bool campaign, bool by_itself)
    : p_(new Impl(vfs, words, level, team, campaign, by_itself)) {}
LoadingScreen::~LoadingScreen() { glFinish(); }
bool LoadingScreen::ask_load() {
    if (!p_->wait(0, "brief")) return false;
    p_->menu.set("Load/LoadState", 1.0);
    return true;
}
bool LoadingScreen::ask_play() { return p_->wait(2, "ready"); }
void LoadingScreen::stage(float percent, float seconds) {
    p_->from = p_->to, p_->to = percent, p_->seconds = seconds, p_->begin = now_ms(), p_->last = -1000;
    draw();
}
void LoadingScreen::draw() {
    const float now = now_ms();
    if (p_->inside || now - p_->last < 250) return;
    p_->inside = true;  // the page's own pictures are read while it is drawn
    std::vector<HudQuad>& quads = p_->drawn;
    quads.clear();
    p_->menu.set("Load/LoadPercent", p_->percent());
    p_->menu.point(1, 1), p_->menu.tick(0.1f), p_->menu.draw(quads);
    p_->big.page = [this](BigMenu&) { p_->pages.build(p_->drawn); };
    p_->big.update({}, 0.1f);
    if (p_->pages.laid_out) {
        std::vector<HudQuad> view = backdrop(quads);
        p_->big.draw(view);
        show(p_->screen, view);
    } else {
        to_screen(quads);
        show(p_->screen, quads);
    }
    if (p_->by_itself && !p_->orders && !p_->pictured && p_->percent() > 60) save_frame("brief"), p_->pictured = true;
    vglSwapBuffers(GL_FALSE);
    p_->last = now_ms();
    p_->inside = false;
}

After run_result(const Vfs& vfs, const std::map<std::string, std::string>& words, const std::string& level, const Game& game, Mixer& mixer, const Campaign* after, bool tour) {
    Menu menu(vfs, words, "loadmenu");
    Screen2D screen(vfs);
    result_page(menu, vfs, level, game, after);
    bool chosen = false;
    After choice = After::Done;
    auto choose = [&](After a) { choice = a, chosen = true; };
    menu.call = [&](const std::string& f) {
        if (f == "ReplaySkirmish" || f == "ReplayCampaign") choose(After::Replay);
        if (f == "DoneSkirmish" || f == "DoneCampaign") choose(After::Done);
        if (f == "NextCampaign") choose(After::Next);
    };
    AudioOut audio;
    audio.start(mixer);  // the battle's last sounds run out
    // the pointer waits on Continue in a campaign, on Done otherwise
    ask(menu, screen, [&] { return chosen; }, [&] { choose(After::Done); }, after ? 606.0f : 226.0f, 555, tour, "result");
    audio.stop();
    for (const std::string& m : menu.missing) plog("result page: %s not there", m.c_str());
    return choice;
}

void run_ending(const Vfs& vfs, const std::map<std::string, std::string>& words, const Campaign& c) {
    Menu menu(vfs, words, "loadmenu");
    Screen2D screen(vfs);
    ending_page(menu, c);
    bool done = false;
    menu.call = [&](const std::string& f) { done = done || f == "DoneCampaign"; };
    ask(menu, screen, [&] { return done; }, [&] { done = true; }, 400, 300, false, nullptr, [&] { ending_text(menu, c); });
}

MenuResult run_menu(const Vfs& vfs, const std::map<std::string, std::string>& words, const std::string& save_dir, const std::string& mod, Options& options, int tour) {
    const float t0 = now_ms();
    Menu menu(vfs, words);
    Front front(menu, vfs, DATA_DIR, save_dir, mod);
    front.log = [](const std::string& s) { plog("%s", s.c_str()); };
    Screen2D screen(vfs);
    Con con(vfs);
    options = Options::from(front);
    AudioOut::rate(options.sound_hz), sound_rate(options.sound_hz);  // a change on the sound page counts from the next battle on
    Sounds sounds(vfs, con, AudioOut::hz);
    const float ear[3] = {0, 0, 0};
    front.sound = [&](const std::string& s) {  // menu/menusound.ssc, the patches named in its comments
        sounds.soldier("menu/menusound.ssc", s == "HighLight" ? 8 : s == "Ok" ? 5 : s == "Check" ? 7 : s == "UnCheck" ? 10 : 9, ear, "");
    };
    AudioOut audio;
    options = Options::from(front);
    audio.volume = options.volume;
    audio.start(sounds.mixer);
    plog("menu ready in %.0f ms: %u maps", static_cast<double>(now_ms() - t0), static_cast<unsigned>(front.levels.size()));
    log_memory("menu");

    menu.point(400, 300);
    eglSwapInterval(0, 1);  // 60 pictures a second
    std::vector<HudQuad> quads;
    float last = now_ms(), clock = 0, span = 0, work = 0, worst = 0, repeat = 0;
    int frames = 0;
    unsigned was = 0;
    bool touched = false;
    Pad pad;
    // The self-test's round: at a time, point (and press) somewhere; then a picture.
    struct Step { float at, x, y; bool press; int shot; };
    static const Step kStart[] = {{5, 400, 300, false, -1}, {6, 75, 95, true, -1}, {7.5f, 180, 96, true, -1}, {9, 421, 298, true, -1}, {10, 421, 298, false, 0}, {10.5f, 725, 548, true, -1}, {20, -1, -1, false, -1}};
    static const Step kWar[] = {{5, 400, 300, false, -1}, {6, 75, 95, true, -1}, {7.5f, 75, 96, true, -1}, {9, 75, 300, false, 0}, {10.5f, 725, 548, true, -1}, {20, -1, -1, false, -1}};
    static const Step kTour[] = {
        {5, 400, 300, false, 0}, {6, 75, 95, true, -1}, {7.5f, 180, 96, true, -1}, {9, 180, 70, false, 1}, {9.5f, 420, 333, true, -1}, {10.5f, 420, 333, false, 2}, {11, 290, 45, true, -1}, {12.5f, 290, 96, true, -1},
        {14, 155, 135, true, -1}, {15, 155, 135, false, 3}, {15.5f, 400, 71, true, -1}, {17, 400, 71, false, 4}, {17.5f, 615, 71, true, -1}, {19, 615, 71, false, 5}, {19.5f, 508, 71, true, -1}, {21, 508, 71, false, 6},
        {21.5f, 725, 44, true, -1}, {23, 725, 44, false, 7}, {24, -1, -1, false, -1},
    };
    // tour 4, the lists: Instant Battle's maps before and after a finger drags them, then Multiplay's Internet and Local pages
    static const Step kLists[] = {{5, 400, 300, false, -1}, {6, 75, 95, true, -1}, {7.5f, 180, 96, true, -1}, {9, 180, 70, false, 0}, {11, 180, 70, false, 1}, {11.5f, 185, 45, true, -1},
                                  {13, 185, 96, true, -1}, {18, 185, 70, false, 2}, {18.5f, 285, 71, true, -1}, {23.5f, 285, 71, false, 3}, {24, -1, -1, false, -1}};
    auto finger = [&] {  // that drag: down on the list at 9.4 s, up by 120 pixels in half a second, off at 10.1 s
        BigMenu::Input in;
        if (tour == 4 && clock >= 9.4f && clock < 10.1f) in.touch = true, in.tx = 690, in.ty = 430 - 120 * std::clamp((clock - 9.5f) / 0.5f, 0.0f, 1.0f);
        return in;
    };
    size_t step = 0;
    MenuResult result;
    BigMenu big(menu);  // the Vita's larger pages over the original's (the user, 2026-12-21)
    BigFront pages(big, front);
    big.page = [&](BigMenu&) { pages.build(quads); };
    if (!g_last_report.empty() && !tour) {  // said once, before anything else
        pages.notice = {"THE LAST SESSION ENDED WITH AN ERROR", "A report was kept on the memory card:", "ux0:data/bf1942/" + g_last_report,
                        std::string("Please send the reports folder to ") + (REPORT_TO[0] ? REPORT_TO : "the port's maintainer") + ".", "(README.txt in that folder says how.)"};
        g_last_report.clear();
    }
    bool big_was = false;  // laid out the last frame: the pad and the finger are the larger page's
    // While the original brings its buttons in (at the start and between pages) the larger page cannot be laid out.
    // The user, 2026-12-31: the original's look must not pop up meanwhile. So for that moment the larger page as last
    // shown stays (at the start: the backdrop alone) and nothing is pressed; a page that stays without the main
    // buttons longer than kHold is the original's own and is shown as it is.
    const float kHold = 1.5f;
    std::vector<HudQuad> big_last;
    float big_gone = 0, big_gone_worst = 0;
    int big_gone_times = 0;
    while (!front.quit && front.start.empty() && front.activate.empty()) {
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
        const float begin = now_ms(), dt = std::min((begin - last) / 1000, 0.1f);
        last = begin, clock += dt;
        pad = read_pad();
        unsigned pressed = pad.buttons & ~was;
        was = pad.buttons;
        int shot = -1;
        const Step* round = tour == 4 ? kLists : tour == 3 ? kWar : tour == 2 ? kStart : kTour;  // all end with x -1
        if (tour && clock >= round[step].at) {
            const Step& t = round[step++];
            if (t.x < 0) break;
            menu.point(t.x, t.y), shot = t.shot;
            if (t.press) menu.tick(0.001f), menu.press(Menu::Select);
        }
        const bool big_has = big_was && !tour;
        const bool holding = !big_was && !tour && big_gone < kHold;
        if (!big_has && std::fabs(pad.lx) + std::fabs(pad.ly) > 0.01f)
            menu.point(std::clamp(menu.x() + pad.lx * 520 * dt, 0.0f, Menu::kW - 1), std::clamp(menu.y() + pad.ly * 520 * dt, 0.0f, Menu::kH - 1));
        const unsigned pads = big_has ? 0u : pad.buttons & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT | SCE_CTRL_UP | SCE_CTRL_DOWN);
        repeat = pads ? repeat + dt : 0;
        const bool again = repeat > 0.45f;
        if (again) repeat -= 0.12f;
        const unsigned go = again ? pads : pressed & pads;
        if (go) menu.hop((go & SCE_CTRL_RIGHT ? 1 : 0) - (go & SCE_CTRL_LEFT ? 1 : 0), go & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT) ? 0 : (go & SCE_CTRL_DOWN ? 1 : 0) - (go & SCE_CTRL_UP ? 1 : 0));
        if (std::fabs(pad.ry) > 0.3f && std::fmod(clock, 0.1f) < dt)  // the right stick scrolls the map list
            for (const char* l : {"Skirmish/SkirmishLevelsList", "Campaign/CampaignLevelsList"}) menu.list(l).scroll(pad.ry > 0 ? 1 : -1);
        if (!big_has && !holding) {
            bool select = pressed & SCE_CTRL_CROSS;
            if (pad.touch) {
                menu.point(pad.tx / 960 * Menu::kW, pad.ty / 544 * Menu::kH);
                if (!touched) menu.tick(0), select = true;  // the pointer arrives before it presses
            }
            menu.drag(pad.touch || (pad.buttons & SCE_CTRL_CROSS));
            if (select) menu.press(Menu::Select);
            if (pressed & SCE_CTRL_CIRCLE) menu.press(Menu::Cancel);
        }
        touched = pad.touch;
        menu.tick(dt);
        front.tick(static_cast<uint32_t>(clock * 1000));  // the server lists' questions and answers
        sounds.tick(clock);
        sounds.mixer.listen(Listener{{0, 0, 0}, {1, 0, 0}});
        options = Options::from(front);
        audio.volume = options.volume;
        quads.clear();
        menu.draw(quads);
        big.update(big_has ? big_input(pad) : finger(), dt);
        // ...and the original is hurried through it: half a second of its time in each picture
        for (int k = 0; k < 15 && !pages.laid_out && big_gone < kHold; ++k) {
            menu.tick(1.0f / 30);
            quads.clear();
            menu.draw(quads);
            big.update(BigMenu::Input{}, 0);
        }
        if (!big_has && tour != 4) big.swallow(big_input(pad));  // a button or finger still down from before is not a new press
        big_was = pages.laid_out;
        if (pages.laid_out) {
            std::vector<HudQuad> view = backdrop(quads);
            big.draw(view);
            quads.swap(view);
            big_last = quads;
            if (big_gone > 0) {
                big_gone_worst = std::max(big_gone_worst, big_gone);
                if (++big_gone_times <= 24) plog("menu: the larger page held %.0f ms while the original changed pages", static_cast<double>(big_gone) * 1000);
            }
            big_gone = 0;
        } else if (big_gone < kHold) {
            big_gone += dt;
            if (big_last.empty()) quads = backdrop(quads);
            else quads = big_last;
        } else {
            if (big_gone > 0 && big_gone < 1000) plog("menu: the original's own page shown (no main buttons for %.1f s)", static_cast<double>(big_gone)), big_gone = 1000;
            to_screen(quads);
            if (!pad.touch) add_pointer(menu, quads);
        }
        show(screen, quads);
        const float took = now_ms() - begin;
        work += took, worst = std::max(worst, took), span += dt * 1000, ++frames;
        if (shot >= 0) save_frame("menu" + std::to_string(shot));
        vglSwapBuffers(GL_FALSE);
        if (span >= 5000) {
            const unsigned blocks = audio.blocks.exchange(0), us = audio.busy_us.exchange(0);
            plog("menu: %.1f ms a picture, %.1f of work (worst %.1f), %u quads; sound %.3f ms a block", static_cast<double>(span) / frames, static_cast<double>(work) / frames, static_cast<double>(worst), static_cast<unsigned>(quads.size()),
                 blocks ? static_cast<double>(us) / blocks / 1000 : 0.0);
            span = work = worst = 0, frames = 0;
        }
    }
    for (const std::string& m : menu.missing) plog("menu: %s not there", m.c_str());
    if (big_gone_times) plog("menu: the larger page held %d times while the original changed pages, %.0f ms at the longest", big_gone_times, static_cast<double>(big_gone_worst) * 1000);
    front.save();
    audio.stop();
    glFinish();
    result.map = front.start, result.team = static_cast<int>(front.option("Campaign/Team")), result.campaign = front.start_campaign, result.mod = front.activate;
    return result;
}

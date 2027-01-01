// The front end's pages laid out anew for the Vita (BigMenu) over the original's battlefieldmenu. Each page reads
// what the original page shows and presses the original's own controls. Instant Battle and the credits have layouts
// of their own, and so do Multiplay's Internet and Local pages (a server list; joining is not open in this release,
// which the page says). Every other page (Campaign, the options, Custom Game...) is read as a form: its lines of
// words and controls become large rows, one column. Lists and forms scroll with the focus, with their arrows, and
// under a finger dragged up or down.
#pragma once
#include <string>
#include <vector>

#include "big_menu.h"
#include "front.h"

namespace obf {

class BigFront {
public:
    BigFront(BigMenu& big, Front& front);
    // From the original as last drawn (its quads too, for the pictures it shows): this frame's page.
    void build(const std::vector<HudQuad>& original);
    bool laid_out = false;
    std::vector<std::string> notice;  // lines for the player before anything else (a crash report was kept); OK clears them

private:
    BigMenu& b_;
    Front& f_;
    const std::vector<HudQuad>* drawn_ = nullptr;
    std::string box_label_, box_tail_;  // the last labelled tick box's label and last word (see big_front.cpp)
    int level_top_ = 0;  // the first level row shown (Instant Battle)
    int level_seen_ = -2;  // the level chosen when the page was last laid out
    float list_drag_ = 0;  // a finger's way over a list not yet a whole row, pixels
    int server_top_ = 0;   // the first server row shown (Multiplay)
    std::string focus_seen_;  // the focus when a page was last laid out: a list follows it only when it moves
    float scroll_ = 0;   // how far a form is scrolled, pixels
    std::string page_;   // the page last laid out (a new one starts unscrolled)
    struct Tab {
        float ox, oy;  // the original's button
        std::string words;
        bool lit;
    };
    std::vector<std::vector<Tab>> rows() const;  // the original's rows of buttons at the top, top first
    float bar(const std::vector<std::vector<Tab>>& rows, int main);  // the rows, larger; returns where the page starts
    void lay(const std::vector<HudQuad>& original);
    void multiplay(float top, int sub);
    void told();
    void slider(const std::string& id, float x, float y, float w, float ox, float oy);
    void instant_battle(float top);
    void form(float top, float bottom);
    void credits(float top);
    bool dialog();
    float bottom_buttons();  // the original's buttons under its page (Start, Activate...); returns where they start
    bool filled(float x, float y, float w, float h) const;  // the original drew a coloured box there (a chosen row, a ticked box)
    std::string shown_picture(const std::string& part) const;  // a picture the original draws now, by a part of its name
};

}  // namespace obf

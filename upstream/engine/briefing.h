// The original's loading screen and end-of-battle page (menu/loadmenu), filled in for one level. No GL.
#pragma once
#include <string>
#include <vector>

#include "game.h"
#include "menu.h"

namespace obf {

// The side's orders before a battle. "Load/LoadState": 0 asks for LOAD ("LoadSinglePlayer"), 1 loading, 2 asks for PLAY
// ("StartSinglePlayer", after the page has faded); ABORT calls "CancelSinglePlayer". "Load/LoadPercent": the bar.
void briefing_page(Menu& menu, const Vfs& vfs, const std::string& level, int team, bool campaign);

// The result for the player's side: heading, tickets, the level's own text, the best three, the player's figures.
// Its buttons call "ReplaySkirmish" and "DoneSkirmish" through menu.call; with a campaign (as it stands after the battle)
// "ReplayCampaign", "DoneCampaign" and "NextCampaign".
void result_page(Menu& menu, const Vfs& vfs, const std::string& level, const Game& game, const Campaign* after = nullptr);
// The end of the war; calls "DoneCampaign".
void ending_page(Menu& menu, const Campaign& c);
void ending_text(Menu& menu, const Campaign& c);  // after each tick: its click asks for texts the lexicon does not have

int grade_of(const Game& game);     // for the player's side: 1 minor, 2 major, 3 total victory, below 0 defeat, 0 a draw
Tally tally_of(const Game& game);   // the player's figures

}  // namespace obf

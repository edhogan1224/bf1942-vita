# Single player: instant battles and the campaign

Code: `engine/campaign.*` (order, score, saving), `engine/front.cpp` (the page), `engine/briefing.cpp` (pages round a battle),
`engine/conquest.cpp` (tickets, grade), `engine/game.cpp` (`GameOptions::single_player`, `bot_deviation`).
Behaviour read from the decompiled Mac client for facts, the official manual and the game's files; the code is ours.

## The level
- `singleplayerallied.con` / `singleplayeraxis.con` beside `init.con`: loaded with `Con::load_level(level, "singleplayerallied")`.
  17 levels have them; Aberdeen, Coral Sea, Invasion of the Philippines and Liberation of Caen do not (played as conquest).
- `menu/init.con`: lexicon keys for each side (`game.setAlliedCampaign`, `...Skirmish`, `...Objectives`, `...Hints`,
  `...DebriefingMajorVictory` and so on); `menu/briefing.tga`.
- Soldiers on the field, the player included: `game.maxNrofPlayers` x the page's percentage of bots / 100, whole, at most 64.
- Tickets at the start: `setNumberOfTickets` x soldiers / 16, whole.

## The four steps (1 easy .. 4 impossible)
| Setting | 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| AI skill | 0.25 | 0.5 | 0.75 | 1 |
| Enemies for each friend | 1 | 4/3 | 2 | 3 |
| Tickets a death of the player costs | 1 | 5 | 10 | 20 |

A bot's shot strays by `deviation x ((1 - skill) / 4 + max(0, (1 - skill) x 10 s - time at the target) / 10 s)` cm per metre
(`WeaponFireArm::setBotSkill` -> `FireArms::setAIDeviation`), added to the weapon's own deviation of the moment, which a bot's weapon
keeps in full (`FireArms::updateDeviation`: AI deviation + minimum + what firing and moving add). `weaponTemplate.deviation` is 5, 2 for
the sniper rifles. Corrected 2026-12-30: until then the weapon's own deviation was scaled by `1 - 0.75 skill`, so the best bots shot
four times tighter than the original's; that factor belongs to an extra the caller passes (0, but 30 or 10 for a single shot and
3 or 1 for held fire against some targets: which is unread, not implemented).

How a bot sees and turns (Mac client `BotMain::sense`, `BBScout`, `BotManager::actionHearing`; implemented 2026-12-30 except where
marked): sight is a frustum along the bot's own view, out to the level's `aiSettings.setViewDistance` (Berlin 55, Stalingrad 90,
Kursk 200, most others 300; `AISettings`' own value 600); the nearest candidates first, known at once when a ray to a random point
of the target is clear. Nothing else makes an enemy a target: not being hit, not a sound, no radio. A heard enemy shot (within the
weapon's `weaponTemplate.setSoundSphereRadius`, missed with a chance of 0.01 at no distance to 0.15 at the radius; deaf for 3 s
after a shot of its own) and a direct hit (weighted ten times) raise the urge to look at where it came from. Infantry fires only
within 0.9 x `weaponTemplate.maxRange` (`Objects/*/AI/Weapons.con`). Bot skill enters none of this. Unread, so guessed in the
engine: the frustum's angles (three, by depth), how the urge to look is weighed against the others (its curves), how fast a
bot turns, the pause between seeing and firing, burst lengths. Not implemented: sensing in three depth slices in turn and each
bot's turn in the manager's queue (about one look a second with 64 bots, three times as often near the player), taking cover.

## Result
The winner's share of its starting tickets left, less the loser's: under 0.4 minor, from 0.4 major, from 0.8 total. Both at 0: draw.

## Campaign
- 16 levels in the order of `bf1942/game/campaignmaplist.con`. One campaign is kept for each side; a lost battle also leads on.
- The score starts at 2; a victory adds its grade (1, 2, 3), a defeat takes twice its grade. Below a lowest value the war is
  lost at once; a highest value caps it. shortcut: both are tables by mission whose values are unread; here -4 and 30 throughout.
- After the last level: 24 or more total victory, 19 major, 10 minor; 4 minor defeat, -3 major, less total.
- Replay goes back to the score before the battle. Done and Continue save (`campaign1.cfg` Axis, `campaign2.cfg` Allied; our format).
- The settings are fixed once the campaign has begun.

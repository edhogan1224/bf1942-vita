# Verified status
Nothing counts as working until it has been seen on the Vita.

This is the public copy of the port's test notes. Left out of it: the names and addresses of other people's game
servers, addresses on the owner's own network, and the particulars of faults seen in other people's server
programs. The owner keeps the full notes. Paths under out/ name evidence kept on the owner's PC, not in the source.

## Seen on the Vita (PCH-1001, FW 3.65)
- 2026-12-16 bf_probe (BFVP00001), generated battlefield, no game data. Evidence: out/sessions/captures/probe-014550*.
  Clocks 444/222/222/166 (no overclock). 960x544, MSAA 4x, vitaGL bc2d814, GLSL shaders translated on the console.
  * 30 FPS lock: 33.37 ms average, worst 33.46 ms, 0 late of 1000 frames over five stages.
  * Uncapped, 200 frames each: terrain 2.27 ms; +250 buildings 3.52 ms (both GPU-bound);
    +8 vehicles/16 soldiers 4.79; 16/32 5.56; 32/64 9.34 ms (CPU-bound: physics 8.06 ms of it).
  * About 70-87k triangles and 185-222 draws per frame with buildings.
  * Jolt physics on four cores through vita/probe/jobs_vita.h: 97/77/77/82 % load in the last stage, uncapped.
  * DMR +16 MiB granted. vitaGL pools in use at end: 37 of 200 MiB RAM, 34 of 96 MiB VMEM.
    newlib heap use (96 MiB reserved) was not measured.
  * Ground as 16 separate DXT1 textures, one per terrain section: about 14 MiB of VMEM.

  * Correction: the precision hints in these GLSL shaders had no effect (vitaGL defines lowp/mediump as nothing).

- 2026-12-16 bf_engine (BFVE00001): the real engine library and the Vita renderer on a made-up level in the game's file
  formats (vita/enginetest). No game data. 444/222/222/166 MHz, no overclock, 960x544, MSAA 4x.
  Evidence: out/sessions/captures/bf_engine-final.log, bf_engine-084635-shot0..4.png.
  * Upstream's unit tests (test_engine.cpp) all pass on the console, 2.3 s. One substitution: the test's folder clean-up
    (std::filesystem::remove_all failed on the Vita with "Directory not empty"; cause not found; engine does not use it).
  * Seen: ground with detail texture, water, fog, sky, lit and lightmapped houses, cut-out fences and trees, skinned
    soldiers, smoke, flashes, tracers, HUD, minimap, first-person overlay.
  * Locked to 30: 0 late of 240 frames in each of five stages, worst 33.44 ms.
  * Uncapped: ground 3.27 ms; +250 houses 3.51; +fences, trees 3.79 (GPU-bound); +32 soldiers in view 25.0, worst 27.3
    (CPU-bound: posing soldiers; cores 96/55/57/64 %); last stage 5.4 (few soldiers in view, not comparable).
  * Soldiers: 106 ms per frame with the engine's one-core code, 25 ms with skinning_vita.h (NEON, four cores).
    One soldier, one core, 2304 vertices, 40 bones: bones 0.210 -> 0.065 ms; points 0.959 (without normals) -> 0.897 ms
    (with normals). Positions differ by 0.000000 m.
  * Peaks: engine heap 30.7 MiB, graphics RAM pool 56 MiB, VMEM pool 37 MiB (+16 MiB parameter buffer).
  * One physics world: 10.3 MiB (8192 bodies, 8192 pairs, 4096 contacts, 8 MiB work area). The PC sizes ran the app
    out of 160 MiB in the self-tests. Whether 4096 contacts suffice on a busy map is not known.
  * std::filesystem listing, sizes and reads work. A path may have at most 10 names after ux0: (11 -> 0x80010016).
  * Loading: 13.7 s for this small level, shader compiling and texture compression included; not broken down.

- 2026-12-16 bf_engine again, GPU skinning and faster loading. Same clocks and settings; every stage now drives the same
  route, so its views differ a little from the run above. Evidence: bf_engine-094941.log and -shot4.png (first start
  with shaders compiled: bf_engine-092540.log).
  * Locked to 30: 0 late of 240 frames in each of six stages, worst 33.42 ms.
  * Uncapped: ground 3.46 ms; houses 3.77 (GPU-bound); fences, trees 5.13; 32 soldiers 6.55 (was 25.0), worst 8.13;
    64 soldiers 7.74, worst 9.11; with effects, HUD, first person 8.34, worst 9.18 (all CPU-bound: the main thread's
    draw calls, about 900; cores 98/13/12/21 %).
  * Posing 64 soldiers: 1.2-1.3 ms per frame. The GPU bends one shared mesh per soldier type.
  * Positions equal the engine's. Normals are fixed to bones: 0.46 degrees off on average, up to 126 at single points
    (probably where the test mesh folds at the waist; not checked).
  * Only one-bone-per-vertex meshes were drawn. The 2- and 4-bone shaders compile but have not been seen; nor has the
    CPU fallback since this change (over 4 bones per vertex or 64 per mesh).
  * Loading: 13.7 s -> 1.29 s (ground 1.14, shaders 0.06, rest 0.05); 11.7 s on the first start ever, 10.4 of it
    compiling 22 programs, which are then kept in ux0:data/bf1942/shaders.
  * Graphics start: 3.1 -> 1.8 s. Nearly all of it is claiming graphics memory, so the pool is now 100 MiB, not 174.
  * Peaks: engine heap 30.7 MiB, graphics RAM pool 53 of 100 MiB, VMEM pool 34 MiB (+16 MiB parameter buffer);
    105 MiB of RAM left unclaimed.
  * vitaGL is changed locally: no splash screen, shader compiler loaded on first use (external/SOURCES.txt). Credit
    vitaGL (Rinnegatamante) in the port's credits.

- 2026-12-16 bf_play (BFVG00001), first build: the whole engine on the made-up battlefield, started and restarted by hand
  from the menu on the Vita, 32 soldiers. 444/222/222/166 MHz, no overclock. Bots, conquest, respawning, sound output
  and the automatic next battle run. NOT on target: 33.3-37.2 ms average per 10 s, hitches of 130-490 ms, sound 3-7 ms a
  frame, cores about 90/20/2/17 % (CPU-bound: the main thread). Fixes are built but have not run on the Vita.
  No pictures of it yet; how controls and sound feel has not been reported.

- 2026-12-16 bf_play on the REAL map Berlin, from the user's discs (conquest, 32 soldiers, self-played 60 s, locked to 30).
  Evidence: out/sessions/captures/bf_play-123626.log, -play0, 1, 4.png. 444/222/222/166 MHz, no overclock.
  * Seen: streets, rubble, lightmapped houses, haze, soldiers, first-person arms and gun, flags, tickets, radio bar, minimap,
    health and magazine, kill messages. Bots fight and die. 0 mesh errors, 2 textures missing (texture/, rubble_5).
  * NOT on target: 62-100 ms average per 10 s (10-16 FPS), every frame late, worst 983 ms. CPU-bound, main thread: physics
    22-52 ms, placing parts 14.3, drawing 17-21, bots 2-5, sounds up to 650 ms when a file is first read. Cores 93/17/1/13 %.
  * Sound 0.8-8.6 ms per frame (target 1), up to 265 voices: too many, not yet explained.
  * Loading about 31 s: archives 0.8, scripts 12.8, engine 4.0, renderer 11.5 (parts overlap with the graphics start 1.8).
  * Peaks: engine heap 68.6 of 160 MiB, graphics RAM pool 65 of 100, VMEM pool 56 of 96 (+16 parameter buffer).
  * Wrong: streets almost black. Also open: the self-test ran into walls, so vehicles and most weapons were not exercised.

- 2026-12-16 bf_play, speed build (parked vehicles rest, swept test only above 5 m/s and never for ships, soldiers on four
  cores, 32 loudest sounds, preloading). Self-played 60 s, conquest, 32 soldiers, locked to 30, 444/222/222/166 MHz, no
  overclock. Seen: all three maps draw and play. None is fully locked.
  * Omaha Beach (bf_play-153400.log, -play0, 1, 4, 7.png): 33.2-34.8 ms average per 10 s, 64 of 1781 frames late, worst
    518.6 ms (first 10 s), 72 after. Before, in the user's own round (another route): 188-252 ms, worst 1121. Physics 147-209
    -> 13-17 ms a frame, placing parts 27 -> 0.9, drawing 5-10, sound thread 1.1-3.1 ms (target 1). Cores at the busiest
    82/27/22/34 %. Peaks: engine heap 112 of 160 MiB, graphics RAM pool 68 of 100, VMEM pool 65 of 96. Loading 45 s.
  * Wake (bf_play-153907.log, -play0, 1, 4, 7.png), first run, no "before": 33.3-68.3 ms average per 10 s, 379 of 1530
    frames late, worst 701.5 (first 10 s), 111 after. NOT on target, CPU-bound: one physics step 7.9-13 ms (rigid bodies
    4.8-7.9, soldiers 2.6-4.1), so slow frames need more steps and get slower still (4.1 steps a frame at 20-30 s). Sound
    1.0-3.6 ms. Cores 86/23/13/24 %. Peaks: heap 132 of 160 MiB, graphics RAM 71 of 100, VMEM 71 of 96. Loading 57 s,
    of it engine set-up 16.5 (Omaha 6.5), cause not looked into.
  * Wake again with rigid bodies on four cores too (vita/game/jobs.cpp; bf_play-155600.log, -play0, 4, 7.png): 33.2-37.0 ms
    average per 10 s, 146 of 1765 frames late (8 %, was 25 %), worst 705.1 (first 10 s), 80 after. Rigid bodies 4.8-7.9 ->
    2.0-3.5 ms a step; the 68 ms stretch is gone. Still late when physics takes over 15 ms a frame (CPU-bound). Cores at the
    busiest 79/32/23/35 %. Peaks as before: heap 132 of 160 MiB, 71 of 100, 71 of 96. Omaha and Berlin not run with this.
  * The hitch at the start of every battle (514-705 ms) is one frame: on Wake sounds 325 ms, bots 161, HUD 133, placing 54.
  * Berlin (bf_play-154419.log, -play0, 1, 4, 7.png): 33.2-34.7 ms average per 10 s, 25 of 1785 frames late, worst 514.4
    (first 10 s), 103 after. Before (bf_play-123626): 62-100 ms, every frame late, worst 983. Physics 8-10.5 ms a frame,
    drawing 8-13, sound 0.9-5.2 ms (target 1; voices up to 269 of which 32 mixed). Cores 69/26/15/27 %. Peaks: heap 106
    of 160 MiB, graphics RAM 66 of 100, VMEM 56 of 96. Loading 41 s (was 31: sounds and effects are now read before).
  * Wrong: indoor walls on Wake almost black; palm trunks black. texture/sherw2_f missing on both.

- 2026-12-16 bf_play with the original's menus, spawn screen, scoreboard, loading and result pages, new controls. 444/222/222/166
  MHz, no overclock, 32 soldiers, locked to 30. Everything below was driven by the self-test, not by a hand.
  * Seen: main menu, Instant Battle, Controls (bf_play-173115-menu*.png: 17.1-17.5 ms a picture at 60 Hz, hitches of 219-411 ms
    when a page opens first); menu -> Omaha Beach -> Start -> battle -> result page (bf_play-182727.log, -menu0, -play0,
    -result.png); spawn screen with class and spawn point, scoreboard with the level's bot names, big map, radio bar.
  * Omaha Beach 130 s (bf_play-181310.log): 33.1-35.4 ms average per 10 s, 86 of 3894 frames late, worst 601 (first 10 s), 90
    after. Cores at the busiest 74/29/28/37 %. Peaks: engine heap 116 of 160 MiB, graphics RAM 68 of 99, VMEM 72 of 96.
  * Wake 100 s (bf_play-183300.log): NOT on target, 33.4-44.1 ms average per 10 s, 664 of 2810 frames late (24 %), worst 748
    (first 10 s), 86 after. CPU-bound: physics; 1250 draws, 400,000 triangles. Cores 88/32/29/39 %. Peaks: heap 135 of
    160, graphics RAM 71 of 99, VMEM 78 of 96. The player spawned elsewhere than in the earlier Wake runs: not comparable.
  * Sound 0.37-1.09 ms per 33.3 ms frame in these three runs (was 0.9-5.2), over 1 ms in 5 of 27 stretches of 10 s. In a din
    16 voices are mixed instead of 32.
  * Fixed: crashes after some 72 s (runs 173714, 175314). Most likely cause: the self-test's film filled the engine heap, and
    the battle's clean-up took the mixer away from the running sound thread. Film now goes to the card; the thread is
    stopped first. Not proven by a repeat of the old build; 130, 100 and 62 s runs have since ended cleanly.
  * Fixed: pictures missing or garbled when first drawn in a frame. vitaGL gave unaligned memory to the copy unit
    (external/SOURCES.txt). The same pages were right in the next run.
  * Not seen: the loading page on the Vita (no picture taken; right on the PC), a battle won to the end, Replay and Abort
    pressed there, touch, vehicles' controls, options changing a battle, any of it in a person's hands.

- 2026-12-16 bf_play with the original's detail distances, tree pictures and lightmap palettes, and cheaper physics.
  444/222/222/166 MHz, no overclock, 32 soldiers, locked to 30, self-test. Pictures: wake-walls-before-after.png,
  wake-palms-before-after.png (out/sessions/captures).
  * Wake 100 s, same spawn as bf_play-183300 (before -> after, bf_play-200954.log): 33.4-44.1 -> 32.9-33.3 ms average per 10 s
    after the first ten (37.0, start hitch 762), 664 of 2810 -> 67 of 3004 frames late (24 -> 2.2 %), worst after the start
    86 -> 78. Draws 1180-1260 -> 590-640, triangles 380,000-412,000 -> 78,000-95,000. A physics step: soldiers 3.2-4.7 ->
    1.1-2.6 ms, rigid bodies 2.2-4.1 -> 0.9-3.8. Cores at the busiest 88/32/29/39 -> 78/20/18/30 %.
    Peaks: heap 136 of 160, graphics RAM 72 of 99, VMEM 89 of 96 (was 78: the simpler models and tree pictures).
    Step by step: physics and building detail alone 331 late (bf_play-194540); the trees did the rest.
  * Omaha Beach 130 s (bf_play-201856.log): 33.0-33.4 ms after the first ten seconds (35.2, hitch 574), 70 of 3909 late.
    Cores 65/21/19/30 %. Peaks: heap 117, graphics RAM 69, VMEM 83.
  * Berlin 62 s (bf_play-202607.log): 32.9-33.3 ms after the first ten (35.4, hitch 581), 23 of 1848 late. Cores 69/17/14/25 %.
    Peaks: heap 108, graphics RAM 66, VMEM 72.
  * Sound 0.38-1.33 ms per 33.3 ms frame: over 1 ms on Berlin (5 of 6 stretches) and twice on Omaha. NOT on target there.
  * Dark walls: now lit through the level's palette, dark blue-grey with the texture visible instead of near black. Palm
    trunks are right. Whether a room is exactly as dark as in the original: no picture of the same room to compare.
  * Not seen: the switch of a building or tree from near to far while walking.

- 2026-12-16 bf_play, the single-player campaign. 444/222/222/166 MHz, no overclock, locked to 30, driven by the self-test.
  Picture of all 16 maps: out/sessions/captures/campaign-16-maps.png; logs in captures/war (24 s of battle each) unless named.
  * Seen (bf_play-213413*): campaign page -> briefing -> loading -> Battleaxe 62 s -> result page -> "campaign saved".
  * All 16 campaign maps load, play 24 s and save. Average of the second ten seconds: Battleaxe 33.9, Gazala 35.2, Wake 34.1,
    Kursk 33.2, Tobruk 33.8, Midway 33.2, Stalingrad 33.1, El Alamein 33.4, Guadalcanal 34.3, Kharkov 33.2, Omaha 33.2,
    Bocage 34.3, Market Garden 33.8, Bulge 33.1, Berlin 33.1, Iwo Jima 34.0 ms. NOT fully locked: the first ten seconds hold a
    hitch of 0.5-1.6 s (35-43 ms average), and eleven runs had one more of 125-424 ms later (bots or physics, or one draw step of
    160-172 ms; cause open; it comes and goes: none on the Bulge's second run).
  * Tobruk, Midway, Guadalcanal first ended with std::bad_alloc. Pools are now 184 MiB engine heap, 155 graphics RAM, 24-26
    left outside; path-finding memory cut (upstream/docs/formats/pathfinding.md). Only Battleaxe, Tobruk, Midway, El Alamein,
    Guadalcanal, Bocage, Bulge and Berlin have run with this; the other 8 ran on the pools before.
  * Peaks with it: heap 151.8 of 184 (Midway), graphics RAM 154 of 155 (Guadalcanal: full, more spills into the heap), VMEM 96 of 96.
  * Cores at the busiest 70/16/14/24 % after the start. Sound 0.34-1.25 ms per 33.3 ms frame: over 1 ms in places (Tobruk, Berlin, Bulge among them).
  * Fixed: the Bulge's ground was plain grey (its script quotes the texture path). Before: captures/war/*.rgba, after: bf_play-225514.
  * Not seen: continuing into the next mission, Replay and the ending pages on the Vita (right on the PC); a battle won by play;
    any of it in a person's hands.

- 2026-12-17 bf_play, the original's sea and haze. 444/222/222/166 MHz, no overclock, locked to 30, driven by the self-test, 24 s a map.
  * Seen: shores of Wake, Omaha, Guadalcanal and Midway with a fixed test camera (captures/sea-shores.png; runs 011959, 012355, 012709,
    013639): clear over the sand, darker further out, the sun's glint, haze at the horizon; a swimmer's eye on Omaha (002113). Not compared
    with a picture of the original; movement of the water not watched, only computed. Rivers and the Philippines not looked at.
  * Average / worst of the second ten seconds, ms: Wake 34.0/192, Guadalcanal 33.2/101, Iwo Jima 34.1/216, Kharkov 33.1/53, Stalingrad
    33.1/33, Battleaxe (no water) 33.9/303, El Alamein 34.1/198, Midway 34.1/216 and 33.2/43 in two runs, Omaha 33.2/57. First ten
    seconds 34.4-43.4 with a hitch of 0.4-1.6 s, as before. The sea costs no measurable time; the hitches remain.
  * Guadalcanal: the new textures overfilled the graphics memory and the health and ammunition boxes came out damaged (012709). Pools
    now 174 engine heap, 165 graphics RAM: boxes right (013257). That pool is still full there (164 of 165), so it can return. Only
    Guadalcanal and Midway have run with these pools.
  * Peaks: heap 151.8 of 174 (Midway), graphics RAM 164 of 165 (Guadalcanal), VMEM 96 of 96. Busiest cores 71/16/14/25 %. Sound up to
    1.27 ms per 33.3 ms frame (Kharkov): over the 1 ms target.
  * Not run with the new haze: Bocage, Bulge, Berlin, Gazala, Kursk, Market Garden, Tobruk.

## Seen on the PC only
- 2026-12-16 the owner's World War II Anthology disc images (untouched retail layout, March 2004): the base game 1.6, US
  English, 145 files, 943 MiB, every MD5 as stored on the discs (tools/unpack-game.py -> user-inputs/BF1942).
- All 21 maps load and play 60 s of conquest with 32 soldiers in the simulator (tools/build.ps1 -Step pc, out/pc/obf_sim);
  27-211 MB of memory. Engine unit tests pass with the changes to nav.cpp, audio.cpp and game.cpp.

## Not done
- 5 of the 21 maps, the ones outside the campaign, have not run on the Vita and are not copied there.
- Kit drop and pick-up: named on the Controls page, not in the engine.
- The made-up level has not been measured again with the faster build.
- 500 MHz, long-session memory, motion GIF: not measured.
- Dark outlines round leaves and fences; fences thin out in the distance.
- Bridge screenshots fail since the first bf_engine run (the console's shell is out of memory for them); the app saves
  its own frames instead.

- 2026-12-17 Road to Rome and Secret Weapons (discs 3 and 4, version 1.6 files) on the Vita. 444/222/222/166 MHz, no overclock, locked to 30.
  Evidence: out/sessions/captures/expansions.png, captures/xp/*.log and pictures.
  * All 14 maps with single-player scripts ran 24 s as single battles and ended by themselves. Second ten seconds, average/worst ms:
    Anzio 33.2/80, Husky 33.8/194, Baytown 34.2/306, Cassino 33.1/33, Salerno 33.1/38, Santo Croce 33.9/293, Eagle's Nest 33.8/186,
    Essen 33.1/34, Gothic Line 33.3/120, Hellendoorn 33.3/137, Kbely 33.8/285, Mimoyecques 33.8/202, Peenemuende 33.9/305,
    Telemark 33.8/201. First ten seconds 34.3-38.6 with a hitch of 0.4-1.4 s.
  * Peaks: engine heap 113.7 of 174, graphics RAM 134 of 165 (Essen), VMEM 96 of 96.
  * The Custom Game page, by touch on the Vita: ACTIVATE restarted as Road to Rome (22 maps in the list) and back as the base game (16).
    Its look was seen on the PC only.
  * Found and fixed: Instant Battle waited for a LOAD button that page does not have, on every map; started by touch now and played 60 s.
    Ground grid of 7 x 7 and 9 x 9 (Baytown crashed; Kbely wrong); colours given as one number drawn red; quoted "host" (Santo Croce
    had no flags; the base game's Bocage and Bulge use it too, not rerun on the Vita); result page pointed at REPLAY, not DONE.
  * On the PC only: every new vehicle moved under a test driver. Not checked on the Vita: new vehicles and weapons by hand, campaign with an
    expansion active, Eagle's Nest, Gothic Line and Peenemuende after the colour fix.

- 2026-12-17 bf_play: driving, wounds, touch, more soldiers. 444/222/222/166 MHz, no overclock, locked to 30. Driven by the self-test, not by a
  person. Evidence: out/sessions/captures (log names below), out/temp/hand.png, fight.png.
  * Driving, seen: a Sherman is boarded, 0 to 17.6 m/s in 6 s, turns both ways (down to about 2 m/s at full lock), reverses; a Willys jeep
    reaches 22 m/s in 4 s; an M3A1 drives. Earlier notes that all vehicles drive rested on flat-ground tests: they got wedged in real maps.
    On the PC every land vehicle of El Alamein, Bocage, Berlin and Kursk rammed ahead and backed out again: none stuck. Aircraft, boats and
    anti-aircraft guns were not looked at on the Vita with the new camera.
  * Wounds, seen (Berlin, 131320): 100 to 68 to 7 and alive, red flash and direction wedge, health bar and number.
  * Touch, seen: weapon bar, large map, pause and help pages, get in, get out, seats by number. A dragged finger does nothing.
  * Physics now 30 steps a second (was 60; the original's rate), engine and grip in half steps; crews no longer rebuild their vehicle for its muzzle.
    150 s battles, late = over the 33.3 ms slot:
      El Alamein 40 soldiers (130210): about 33.3 ms, 132 of 4446 late. Before, with 45: 42 ms after 50 s.
      Berlin 32 (131320): 33.3 ms, 44 of 4512 late. Tobruk 40: 660 of 4480 late (132524), then 54 of 4504 (134136).
    Every run has one hitch of 0.6 to 0.8 s in its first ten seconds.
  * Peaks over these: engine heap 116.3 of 174 MiB, graphics RAM 150 of 165, VMEM 94 of 96. Sound 0.4 to 1.5 ms a frame: over the 1 ms target.
      El Alamein 64, the most the engine takes: 716 of 4424 late (134722), worst ten seconds 36.0 ms. Berlin 32 again: 18 of 3617 (135218).
  * Not seen on the Vita: the crosshair's hit marks and the flinch. The test player never hit anyone in four battles, also when made to aim.

- 2026-12-17 (evening) bf_play: the user's play-test list. 444/222/222/166 MHz, no overclock, locked to 30. Driven by the self-test, not by a
  person. Evidence: out/sessions/captures/bf_play-172646, 173323, 173742, 174820, 175452, 180116.log; out/temp/arms1, f_arm, f_ber, f_oma, f_tob.png.
  * Seen: hands on BAR, No 4 and StG 44; BAR reload with the magazine out and in; grenade pin, throw, streak in flight; hit arrow from the front and the
    right without the red screen; health 39 points; Panzer IV on Kursk 17.9 m/s straight, 14 m/s through 45 degrees; weapons change by Left / Right from
    the start (the radio row used to stay open and take those buttons). The explosion itself was not caught in a picture.
  * View distance: up to twice the original's haze and detail, pulled in when a scene takes too long. At a fixed 2x Tobruk had 1311 of 4242 late;
    adjusting, 70 of 4380. Final build, 150 s: Omaha 32 soldiers 155 of 4498 late (64 of 4510 the run before, with stricter limits), Berlin 32: 77 of
    4506, Tobruk 40: 58 of 4448. At a fixed 2x El Alamein 40: 51 of 4510. Omaha's last minute and parts of Berlin and Tobruk ran at 1x.
  * Peaks: engine heap 119.2 of 174 MiB, graphics RAM 150 of 165, VMEM 94 of 96. Cores up to 95/30/43/36 %. Sound 0.5 to 2.3 ms a frame: over 1 ms.
  * One hitch of 0.4 to 0.8 s in the first ten seconds of every run.
  * PC only: bots held up on foot 0-14 % of the time (7 maps, 150 s), vehicles 11-38 %; crash test: no vehicle stuck for good. How it sounds was
    not heard by anyone. Other reloads than the BAR's were not all looked at.

## 2026-12-18
- Bots staying at their spawn point (user: Wake, Allies, the airfield). PC, 120 s battles, bots alive 40 s and still within 12 m of where they came in: Omaha 3-6 -> 0-1, Tobruk 11 -> 1, Wake 1 -> 0, four other maps 0-1. Vita, Wake as Allies with a camera over the airfield, four pictures over 150 s: no soldiers standing at the flag. Vita, Omaha 32 soldiers 150 s: bots at most 9.8 ms a frame after the first ten seconds (the first version of the building search froze it for up to 0.31 s), 49 of about 3900 frames late. Not seen: the same from the player's own eyes; the patrols in motion.
- Trailer capture mode (self-test "film"): frame-exact 30 FPS JPEG frames and the mixer's sound, seen as video on the PC.
- Start-of-battle hitch (2026-12-18): about 100 files were read in the first seconds (vehicle parts' sound scripts, the battle display's fonts and pictures) and the first step and posing did one-off work. Now read and run under the loading picture; what a battle still reads late is kept in ux0:data/bf1942/warm_<mod>_<map>.txt and read at the next load. Vita, worst frame of the first 10 s: Wake 999 -> (not rerun after the last change), Omaha 422 -> 40 ms, Kursk 297 -> 46 ms, Bocage as a first play 62 ms; Tobruk still 200 ms (physics 179 ms in one frame, not a file). Loading is 0.5 to 1.3 s longer. First plays still stutter 46-92 ms a few times when a sound is first heard.
- Texture memory on the Vita (2026-12-18): Tobruk 652 textures 67.6 MiB, Wake 668 / 53.1, Berlin 669 / 36.6; graphics memory free after loading (pool + VMEM): Tobruk 16 MiB, Wake 93, Berlin 119; engine heap peak 94-118 of 174 MiB.
- Aim down sights (2026-12-18, NOT working yet): the weapon moves and the view narrows on L (Vita picture bf_play-133418-arms-sights.png), but with the WWII Reality offsets the BAR stays right of centre: the port's first-person rig (center1pHands x left out, arms at 0.75 rad, fitted by eye) is not the original's, so the mod's numbers do not line the sights up. Crosshair flag was not set in that build (fixed in source, unbuilt).
- HD textures: BF1942graphicsmod2023.zip (ScureHD, MD5 dc8bb365...) is in user-inputs/mods-dl; nothing converted yet.
- Aim down sights (2026-12-18, seen on the Vita): L brings the weapon to the eye over 0.15 s, its rear and front sight (from its own mesh, tools/sights.py -> ux0:data/bf1942/sights.txt) on the line of view, crosshair hidden, the original's zoom kept. Pictures out/temp/ads-sheet.png: BAR, Thompson, No 4, Bazooka line up. Not yet pictured: StG 44, MP 40, K98, Panzerschreck, Garand, Type 5, Type 99, DP, Johnson, MP 18, Colt, Walther. The earlier entry's mod offsets are no longer used.
- HD texture pack catalogued (out/sessions/hd1.log): 1621 textures, 734 larger than the original's (2x 32, 4x 140, 8x and more 562), up to 4096; nothing converted or shown yet.
- Larger textures, trial (2026-12-18, seen on the Vita): tools/hd_pack.py took 31 weapon and soldier textures from ScureHD's pack at twice the original's size (its own smaller DXT levels, 20 MiB) into ux0:data/bf1942/hd/Archives/texture_hd.rfa, mounted over the game's. Before/after out/temp/hd-compare.png (BAR, US sleeve). Textures loaded: Omaha 44.6 -> 53.8 MiB, Wake 53.1 -> 62.8, Tobruk 67.6 -> 75.8. After loading: Wake VMEM 96 of 96, pool 82 of 165; Tobruk VMEM 95 of 96, pool 158 of 165 (7 MiB left). Delete the hd folder for the original's.

## Larger textures, pack 2 (2026-12-18, seen on the Vita, no overclock)
- Pack: ground detail (21 maps), buildings 382, vehicles 125, hand weapons 15, stationary 1; 281,364,793 bytes at ux0:data/bf1942/hd.
- Bug found and fixed: textures left at the original's size were read from the wrong place in the file (scrambled colours on Tobruk).
- Budget now also keeps the main graphics pool under 100 MiB. Wake: 52 whole, 44 original, pool 89/165, VMEM 96/96, 7 of 302 frames late.
  Omaha: 59 whole, 1 original, pool 85/165, VMEM 96/96, 2 of 304 late. Tobruk: 0 whole, pool 149-150/165, VMEM 95/96, 2-4 of 303 late.
- Still open: far houses on Wake and some houses and the factory on Tobruk are drawn dark/black with or without the pack (not a pack fault).
  Why the whole pack with ground tiles turned the near roofs black at 130 MiB pool is not known.

## 2026-12-21 (seen on the Vita, no overclock)
- All 21 maps load and play (Aberdeen, Battle of Britain, Coral Sea, Invasion of the Philippines, Liberation of Caen
  copied to the card today). Late frames in 10 s (of ~303), second load: most maps 1-5; Liberation of Caen 13-21,
  Guadalcanal 20-29, Midway 27, Iwo Jima 5-32. Guadalcanal's pool is 164 of 165 MiB even without larger textures.
  Midway takes 89 s to load (engine heap 153 of 174 MiB). One core at 85-100 % on Gazala, El Alamein, Guadalcanal.
- Dark distant buildings fixed (far levels without lightmap coordinates): Wake, Tobruk, Gazala, Kharkov, Berlin,
  Iwo Jima, Midway pictured; frame times unchanged.
- Aim down sights pictured for all 16 rifles/pistols the kits carry; 14 line up (StG 44 after a hand correction),
  Type 99 and Panzerschreck left on the original's zoom. MP 18: the soldier's arm covers the lower half of the view.
- Pictures: out/temp/swa.png, swb.png, lod-sheet.png, ads-sheet2.png; logs out/sessions/sweep.log, sweep2.log, after3.log.

## 2026-12-21, later: full-battle survey, touch, sights, boarding (all on the Vita, no overclock, 444/222/222/166)
- Survey: every bf1942 map, 32 soldiers, 90 s (out/sessions/survey.log, survey2.log; logs bf_play-140706 .. 165539).
  Late frames of ~2,600: Aberdeen 87-144, Battleaxe 83-99, Kursk 83, Gazala 74, Iwo Jima 68, Tobruk 54-63, Midway 57,
  Berlin 48-57, Wake 53, Market Garden 53, Guadalcanal 45, Bulge 31-44, Coral Sea 42-44, Bocage 39-42, Kharkov 39,
  Caen 36, Omaha 32, Battle of Britain 19-28, El Alamein 14-27, Stalingrad 17, Philippines 6. Averages 32.7-33.2 ms.
  [CPU-bound] on the worst: main core 75-87 % (bots, physics, drawing on one core); not GPU-, RAM- or VMEM-bound.
  Load to ready 50-77 s; Midway 94 s. Sound 1-2 ms a frame on most maps (target under 1 ms); under 1 ms on Philippines,
  Caen, Omaha. Peaks: engine heap 91-159 MiB of 174 (Midway), graphics pool up to 164 of 165 (Guadalcanal), VMEM 93-94 of 96.
  Bots alive 40 s+ still within 12 m of where they came in: Philippines team 2: 16; El Alamein team 2: 5; others 0-2
  (first 7 maps not counted: the count was added mid-survey). Wake: 0.
  Tobruk start hitch: gone (worst in the first 10 s 45 ms, two runs); a separate 88 ms drawing frame mid-battle on both.
- Touch walk-through: front-end tour (menu0-7: all tabs, level list, options pages, quit confirm) and in battle
  (hand-*: weapon bar pick, large map, pause, boarding the Fletcher, seat 4, out) all by touch. The in-battle test's
  help-row tap had hit "Larger textures" (two rows added): port.cfg restored to "hd 1 ads 1", test coordinate fixed.
- Aim down sights: MP 18 (eye 8 cm behind its rear sight) and Panzerschreck (through its own frames) seen lined up:
  out/temp/s3-sheet.png. 15 weapons.
- Boarding by the game's entry points: Sherman (Omaha) seat 1 of 4 entries, Zero (Wake), Fletcher seat 1 of 5 entries.
- Held weapons, scout and anti-tank of each side (out/temp/weap-sheet.png): textures fine; the No 4 sniper's scope
  was not drawn: No4.ske names its sight bone "SIKTE     " (trailing spaces), the match failed and the scope sat on the
  base bone inside the stock. Bone names now compared without trailing spaces; seen fixed on the Vita (out/temp/no4-aim.png).
- Seen in logs: the menu background picture and the loading picture refused by the graphics library (error 0x500) with
  75 MiB of graphics memory free. Closed 2026-12-21: a false alarm. vitaGL's glPixelStorei knows only GL_UNPACK_ROW_LENGTH
  and reports GL_INVALID_ENUM for GL_UNPACK_ALIGNMENT, which the odd-size upload asked for (measured: the error came from
  the upload step, even for the 1x1 white texture). The pictures were drawn all along (menu0.png). The call is gone (RGBA
  rows are always 4-byte aligned); menu tour bf_play-213357 and Wake bf_play-213644: refused 0, Wake 7 late of 898.

## 2026-12-21: expansions on the Vita (the owner's Road to Rome and Secret Weapons files, 48 files copied and verified)
- 60 s battles, 32 soldiers, no overclock (out/sessions/xp.log; pictures out/temp/xp-sheet.png):
  Anzio: ready 70 s, 16 late of 1,792, worst 145 ms, sound 1.5-2.1 ms, main core 70-81 %, pool 110 MiB.
  Husky: ready 66 s, 5 late of 1,796, worst 88 ms, sound 0.7-1.2 ms, main core 46-56 %, pool 94 MiB.
  Essen: ready 76 s, 204 late of 1,762, worst 105 ms [CPU-bound: main core 70-87 %, 1,100-1,300 draws], pool 134 MiB.
  Telemark: 37 late of 1,790, worst 116 ms, sound 0.5-1.5 ms, main core 68-78 %.
  VMEM 96 of 96 MiB at ready on all four. Bots stuck at spawn: 0-2.
- Missing textures (drawn white): texture/sherw2_f (Anzio, Husky, Telemark), texture/wsdaater01 (Essen), an empty name
  (Essen, Telemark). Not looked into yet.

## 2026-12-21: bots that stayed at the spawn point (on the Vita, no overclock)
- El Alamein, 9 team-2 bots for 70 s: waiting for a route counted as stuck, so each asked for a new route every 5 s
  while the last was still queued; the single planning thread (core 3, 100 %) fell further behind. Fixed in game.cpp:
  no stuck check or re-plan while a route is being worked out; a superseded search is skipped.
  After (90 s, 32 soldiers): El Alamein 0 stayed (54 late of 2,593, worst 88 ms; before 14-27 late with 9 bots idle),
  Gazala 0 stayed (57 late, before 74). Core 3 still peaks at 95-100 % in some 10 s windows (route searches).
  Logs bf_play-194512, -195018; out/sessions/stuck2.log.
- Invasion of the Philippines: 15-16 team-2 bots idle with no orders. Not a bug: the level has no ai/ files and no
  navigation map in the owner's game (also Aberdeen, Coral Sea); the original's single-player list leaves these out
  (17 maps). Left as is; only the self-test plays them with bots.
- Vita menu pages on the PC (menu_shot `v`, not yet on the Vita): main, Campaign, Instant Battle, Controls, Customize,
  Video, Sound 1/2 and 2/2, Custom Game, Intro, Credits, quit dialog all laid out (out/temp/vita-menus-1/2.png).
  Checked by input: Music box tap 1 -> 0 (game plays its UnCheck sound); Campaign Easy/Hard rows move the game's
  sliders; Instant Battle Hard 4, Easy 2; d-pad walks and scrolls the Sound page; page arrow keeps focus; Music
  Volume 50 -> 60 % by d-pad right. Not checked: in-battle pause, spawn, scoreboard, loading/briefing/results pages
  (not laid out yet).
- Vita battle pages on the PC (ingame_shot, Wake, allied; out/temp/vita-battle-1/2.png): briefing (LOAD), loading
  60 %, PLAY, result, ending both pages, spawn screen alive and dead, scoreboard laid out. By input (PRESS=1): touch on
  Medic -> kit 3; Right -> spawn group 1 -> 4; L -> team 2 -> 1; Up -> kit 2; Cross -> deployed; Cross on LOAD ->
  LoadSinglePlayer. Not checked: result buttons by input (they press the original's own controls, as LOAD does),
  anything on the Vita. The pause menu is the port's own (vita/game/main.cpp) and not restyled yet.
- Spawn points as touch targets (PC, Wake allied, PRESS=1): a finger 9 px off each of the 5 points chose it (groups
  1-5); the focused point shows a frame (out/temp/vita-spawn-points.png). Cross or a second touch on the chosen point
  deploys, as on the classes. Not yet on the Vita.
- Larger pages wired into the Vita code (2026-12-22), built, NOT deployed (the user: keep it PC side): front end
  (menus.cpp run_menu), briefing/loading/result/ending (ask, LoadingScreen), spawn screen, scoreboard and a restyled
  pause menu in battle (main.cpp; real maps only, the test level keeps the old pause). Build exit 0
  (out/sessions/vita-build-bigpages.log); play.self 3.07 MB. Pause page checked on the PC (out/temp/vita-pause.png:
  Down x5, Right turns Larger textures off). Nothing of it seen on the Vita yet: memory, frame time, touch unmeasured.
- Respawn screen lost while dead (user report, 2026-12-22): reproduced on the PC (ingame_shot LOST=1, Wake): the old
  Circle shut the spawn screen without asking to come back (Circle is also crouch), the player stayed dead with no
  screen for 30 s and on. Fixed in Ingame::tick: dead, screen shut and not deploying -> it opens again; deploying but
  still dead 25 s on (no spawn point held) -> again. Old Circle while dead now = CLOSE (in at the next wave, as the
  original's CloseSpawnInterface). A "Down: class and spawn point" line while waiting. After: LOST=1 screen back at
  once and held; LOST=done respawned at the 20 s wave; PRESS=1 checks unchanged. PC only, not on the Vita.
- Vehicle jams (user's play-test list, 2026-12-22), PC only: driving bots held up by what they did (new "by what it
  did" line in obf_sim) and a JAM_TRACE of what each stuck one faced. Most stuck tanks on the desert maps had their
  nose in barbed wire. The game's own tank path maps leave barbed wire open (Gazala 0 of 190 footprint cells, Tobruk 31
  of 1090, El Alamein 36 of 770) while marking every sandbag, crate, ruin and fence; its infantry maps block all of
  it. Barbed wire is the game's only Obstacle-type template. Now Obstacle objects stop soldiers and not vehicles
  (hulls and wheels); bullets and sight still meet them. drive_test WIRE=1: soldier stopped at the wire both ways;
  Sherman, Panzer IV, Willys, Kubelwagen pass it as an Obstacle, stop at it as solid. Military fences' wire parts share
  the material but are blocked on the tank maps (Stalingrad 100 %): left solid.
  Also: sharp turns from standing at up to 0.8 gas instead of 0.3. Held-up driving time, 6 maps x 150 s, 32 players:
  741 of 3625 s (20.4 %) -> wire 522 of 3673 (14.2 %) -> both 432 of 3464 (12.5 %). El Alamein 15 -> 3 %, Gazala 22 ->
  11 %, Tobruk 19 -> 13 %, Berlin 36 -> 31 %, Bocage 21 -> 18 %, Kursk 17 -> 18 %. On foot unchanged (5.7 -> 5.5 %).
  Engine tests ok. Vita build exit 0 (out/sessions/vita-build-jams.log), not deployed. Logs out/sessions/jams/.
- Barbed wire, user's choice (2026-12-22): bullets, shells and sight lines pass it; grenades still bounce off it;
  soldiers still stop. drive_test WIRE=1: a bullet at it went on to x 780 (solid: hit at 511). PC only.
- Bot routes on foot (user's play-test list), PC only, 11 maps x 3 battles x 150 s, 32 players (SEED=1..3; old ways
  kept behind switches for this A/B). Held up on foot: 6.21 % -> 3.88 %. Kursk 11.4 -> 1.4, Tobruk 10.8 -> 8.9,
  Stalingrad 7.2 -> 3.4, Wake 6.5 -> 2.1, Iwo Jima 6.0 -> 3.8, Omaha 10.4 -> 10.7, the rest small. Conquest flag
  captures 58 -> 63; bots put on their way 264 -> 224. Engine tests ok; ingame_shot PRESS checks unchanged.
  Changes: legs keep 0.4 m clear to each side; a corner waypoint is passed early only with a clear way on; gaps in the
  level's infantry map beside cells it blocks filled from low objects' collision walls (fences: Kursk's map had a third
  of its fence line open); the way out of a blocked cell tested at knee and chest, both shoulders; a route short of
  its goal tries the open map too, and the bot waits at its end instead of walking into the wall; knee-high things
  with room above are jumped (234 times in 33 battles); bots on a ship's deck walk to a landing craft with a free seat;
  deck spawn points under the deck surface lifted onto it.
  Still wrong: Iwo Jima's troop ship spawn far from the boats is inside the ship, whose collision is solid columns
  (the original's ships are hollow with rooms): soldiers spawning there are pushed out into the sea. Omaha's
  defenders at one gap in the bunker line. Vita build exit 0 (out/sessions/vita-build-routes.log), not deployed.
- Hollow ships (2026-12-22), PC only. Soldiers, shots and sight meet each big ship's own collision mesh (a kinematic
  body kept on the hull every step); boats, vehicles, shore and other ships still meet the 8 m columns. Bots on board
  walk a grid built from that mesh to their goal or over the side. SPAWN_CHECK=1 (a soldier left 5 s on each ship
  spawn point; old in brackets): Iwo Jima 10/10 (2), Wake 9/9 (3), Omaha 3/3 (2), Midway 32/33 (13), Coral Sea 13/13
  (3), Guadalcanal 13/14 (10); the two misses are surfaced submarines, whose decks are awash. Battles (3 x 150 s each)
  held up on foot vs the last runs: Wake 2.1 -> 2.8 %, Iwo Jima 3.8 -> 3.2 %, Midway 0.7 %, Guadalcanal 4.4 %, the
  land maps unchanged; Omaha 10.7 -> 15.8 %, all of it at the known gap in the defenders' bunker line (seed 1 equal,
  seeds 2-3 more defenders there). Wake boardings of landing craft 76 -> 84. Physics bodies per step on the PC
  94-143 us (was 127-131). Engine tests ok. Vita build exit 0 (out/sessions/vita-build-ships.log), not deployed: Vita
  memory and step time of the deck meshes and walk grids (about 0.7 MB per carrier type) not measured yet.
- Ship ladders (2026-12-22), PC only. LADDER_CHECK=1 (a soldier walks straight into each ship ladder from each side for
  8 s; climbed = standing off the ladder within 2 m of its top): Iwo Jima 7/7, Wake 26/26, Omaha 6/6, Midway 53/53,
  Coral Sea 27/27, Guadalcanal 20/20. Bots' ship grids join ladder feet and tops (destroyers 6 of 6, Japanese carriers
  12 of 22; the rest end on floors the grid does not hold). SPAWN_CHECK way off the ship from 73 of 77 ship spawns; the
  other 4 stand on gun mounts outside the grid (bots there walk straight until on a deck) and 1 more is a submarine
  awash. 42 battles: on foot 4.08 -> 4.15 %, land maps unchanged, Iwo Jima 3.2 -> 3.5 %, Wake 2.8 -> 3.4 %. Engine tests
  ok. Vita build exit 0 (out/sessions/vita-build-ladders.log), not deployed.
- Fixed guns (2026-12-22), PC only. GUN_CHECK=1 on 18 base-game maps: 201 guns (Stationary MG42 and Browning, AA_allies,
  Flak 38, Defgun, 4 radar towers' AA), every one fires its own weapon (muzzle found) and turns and lifts on the look
  inputs; a floor within entry reach of all 201 (a soldier stood there and settled), 136 on a route from the nearest
  spawn on the infantry map. 42 battles, against the same build with FIXED_GUNS=0: on foot 4.33 -> 4.49 %, driving
  11.83 -> 13.53 % (Tobruk, Market Garden and Berlin; not from meeting guns: those battles went the same with vehicles
  not steering round guns); bots into guns 173 times. Deck grid: step 0.45 -> 0.38 m and a bot is on a floor only up to
  0.3 m over its feet (one stood 0.4 m under a floor on Guadalcanal's destroyer for 100 s); ship spawns with a way off
  74 -> 73 of 77 (Wake 8 -> 7). Engine tests ok. Vita build exit 0 (out/sessions/vita-build-guns.log), not deployed.
- Aircraft (2026-12-22), PC only. The original's flight rules replace the placeholders (FIDELITY.md item 1). drive_test FLY at
  200 m (lift fades to nothing at 1000 m, the original's default): 11 base-game aircraft take off in 6 to 10 s, level top speed
  66 to 74 m/s (B-17 73), climb at a 20 deg nose 13 to 15 m/s (B-17 7.4), 90 deg of roll in 1.0 to 1.8 s, loops 8 to 16 s
  (Bf 109 only 250 deg in 30 s; Val and Stuka 24 to 28 s, hanging at the top), sink 5 m/s with the engine off at 15 to 24 m/s.
  Before: B-17 could not hold level, Stuka and Il-2 never sank, Bf 109 and Val no loop. Bot pilots: the take-off holds the nose
  at 10 deg from 15 m/s with a pull that grows as the speed falls and damping on the nose's rate; a bot counts as flying 8 m
  above where it got in at over 25 m/s (a carrier deck is ~30 m up, which had it pulling full back stick standing still).
  Battles (3 seeds, 150 s): Midway 2 take-offs, 0 lost (was 1 crash a battle); Coral Sea 2, 0; Battle of Britain 6 to 7,
  1 to 3 lost (the Ju88 hits something on its runway at 21 s, the same on the old model); Kharkov 4, 0 to 2 (shot down);
  Battleaxe 4, 0. Wake: no take-off, as on the old model (not looked at). Engine tests ok; Vita build exit 0, not deployed.
- Aircraft on the ground and bot pilots (2026-12-23), PC only. Found and fixed: (1) the steering bundle's direction (the sign
  of setAcceleration, as RotationalBundle::calculateAndClipAngle) was ignored, so tail wheels steered backwards; only aircraft
  tail wheels and two raft outboards say minus. (2) The SBD's, Spitfire's and Val's collision hull reached 0.1 to 0.2 m under
  the tail wheel: the tail dragged, the wheel never touched; aircraft hull points are now lifted onto the plane through the
  three wheels' undersides (HULL_UNDER_WHEELS=1 restores). drive_test PROBE: yaw +1 at a taxi turns 10 of 11 base aircraft
  right (B-17 left, whichever way its tail wheel points: open). (3) Bots: take-off line search (takeoff_line; the heading it
  stands on unless blocked within 25 m), wings levelled and little rudder once off the ground, dives capped at 30 deg, banks
  at 55 deg attacking, 4 s of sink kept in hand for the pull-out, wings level and nose down under 35 m/s.
  Battles, 6 air maps x 3 seeds: 62 take-offs, 0 given up on the ground, 3 aircraft lost (1 shot down, 2 SBDs in the same
  second on Wake seed 2). Wake 2 to 3 take-offs a battle (was 0), Battle of Britain's Ju88 gets away, Kharkov and Battleaxe
  lose none to crashes. Expansion aircraft in the rig: Bf 110, Mosquito, AW 52, C-47 (takes off now), Goblin, Ho 229, Natter
  all fly; the jetpack does not lift (open). Omaha's fletcher2, standing still: 2 of 5 entry points within reach of a deck
  (the other three 5 to 16 m from any floor; not looked at further). Engine tests ok; land battles as before; Vita build
  exit 0, not deployed.

## B-17 on the ground, rocket pack (2026-12-23, PC only, not on the Vita)
- B-17: the left turn was the flight rig setting it down 2 m up, on its belly (its wheels reach 3.4 m down); the game
  itself spawns it on its wheels. Rig now stands every aircraft on its wheels. Taxi at 5 m/s, 14 s: all 11 base
  aircraft turn right with right rudder, left with left, straight with none (out/sessions/taxi-all.log). Flight suite
  unchanged, B-17 off the ground in 8.4 s (out/sessions/fly6.log).
- Rocket pack: Essen lays out 3 kits; taking one gives its 4 weapons and the pack. From open ground (JETPACK_CHECK,
  out/sessions/jetpack-*.log): held 0.25 s 11 m up, 0.5 s 29 m, held on 51 m with heat at 1 after about 1 s; no push
  under a roof; falls at 7 m/s2 with the pack passive; a 29 m drop without braking kills (41 of 39 points).
- Engine tests ok; battles Essen, Wake, Kursk run through (exit 0); Vita build exit 0, not deployed.

## Kits, parachute, soldier air physics, Il-2 take-off (2026-12-23, later; PC only, not on the Vita)
- Kit on the ground draws its bag only (was a pile of its helmet, guns and pack). Swap on Essen: took the rocket
  pack, the Assault kit was left lying and shown (out/sessions/jetpack-*.log).
- Pack with the soldier's drag: held 0.25 s 13 m, 0.5 s 27 m, held on 41 m.
- FALL_CHECK on El Alamein from 300 m: free fall settles at 37 m/s, parachute 7.6 m/s, no landing damage; jump
  1.25 m standing and running (6.5 m along in 1.5 s).
- Kursk: the Il-2 that ran flat into the hill at 33 s and 99 s now takes off; seeds 1 and 2, 4 take-offs, none lost.
- Engine tests ok. Land battles (Tobruk, El Alamein, Kursk, Berlin, Stalingrad, Omaha; seeds 1, 2) all exit 0, time
  held up on foot at or under the earlier runs (out/sessions/reg2.log). Air battles A12, 8 maps x 3 seeds: 59
  take-offs, none given up, 3 lost, all on Kharkov in mid-air during attack runs (speed halves at 90 to 125 m up:
  a collision in the air, not the take-off). Vita build exit 0, not deployed.
- Not checked: the pack's sound and flame by eye and ear, the Recover bar's look, the Vita's Triangle prompt for kits.

## Collision damage, trees, combat area, submarines, team change (2026-12-23, evening; PC only, not on the Vita)
- Engine tests ok, with a new one: a car at 15 m/s meeting a soldier is reported once at its speed, at 5 m/s not at
  all; two cars meeting give one report each (out/sessions/test_engine12.log).
- Battles (COLLIDE_LOG=1, out/sessions/collide-*.log): Kursk 6 vehicle hits, El Alamein 10, Kharkov 17; e.g. a
  Kubelwagen into a Panzer IV at 23 m/s loses 47 of 50 points, two aircraft meeting at 113 m/s are both destroyed.
  No bot was run over in the logged battles. RUNOVER_CHECK on El Alamein, a Sherman thrown at the standing player:
  at 5 m/s nothing, at 9 m/s 27 points, at 12 m/s 44 (dead), at 20 m/s 110. By the table a jeep does 40 points
  at 10 m/s, a tank 30, an aircraft 5.
- DROP_CHECK on El Alamein: 3 m 0, 4 m 1.0, 5 m 3.6, 6 m 9.2, 7 m 18.3, 8 m 32.6, 10 m 83.7 points.
- OUTSIDE_CHECK: 30 m beyond El Alamein's edge the warning counts 9 to 0, then 5 points a second, dead at 18 s.
  Every base map: all spawn groups stand inside the painted area (Berlin 99% painted outside, Tobruk 92%).
- Trees: Bocage 6 kinds with a trunk mesh, Guadalcanal 14; battles exit 0.
- SUB_CHECK on Midway: Gato and Sub7C lie level, go down when asked (to the sea bed at 14 to 16 m there: the water
  is 20 m deep), lose air below periscope depth and get it back, and come up again.
- Regression: 12 land battles exit 0 (out/sessions/reg3.log); Omaha, Midway, Wake seeds 1 and 2 exit 0, time held up
  as before (Omaha on foot 265 and 268 s against 233 and 317). Vita build exit 0 (out/sessions/vita-build-world.log), not deployed.
- Not checked: any of it by eye; the warning text and submarine instruments on the HUD; a submarine in deep water
  under way; bots' deaths by falls over a long battle (none in the logged ones).

## Tracks, knives, guided rocket, air traffic (2026-12-23, night; PC only, not on the Vita)
- Tank tracks: by numbers only. Tiger 63 m ahead: both tracks' textures ran 118 (1.97 a metre by its mesh); M10
  73 m: 152 and 154; turning on the spot the two sides run by themselves. Not seen on a screen. The Vita build
  compiles with the track shader variants (out/sessions/vita-build-sw.log, exit 0); shaders compile on the device
  only, so they are unproven.
- Knives (KNIFE_CHECK on Essen, both knives): a stab from 5.1 m misses, from 3.4 m takes 40 points (dead), one
  blow for a held trigger; a thrown knife hits a bot held still at 12 m and at 8 m (8 points in the leg), one
  knife used each. A bullet's last step now covers only its remaining time: before, the blow reached 1.7 m.
- Guided rocket (ROCKET_CHECK on Essen): three launches, 20 s apart. Flown until it came down: 7.5 s, top speed
  142 m/s, 254 m high, 38% of the fuel; left by the exit key at 3 s; ended by its own shot at 3 s. Each time the
  player is back at the launcher alive. From the ramp at 70 degrees it leaves at 97 m/s; straight up it loses
  30 m/s in the first step (cause not found).
- Bot aircraft: a pilot waits with its take-off for traffic on its line and breaks off from an aircraft close
  ahead; aircraft standing or rolling on a carrier take no damage from it, and one brushing a ship under 2 m/s
  takes none (4 of Coral Sea's were lost at the bow). 16 air battles exit 0 (out/sessions/air-bb.log):
  Kharkov seed 1 from 2 aircraft lost in a mid-air meeting to 0; Coral Sea 2 lost in each battle, Guadalcanal 4
  and 3, El Alamein 6 and 4 (these include shot-down ones; not told apart).
- Expansion fixed guns: 215 of 218 entry points in reach (out/sessions/guns-xpacks.log).
- Ship entry points: Omaha 5 of 5 in reach, Midway 46 of 46, Guadalcanal 26 of 26, Wake 9 of 9, Iwo Jima 9 of 9.
  The earlier "out of reach on Omaha's destroyer" was the check's fault (the ship under way, the test soldier
  not carried with it).
- Objective mode run on Essen and Hellendoorn (Secret Weapons), exit 0; Essen after 126 s: tickets 98 / 86.
- Regression: 16 base-game battles (8 maps, seeds 1 and 2) and 5 expansion battles exit 0 (out/sessions/reg4.log).
  Engine tests: "engine tests ok" in 27 of 28 runs; one run aborted with "corrupted double-linked list" and did
  not repeat in 24 more. An abort of the same test program is also in the log of 2026-12-17, so it is older than
  this work; its cause is not found.
- Not checked: anything by eye or ear (tracks, the rocket's view, the knife's swing and sounds); the rocket
  against a flying aircraft; knives and the rocket through the Vita's controls.
- 2026-12-24 Deployed bf_play.vpk of 2026-12-23 23:48 (3.19 MB; everything since 2026-12-22 02:34) to the Vita, on the
  user's word. Installed, launched to the menu: archives opened in 2.4 s, menu ready, 16.7 ms a picture, 2.1 ms of
  work, sound 0.098 ms a block; engine heap 5.2 of 174 MiB, graphics pool 36 of 165, VMEM 19 of 96; 444/222/222/166 MHz,
  no overclock. Only the menu was seen (by its log, out/sessions/captures/bf_play-010208.log): no battle run, so the
  larger pages in battle, tracks' shaders, knives, rocket, ships, ladders and guns are still unseen on the Vita.
- 2026-12-24 Crash on the Vita (user, playing Guadalcanal, 64 soldiers, about 12 s into the battle): data abort, a write
  to address 0 in nav_path on the game thread while bf_background was in nav_path too (out/sessions/crash-1224-core.txt).
  Cause: board()'s search for a way to a fixed gun (added 2026-12-22, never run on the Vita) is made at once on the game
  thread and shared the kept search tables with the background planner. Fixed: two sets of tables, the direct search has
  its own. PC: engine tests ok, Guadalcanal 64 players 150 s exit 0. Vita build exit 0 (vita-build-navfix.log), deployed,
  at the menu; the fix is NOT proven on the Vita (no battle run by me). In that run before the crash: first 10 s avg
  33.32 ms, worst 58.0, 3 of 301 late; heap 125.9 of 174 MiB, graphics pool 164 of 165, VMEM 96 of 96.
- 2026-12-24 Play tests on the Vita, round 1 (out/sessions/playtest/BUGS.md, one log a map): 18 base maps, 150 s, 64
  soldiers. 11 finished, 3 crashed (Berlin, Bocage, Gazala: workers in forces() at a first-use value), 4 stopped out of
  memory (Wake, Midway, Iwo Jima, Coral Sea: building the ship-deck grids took 12-70 MiB). Of the 11, 4 at 33-35 ms, 7 at
  40-58 ms, CPU-bound. Fixes for both made and passing on the PC (engine tests ok; Wake, Iwo Jima, Midway, Coral Sea,
  Berlin 150 s exit 0; deck grids equal, built in 1-6 MiB); Vita build exit 0 (vita-build-pt1.log). NOT installed or run
  on the Vita yet: preflight refused (OpenTDU_Win32 running on the PC).
- 2026-12-24 Play tests on the Vita, round 2, build of 03:47 (BUGS.md): the 7 failed base maps and all 14 expansion maps
  played 150 s with 64 soldiers, no crash, no out-of-memory; both fixes seen working on the Vita. 64 soldiers: 33-62 ms a
  frame (Gothic Line 62.1, Eagle's Nest 55.2). 32 soldiers: Tobruk 33.8 ms (was 54.0), Kursk 36.1 (was 57.7). Ship maps
  stall 1.2-2.8 s when a deck grid is first built; Midway heap peak 167 of 174 MiB; Coral Sea 50 of 64 bots stay at
  their spawn point. Nothing looked at by eye; the player only on foot.

- 2026-12-24 64 soldiers at the 30 lock, measured on the Vita (builds of 10:41 and 11:45; 150 s self-played battles,
  team 2, logs out/sessions/playtest/*s6-t2.log and *s8-t2.log; the harness asks the Vita nothing while the battle
  runs). Frames late of frames played, worst frame: Kursk 120 of 4492, 51 ms (was 1786 of 3402, 57.7 ms average);
  Tobruk 88 of 4494, 163 ms; Gothic Line 80 of 4488, 108 ms (was 62.1 ms average); Eagle's Nest 100 of 4487, 86 ms;
  Battleaxe 103 of 4374, 86 ms; Market Garden 83 of 4499, 189 ms; Guadalcanal 70 of 4492, 55 ms; Berlin 170 of 4427,
  78 ms; Midway 54 of 4507, 63 ms (was 325 late, worst 2827 ms). All average 33.2-33.3 ms. No crash; at most 1 bot a
  team left at a spawn point. Kursk: main thread 26 ms a frame, cores 88/34/51/36 %, sound 2.16 ms (over its 1 ms).
  Peaks: heap 168.2 of 174 MiB (Midway), graphics pool 164 of 165 (Guadalcanal), VMEM 92 of 96.
  What did it: stacked soldiers pass through each other (Kursk's dearest physics step 20 -> 3.3 ms on the PC); the
  in-view pass and the bones on all cores, one pose a soldier; physics beside the drawing; held weapons, sprites and
  HUD sent in one buffer; ship deck routes searched on the background thread. The 0.2-0.35 s hitches of rounds 1 and 2
  were the test harness's own (its question to the bridge every 10 s stalled a core). NOT checked: anything by eye,
  the player driving or flying, the other 23 maps on this build, battles over 150 s. Loading Midway takes 37 s for the
  ships' deck grids alone.
- 2026-12-24, second round on the Vita (builds of 13:37 to 17:15; logs out/sessions/playtest/*f1..f4-t2.log, *o1..o3):
  all 32 maps played 150 s with 64 soldiers on the build of 13:37, no crash, every one 33.2-33.3 ms on average; frames
  late of about 4500: 33 to 183 on 31 maps, Kbely Airfield 409. After two more fixes (builds of 16:22 and 16:57) rerun:
  Kursk 56 late, worst frame 48 ms; Tobruk 77, 50; Stalingrad 34, 54; Omaha Beach 53, 51; Berlin 57, 50; Essen 53, 56;
  Mimoyecques 93, 68. Kbely Airfield NOT fixed: 734, 349 and (build of 17:15) 416 late of about 4450, in fights with the
  main thread at 33-34 ms. Seen working: files read during a battle 22-55 -> 1-3 (sound scripts read once, animations
  and skeletons read ahead); the ships' deck grids from their files (Midway 37 s -> 0.6 s of loading from the second
  time, Wake 0.2 s); Midway's heap peak 168.2 -> 142.4 MiB of 174 (hull points freed, shapes shared); the 134 ms count
  of the infantry map's areas moved to loading; gun route searches and spawn waves spread over steps (no frame over
  70 ms left on the maps rerun). Sound NOT under its 1 ms: 2.0-2.2 ms a frame on Kursk, Tobruk, Kbely with 16 voices
  mixed (0.8 on Midway); the time is the mixing of the heard voices themselves. Coral Sea: 42 bots stay where they came
  in, and that is the map: a carrier (5 seats) and two aircraft a side. Three "long frames" of round one of this run
  (Essen, Mimoyecques, Peenemunde, 190-210 ms at 228 s) were the harness's first question again; it now waits longer.
  NOT done: battles longer than 150 s (two of 600 s were stopped at the user's word before they ended); anything by
  eye; the player driving or flying; the 25 other maps on the builds after 13:37.

- 2026-12-29 Play tests on the Vita, builds of 03:41 and 11:50 (logs out/sessions/playtest/*g1-t2.log and *g2-t2.log,
  150 s self-played battles, 64 soldiers, team 2): all 35 maps on the card played to the end, no crash, 33.2 ms a
  frame on average everywhere. These builds carry everything written since 24 December: knives, blasts' cover and
  push, collision damage, material 99 (on), static meshes wound for the physics library, the stuck bots' footing,
  the client mode. Frames late of about 4500: 1 to 144 on 34 maps (Aberdeen 144, Hellendoorn 113, Telemark 79,
  Baytown 74), Kbely Airfield 573 and 484 (as before: NOT fixed). Worst frames 38 to 69 ms, but Iwo Jima 101 ms
  (eight sound files read late for the first time; they are on its read-ahead list now).
  Found by it and fixed in the build of 11:50: once a battle a frame of 42 to 46 ms (183 ms on Tobruk, Guadalcanal,
  Midway) in one bot's choice of goal: the sizes of the walking grounds were counted a second time at first need
  (code of 26 December). After: no choice of goal over 7 ms in the 26 battles run on that build; dearest other
  pieces: boarding 39 ms once on Mimoyecques and 13 to 20 ms on Omaha, Baytown, Hellendoorn, Salerno (old, up to
  53 ms on the builds of 24 December; not looked into); Berlin 90 -> 56 late and worst frame 76 -> 47 ms, Kursk
  113 -> 30, Tobruk 44 -> 37, Omaha 15 -> 14.
  Peaks: heap 142.5 of 174 MiB (Midway), graphics pool 164 of 165 (Guadalcanal), VMEM 96 of 96 while loading.
  Sound still over its 1 ms: 1.8 to 2.2 ms a frame in fights. Tracers yellow (the user's wish): one seen in a
  picture of Kursk (out/sessions/captures/tracer/s4.jpg), end-on and a few pixels long.
  NOT checked: anything else by eye; the player driving or flying; battles over 150 s; whether a bot or vehicle
  died by material 99 (the Vita's log does not say).
- 2026-12-29 The Vita on a server, build of 11:50 (logs and pictures out/sessions/net-vita/j1..j3): joined the
  local 1.61 dedicated server (this PC, LAN mode, Berlin Conquest) over Wi-Fi three times. sceNet starts, the
  socket and the network thread work; the server named its level 0.7 s after the request, the level loaded in 50 s
  and the server let the Vita in as player 0; ping 4 to 13 ms, 0 to 3 of the server's packets missing in a minute.
  DONE on the spawn screen (a touch through the bridge) spawned the soldier at the Russian base; turning and
  walking by injected sticks moved the view, the server put the view right once (1.2 degrees). Frames 33.1 ms,
  main thread 7 ms, cores 21/4/1/11 %. Screenshots through the bridge cost a 175 ms frame each (the harness's).
  NOT checked: another player on the server (it was empty), vehicles, firing (the hand weapon's state is not read
  from the server yet: the magazine stayed at 47 with the trigger held), a map change, a public server, a server
  that checks the key or the content, a session over two minutes.
- 2026-12-29 The Vita against public internet servers (the owner's yes given), build of 14:26: two servers, then a
  sweep of four, all stalled the same way. sceNet came up, the request went out, a few packets came back, but no
  level was named in 15 s, so the app dropped back to the menu ("no level named after 15.0 s"). The PC test client
  (bf_join) stopped at the same place. At the time this was put down to the servers' CD-key check, whose backend is
  gone. That was WRONG: see 2026-12-30 (an official server whose backend is gone waits six seconds and lets the
  player in) and 2026-12-31 (the cause was a fault of the port's own). The local LAN server had let the Vita all
  the way in, as above.
- 2026-12-29 Crash/bug dumping (1.0 release readiness), built and seen on the Vita (build of 18:32). When a session
  logs a FAILED/ASSERT, or the app faults and the kernel writes a crash dump timed to that session, the last
  play.log is kept as ux0:data/bf1942/reports/report_01..20.log (20 rotating), each ending in a header: build,
  title, reason (crash vs failure) and how to share; a README.txt in the folder explains it; tools/collect-reports.sh
  pulls it all off the card (--cores also fetches the named psp2core). Verified on-device: a planted play.log ending
  in FAILED was rolled into report_02.log with the right header and reason on the next launch
  (out/sessions/net-vita/report_02.log), README.txt written, collect-reports.sh fetched the folder.
  Fixed a false positive first: the Vita writes every homebrew's psp2core into the shared ux0:data, and this console
  also runs the TDU port, so the old "newest dump since last start = we crashed" rule had attributed a TDU crash to
  us (the kept report named psp2core-...-0x0038cf29d1, which parse_core reads as process TDUV00001, not BFVG00001;
  our Kursk self-test had merely been closed, not crashed). Now a dump counts as ours only when the Unix time in its
  filename lands within 30 s of where our session's log fell quiet (one app runs at a time, so nothing else could
  have faulted then); reports/seen.txt records each session's start wall-clock to arm this.
  NOT yet seen: a real crash caught and attributed on the device (the feature will prove itself in the field). Still
  open for a clean disseminated 1.0: with no game files present the app falls into the made-up test rig instead of a
  "install your Battlefield 1942 files" setup screen (AGENTS.md forbids offering the rig), and our own UI assets
  (hand-*.rgba etc.) and a message font live on the card, not in the VPK -- both are the next release task. The AGPL
  written offer is in SOURCE-OFFER.md (the source URL is the user's to fill before distributing).
- 2026-12-29 No-game-files setup screen (1.0 release readiness), built and seen on the Vita (build of 18:55). A fresh
  player with no Battlefield 1942 data no longer drops into the made-up test rig (AGENTS.md: never offer the rig):
  play() now, when ux0:data/bf1942/Mods/bf1942/Archives is absent and this is not a self-test or a server join, shows
  a plain screen -- "NO GAME FILES FOUND", and the exact path to copy the game into (UX0:DATA/BF1942/MODS/BF1942/) --
  then waits for START to quit, instead of booting the rig. The screen is drawn as solid quads through the engine's
  Screen2D with an 8x8 font embedded in the binary (tools/make_setup_font.py generates vita/game/setup_font.h; the
  font source is human-readable there and verifiable with --show), so it needs nothing from the card: this was the
  real "bundle the assets" need -- the hand-*.rgba/arms-*.rgba on the card turned out to be trailer-capture OUTPUTS
  (the scripted demo's take()/save_frame), not runtime inputs, so no card-side art has to ship; the font ships inside
  the eboot/VPK. Verified on-device both ways without touching the owner's read-only game files: a QA hook (the app
  shows the screen if ux0:data/bf1942/setup-preview exists, which no player would have) rendered it with the same
  empty-vfs path the real case uses -- the capture (out/sessions/captures/bf_play-185846-1.jpg) shows every line
  legible; then, with the trigger removed and the owner's files present, the app booted straight to the real menu
  (archives opened: 18821 files, menu ready: 17 maps, ~16.7 ms/frame), no setup screen, no rig. NOT yet seen: the
  real no-files path on a card that genuinely lacks the game (only the QA hook was exercised, to keep the owner's
  files in place); START-to-quit was not button-tested (simple code). The setup-preview QA hook is still in the
  build -- harmless (gated on a file no player has) and useful for re-checking the screen, but a candidate to drop
  before a public release if the user prefers no dev hooks shipped.
- 2026-12-30 The Vita on an INTERNET-MODE server, build of Dec 29 18:55 (logs and pictures
  out/sessions/net-vita/i1..i3, inet-pc-1.log, inet-dns.log; the owner's yes to restart their local server). The
  local official 1.61 dedicated server was set to game.serverInternet 1 (the LAN settings are kept in
  out/temp/ServerSettings.lan.con) and restarted; its log says "Setting up GameSpy and ASE for internet game". The
  Vita joined it twice over Wi-Fi: the server named Berlin Conquest 6.7 s after the request (LAN mode: 0.7 s), the
  level loaded, "in the game as player 0", spawn screen seen (i2-b.jpg), ping 4 to 97 ms, 0 to 1 of the server's
  packets missing, frames 33.2 to 33.9 ms. The PC test client shows the same shape: Challenge at 0.2 s, SetLevel
  at 6.4 s. The only host names the server asked for were master.gamespy.com, master.udpsoft.com and
  master2.udpsoft.com, at start, all of which no longer exist; none during a join. THIS CORRECTS the
  2026-12-29 entry above: an internet-mode server whose key backend is gone does not hold the level for ever, it
  waits about six seconds and lets the player in. No hosts-file change is needed for that, and the public servers'
  stall is NOT explained by it: its cause is open (the app gives up after 15 s; those attempts kept no packet
  list). One attempt (i1) stalled on the local server too, but that server had been started with its output
  redirected and had logged "Critial error (exiting): couldn't change console flags"; restarted with a console of
  its own it let the Vita in both times, also with i1's odd player name. NOT checked: a public server since this
  finding, a server whose key backend answers, another player on the server, a session over two minutes.
- 2026-12-30 ONE join of a public server from the PC test client (the owner's yes): NOT in. The server accepted the
  connection and sent its first messages; after our answer it sent nothing more, and our client closed after 15 s
  of silence ("the server fell silent"). Its status answers afterwards showed a fresh round: it had very likely
  restarted. The Vita's attempts of 2026-12-29 had met the same silence, so they may have done the same. NO
  further public attempts until the cause was reproduced off the public servers.
  Ruled out on the local official server (internet mode): the connection number (the client was given low and high
  ones and got in each time); two clients with the same key at once: the second is refused at once with the
  original's "key in use" reason, a refusal, not silence.
- 2026-12-30 Join order corrected to the original's, build of the engine at 02:27 (main.cpp's "build of" line still
  reads Dec 29 18:55: only the engine library was recompiled; out/sessions/vita.log shows net_session.cpp built).
  The original client says its connection type as soon as it has its connection (GameClient::connectToServer ->
  setConnectionType), before it asks for its player; ours asked for the player first and said the type only in the
  game. Now: ConnectionType 0, then CreatePlayer, in the first block (0 is what the recorded client says there).
  Engine tests ok. PC test client joined the local internet-mode server (ct1.log); the Vita joined it too
  (out/sessions/net-vita/i4.log): level named after 6.7 s, in the game as player 30, ping 4 to 13 ms, frames 33.2
  to 34.1 ms. No public server was tried.
  Read for this, no binaries run: the sources of an open-source community server patch. Nothing in it asks a client
  for anything our join does not send.

- 2026-12-31, the player's health, the bots' aim and sight, and what the screen says of a death (the user: killed "instantly multiple
  times, without any indication of who/where/what"; then "Still raise the health, bots hit too hard").
  The user's own battle (out/sessions/health/u1-play.log, u1-options.cfg): Stalingrad, 64 soldiers, bots' skill slider at
  the top (1.00), 39 health points; each death was 3 to 4 hits of 11.2 points inside a fraction of a second.
  Changed: the player has 100 health points off-line (the original's soldier 30; bots keep 39). Bots' aim as the original adds
  it up (the weapon's own spread whole, plus the skill term), sight in a cone to the level's own view distance (Stalingrad
  90 m, was all round to 120 m) and to 0.9 of the weapon's AI range, turning to heard shots and to hits. Kill lines as the
  original builds them, "killer [weapon] victim"; the player's own kill message filled in; the hit arrow 1 s, and held while dead.
  Engine tests ok. PC, three simulated battles each way, Stalingrad 180 s, 64 soldiers (out/sessions/health/ab-stal-*.txt):
  at skill 1.00 bots on foot hit with 37 to 66 % of their shots before and 33 to 52 % after; at 0.50 (the game's default)
  9 to 14 % before and 11 to 15 % after. So the corrected aim changes little that these battles can show; the slider does.
  On the Vita, Stalingrad, 64 soldiers, self-played (out/sessions/health/vita-h1.log, -h2, -h3): one hit took 100 to 83 (was
  39 to 28); frames 31 late of 5748, 64 of 5760, 51 of 6961 (the user's battle before: 16 of 3017); heap peak 97.7 of 174 MiB,
  graphics pool 66 of 165, VMEM 96 of 96 in use. With the test soldier held at 6 points to see deaths (self-test "weak 6"):
  "Julius Betschart [StG 44] Player" on the spawn page's lower left (captures/bf_play-002027-dead0.png) and, the page
  closed, as the original's own yellow line with the red arrow still pointing at the shooter (-deadlate.png); a death by a
  fall says "Player is no more" (000717). First try drew the original's line across the large spawn page's class list: now
  hidden while a large page is up. NOT seen: a death in a vehicle, a team kill of the player; the user has not played it yet.
  Seen and not looked into: bots' "killed a teammate" lines turn up several times a battle.

- 2026-12-31 What an official server does when its key backend does not answer, tested locally (the owner accepted
  the administrator prompts for one hosts-file line on this PC, pointing the backend's old name at this PC; a
  counter there never answers and keeps no contents). Local official 1.61 server in internet mode: at a join it
  asks its backend three times 2 s apart; unanswered, it names the level 6.4 s after the request and the player is
  in (PC test client: in the game at 7.1 s; the Vita over Wi-Fi: level named after 6.9 s, "in the game as player
  0", ping 4 to 21 ms, 0 packets missing, frames 33.1 to 33.7 ms). So the six-second wait IS that question timing
  out, and an official server lets a player in when its key backend never answers. NOT known: what a server does
  when the backend answers "no".
  A fault of mine on the way: a script for the hosts change left that file empty for a few minutes. It had held
  only Windows' default text and was restored from the copy beside it plus the one line.

- 2026-12-31 The official LINUX 1.61 server, run locally (out/sessions/net-linux/, net-vita/lx1.log). Files: EA's
  bf1942-update-1.61.tar.gz, fetched by the owner (MD5 7534f940c5e0db0bc0653a2b37076622, as its 2004 announcement gives),
  holds the server program itself (bf1942_lnxded.static, 6 Dec 2004, with symbols); its contentcrc32.con and init.con are
  the same as the Windows 1.61 server's, whose data it now uses (copied, names in lower case). The program needs 32-bit
  glibc and ncurses 5: Ubuntu 22.04's packages, checked against Ubuntu's index, unpacked into sdk-overlay/linux32 (nothing
  installed). It cannot run from D: itself ("Value too large for defined data type": a 32-bit stat on a Windows drive),
  so it runs on the Linux disk of a small Alpine environment of this project's own (WSL "BF1942-Vita", in
  D:/BF1942-Vita/wsl, server in /srv/bf1942; Ubuntu-TDU untouched). Scripts: out/temp/lx-install.sh, lx-run.sh, ji3.sh.
  Result: in internet mode it listens on 14567, 14690 and 23000, and the PC test client gets in just as on the Windows
  server: Challenge at 0.1 s, level named at 6.4 s, "in the game" at 7.1 s, 0 packets missing; the server was still
  running afterwards. So our join does NOT crash or silence the official Linux build either. What the public servers do
  differently lies in their own patched program or settings, not in EA's. NOT done: the Vita itself against this server
  (it listens inside the PC only), any community-patched program.

- 2026-12-31 A COMMUNITY-PATCHED Linux server, run locally and walled off. The file was fetched by the owner from
  the community's own forum thread and matched the sums given there. The wall: a small Linux environment of this
  project's own with no Windows drives, a user that cannot mount, and a rule that drops everything that user sends
  except over loopback (tried: no name lookup, no internet), so it cannot announce itself either.
  Joins from the PC test client, the server alive after each: as copied (32 players, Berlin): level named 0.33 s
  after the request (no key wait), in the game at 1.1 s; with 64 players and the content check off: in at 1.8 s;
  through a relay holding every packet 96 ms each way: level at 0.71 s, in; for 70 s: the round clock runs on, no
  restart when the first player comes; with event logging on: in; with connection numbers 0 to 62 held by idle
  connections: given 63, in the game as player 63.
- 2026-12-31 The public list, by the server browser's own questions (the owner's yes; status asked once of each
  address on the community master's page; kept: name, map, counts, version and platform, no player's name).
  51 of 62 answered: 38 Linux v1.61, 10 v1.612, three others.

## 2026-12-31, midday: first joins of public community servers (PC test client, then the Vita; no overclock)
- **Why the public servers went silent, found on the local servers.** Every public attempt of 2026-12-29/30 was made
  with a fault of the port's own in how it joined. On the local, walled servers the stock programs took it and a
  community-patched build did not; with the fault corrected that build lets the client in and runs on. So the
  earlier attempts very likely did stop those servers. The particulars are in the owner's full notes.
- **Public, corrected, PC test client** (one attempt each, the owner's yes): an empty server: level named after
  0.5 s, in the game, 24 s of updates, own goodbye, server answering afterwards. A server with 13 players: level
  named after 0.6 s, world there after 16 s, in the game with the others, server running on afterwards.
- **Public, the Vita itself** (build of Dec 31 00:17, the empty server, Midway coop): asked at 5.5 s, level named
  0.9 s later, level loaded by about 100 s, then 90 s on the server: spawn page up with the server's ticket counts
  falling (213/267 to 211/262) and its ships and soldiers on the map; 23 to 25 vehicles and about 30 soldiers of
  the server's shown, ping 105 to 117 ms, 0 of the server's packets missing, 0 blocks sent again. Frames late per
  10 s: 32, 31, 13, 7, 3, 14, 4, 20 of about 300, with hitches of 113 to 185 ms in the draw part.
  Not done: nobody pressed Done, so no spawn, no moving or shooting on a public server.
- **Seen and not explained.** The server with players began fresh rounds several times in the quarter of an hour
  after the PC client left, the later ones with nothing sent by us but status questions; so it restarts by itself
  that day, and whether the first was ours cannot be told.
- My faults: the first Vita attempt was closed by my script at 100 s, before the level was up, and its join file's
  second line was read as team, kit and name, so the Vita showed on that server under a piece of a date.

## 2026-12-31, afternoon: the Vita not let in by a public server; cause found locally and fixed; menu's old look gone
- **Seen (the user, and join.log):** the Vita asked a public server (Midway conquest, 1 player on), the level was
  named after 1.2 s, the load took 122 s, then "not let in after the load: the server fell silent" and the main
  menu. The server was back with a fresh round a few minutes later.
- **Looked into locally** (walled community-patched server with a battle on; PC test client made to wait like the
  Vita, `LOAD_SECS`/`LOAD_MODE` in pc/bf_join): that build does not take an answer that comes so late; EA's own
  Linux 1.61, same battle, same slow load, lets the client in after 116 s. The particulars are in the owner's full
  notes.
- **Fix:** the Vita sends the load's answer right after the level is named and loads while already connected
  (FIDELITY.md 5). **On the Vita, local server only:** through a relay on this PC to the same local server with its
  battle on: asked at 6.3 s, level named 0.7 s later, loaded by 96 s, "in the game as player 0, 0.0 s after the
  load", 130 s on the spawn page with the server's units shown, ping 8 to 13 ms, 2 of the server's packets
  missing; frames late per 10 s 11, 8, 8, 10, 8, 6, 1, 3 of about 300; heap peak 131.8 of 174 MiB, graphics pool
  160 of 165, VMEM 96 of 96. The server ran to its timer's end. Not done: the fixed build on any public server; a
  spawn.
- **Menu (the user: the original look pops up before the larger pages at the start and between pages).** Measured on
  the Vita: the original took about 3 s to bring its buttons in at the start and up to 801 ms between pages, and its
  own page was drawn meanwhile. Now the larger page as last shown stays (at the start the backdrop alone), nothing
  is pressed meanwhile, and the original is hurried through: 122 ms at the start, 17 ms between pages in the menu
  self-test's round through all pages (out/sessions/net-public/menu-fix-deploy.txt). Not seen by an eye: only the log.
- **Afterwards, by status questions only (the Vita was NOT sent):** both public servers visited that day were seen
  starting afresh over and over with no players shown, also with nothing of ours running or connected. One more PC
  test client join (the owner's yes) was let in and the server fell silent 42 s later, in that same cycle.
  Whether our visits set either off cannot be told from outside.
- **Tried locally, the cycling NOT reproduced** (walled community-patched server, co-op Midway, status every 12 s):
  PC client joins, 30 s, leaves with its goodbye: the battle runs on for 4 minutes, no restart. Client killed
  without goodbye: counted for about 40 s more, then dropped, battle runs on. Status questions every 10 to 12 s for
  minutes: no effect.
- **Decision:** no contact of any kind with either of those servers. Unknown: why both cycle, and whether our
  visits started it.

## 2026-12-31, evening: the fighting online (local server with its bots; PC test client, then the Vita by its log)
- **What it is:** health, wounds with their direction, deaths, the kill list, the score board and the weapons' rounds
  come from the server; shots are shown and heard; the reload is asked of the server when the magazine is empty
  (docs/formats/network.md "The fighting"; FIDELITY.md 5 and 13). Server: the walled local community-patched one,
  Berlin co-op, about 60 of its own bots fighting. No public server was contacted.
- **PC test client, by its printed values** (out/sessions/net-combat/c1 - c7; no picture is drawn there): the DP's
  47 rounds counted down one a shot by the server, three magazines in a row with the reload asked by itself (c7);
  four wounds took the health 100, 77, 60, 27, 10 % and the fifth killed, with the killer's name and weapon as the
  death line; in again after the spawn screen's Done; 146 kill list lines in 260 s; score board with the server's
  names, points, kills and deaths; the other soldiers' weapons heard by kind. 62,894 soldier updates read to their
  exact length.
- **Found on the way:** the server does not reload an empty weapon by itself (100 s empty with the trigger held or
  pulled again; full 3.6 s after the reload key). Before the fix the weapon stayed dead after its first magazine.
- **On the Vita, seen in pictures, nobody at the buttons** (out/sessions/net-vita/v4, v5, v7: logs and 50 pictures;
  a test player that presses Done, walks to the nearest enemy, aims and fires, switched on by a sixth word "robot"
  in join.txt; through the relay on this PC; no overclock, 444/222/222/166). Asked at 6 s, in the game at 55 to
  59 s. Seen: the DP firing with its flash and the HUD's count going down (34, then 0 with the magazines 2, 1, 0),
  the reload with the hand off the weapon; health 84 after a wound with the red mark on the side it came from;
  the death: the own body on the ground, "Markus Kaiser [K 98] VitaPort" as the kill message, TIME TO SPAWN
  counting 20 to 4, the mark of the last wound held; in again with 100, 47 rounds and 2 magazines, mark and
  message gone; the kill list with the server's names and the game's weapon words ("[T34-85]", "[Bazooka]", "killed
  a teammate"); the server's soldiers and a T-34 in the street.
- **Frames, measured without pictures being taken** (v6, v7, 180 s each in the battle): every 10 s average 33.14 to
  33.29 ms, worst frame 43 to 52 ms, 1 frame of about 300 late in most spans (v7: 19 of 5,400, 0.35 %). Not CPU-,
  GPU-, RAM-, VMEM- or bandwidth-bound. Cores 33 to 61 / 9 to 13 / 2 to 5 / 14 to 18 %. Sound 0.37 to 1.27 ms a
  frame: over the 1 ms target while many weapons fire. Engine heap 97 of 174 MiB at the battle's start, graphics
  pool 85 of 164, VMEM 96 of 96. Ping 4 to 29 ms; 1 of the server's packets missing in 200 s.
- **The 180 ms frames of the first run were the test's own:** each picture the bridge takes holds the game for five
  frames of 110 to 190 ms (the new log line for every frame over 80 ms shows them in fives at the pictures' times
  and no file read in them). Spans without a picture have none.
- **Three faults found on the Vita and fixed:** (1) The soldiers and kits of players already in the battle at the
  join come in CreatePlayer alone; unread, a fifth of all updates went unread and those soldiers stood still until
  their next life. Now 249 of 127,000 unread on the Vita (v7), 72 and 212 of 55,000 and 75,000 on the PC. (2) The
  wound's mark stayed on for the whole next life after a death (v4, picture 11); it is taken down when its time is
  up (PC: on for 1 s a wound, held while dead, gone at the spawn; Vita v5, pictures 30 to 35). (3) The health
  showed the last wound's count while dead; it is 0 now (v7's log; no picture of that).
- **Still not seen on the Vita:** a human at the buttons (every run was the test player); the player's own shots
  wounding an enemy (it killed nobody); the score board page; the sounds by ear. 64 of the server's soldiers had no
  stand-in free at the end of v7 (26 shown): the Vita showed 16 a side then (32 since the next entry).
- **A test trap:** the bridge does not send a file again whose content it has sent before (it answers "recover,
  complete"), so a join.txt with the same words never reached the Vita and the game opened its menu (v2, v3).
  out/temp/vf.sh writes a changing second line.
- (The build on the Vita: see the next entry.)

## 2027-01-01, night: 32 stand-ins a side, nearest first; the first public server played on from the Vita
- **Why:** the online game showed 16 of the server's soldiers a side (half the offline "Soldiers" setting), first come
  first served; that was my cap, never measured (the owner asked, 2026-12-31). Now 32 a side whatever the setting,
  and when more are alive than stand-ins the nearest to the eye are shown: twice a second a waiting soldier takes a
  free stand-in or that of one of its side 15 m or more farther off (FIDELITY.md 13).
- **PC test client, local bot battle:** with 4 a side 8 shown, 52 waiting, 22 changes of place, the farthest shown
  never more than 15 m beyond the nearest waiting (p3); with 32 a side 56 shown, none waiting (p4).
- **On the Vita, local bot battle, no pictures during the measurement** (v8, 210 s; no overclock): 33 to 60 of the
  server's soldiers and 3 to 7 vehicles shown, none waiting. Every 10 s average 33.17 to 33.30 ms, worst frame 46.5
  to 54.8 ms, 30 of about 6,300 frames late (0.5 %): not CPU-, GPU-, RAM-, VMEM- or bandwidth-bound; against 16 a
  side (v7) unchanged. Main core 53 to 85 % (v7: 33 to 61 %), the others 13 to 15 / 4 to 7 / 17 to 22 %; up to
  2,290 draws and 293,000 triangles, posing up to 2.7 ms. Sound 0.87 to 1.71 ms a frame, over the 1 ms target.
  Engine heap 99.0 of 174 MiB at the battle's start (v7: 97.1), graphics pool 85 of 164, VMEM 96 of 96.
- **A public server, with the owner's word ("start doing actual online testing")**: a co-op server running its own
  bots (Linux v1.61, no people on, no password, content check off), chosen so that nobody's game could be
  disturbed. Status asked before, during and after: steady before; after each visit the battle went on, and after
  the first the round ran to its end and the next map (Kharkov) came up by itself.
  - **PC test client** (Stalingrad co-op): level named after 0.6 s, in the game, in the battle 7 s
    later, 70 s: walked, fired 15 rounds counted by the server, 25 kill list lines, ping 123 ms, 0 packets
    missing, 9 of the server's updates not read. It walked into something that took 3 % of health five times a
    second with a wound message of strength 0 each time (55 of them): what, not found.
  - **The Vita itself** (its log and 10 pictures; Kharkov co-op; the test player; final build, first log line
    "build of Dec 31 2026 23:52:14"; the one on the Vita now): asked at 5.5 s, level named 1.0 s later, in the game at 56 s, 295 s in the battle,
    alive, health 100 then 94, 81 kill list lines with that server's names, 10 to 14 vehicles and 24 to 29 soldiers
    shown, none waiting. Ping 117 to 147 ms, 0 of the server's packets missing, 0 blocks sent again. Every 10 s
    average 33.10 to 33.23 ms, worst frame 41 to 53 ms, 1 frame of about 302 late in nearly every span (the
    pictures' own five long frames aside). Seen in the pictures: Kharkov's ground and trees, the HUD, that server's
    tickets and kill list. It found no enemy in sight, so it fired nothing there. 1,925 of 114,000 updates not
    read, 1,851 of them vehicles whose part lists the engine does not have (only Berlin's four are written).
  - The server kept "numplayers 1" while the Vita was on and went back to 0 within a minute of the app being
    closed; one name row stays in its status answer after a visit (as on the local servers).
- **A second server refused us cleanly:** it closed the line at once with reason 17 "wrong password"; nothing
  further was tried there; its status went on unchanged.
- **Not done, and why:** no server with people on it. The test player aims by itself, which against people would
  be cheating, so it is for bot-only servers; a battle with people needs the owner at the buttons.

## 2027-01-01, 00:34 to 01:47: a public server with people on it, PC test client (the owner's yes), four visits
- **The server:** a Windows server, v1.61, conquest, 3 to 23 people on. The client only walked: no aim, no firing.
  Status asked before and after each visit; the logs keep no other player's name.
- **Visit 1:** level named at 0.28 s, in the game. The client asked for its team and, one frame after the server's
  answer, for its place; the server closed the line with a reason number the original's table does not have. The
  server ran on untouched.
- **Visit 2:** asked for nothing, 30 s on the spawn screen: not closed. So joining and waiting is accepted.
- **Visit 3:** team asked, the place ten seconds later: taken. In the battle at 18.6 s, 22 s there walking, left
  with the original's leave message. FIRST TIME IN A BATTLE ON A SERVER WITH PEOPLE.
- **What came of it:** a person with the original cannot ask for team and place in one frame, so the game now holds
  the place request two seconds after a change of team (FIDELITY.md 13); checked on the local server (answer at
  2.54 s, asked at 4.57 s, in the battle).
- **Visit 4, with the two-second wait:** in the battle at 7.63 s, 35 s there walking, 10 kill list lines, 0 packets
  missing, left with the original's leave message. No refusal (one case).
- **NOT explained, and the reason to stop:** each of the two visits that reached the battle was followed by the
  server starting a fresh round (25 s after one, 3 min 20 s after the other), and it then did so again and again;
  it also did so with nobody of ours on. That our client did it is NOT proven and NOT ruled out: an emptying
  server, its own tools or a vote would look alike from outside. Not reproduced here: the local stock Windows
  server kept its round after the same visit and a second join.
- **Decision:** no visit of any kind to that server, and none to any server with people on it, until the cause is
  found off the public servers or a server's owners agree to a test. The bot-only co-op server showed nothing of
  the kind after three visits.
- **On the Vita now:** build of Jan 1 2027 01:37:58 (the two-second wait, the refusal reasons named). Seen in the
  local bot battle (v9.log, 3 pictures): in the game at 57 s, alive, fired and reloaded by the server's count,
  33.2 to 33.3 ms a frame with 1 or 2 of 300 late before the pictures.

## 2027-01-01, 02:00 to 02:55: release 1.0 housekeeping: lists that scroll, Multiplay's pages, bug reports
The owner: "The menu scroll items (map select, etc) aren't really functional. Under the multiplay tab, work up the
server browser and what not, but have an overlay that says this feature still in progress. Lastly, we need some sort
of bug reporting." No overclock. Evidence: out/sessions/release-1.0/.
- **Lists.** Cause found: Instant Battle's map list went back to the chosen map every frame, so its arrows did
  nothing once that map was out of the window; and no page could be dragged. Now: a drag scrolls (maps, server
  lists, long option pages), a touch that does not drag presses on lifting, the arrows work, and the d-pad reaches
  rows out of sight. PC (menu_shot, ib-drag.txt): drag, both arrows, a tap and the d-pad each moved the list as
  meant. **On the Vita** (hands-off round "lists", a made finger): the list moved from Battle of Britain..Berlin to
  Battle of the Bulge..El Alamein under a 120-pixel drag (vita-lists-0.png, -1.png). Not yet done by a person's finger.
- **Multiplay.** The tab opens. Internet and Local pages with the original's columns and words, REFRESH / UPDATE,
  JOIN greyed out, Create Game and Rent Server greyed out, and the band "THIS FEATURE IS STILL IN PROGRESS".
  **On the Vita** against this project's local walled test server (through relays on this PC; no public server
  was asked anything): Internet listed the one address of servers.txt with its answer, Local found the same server
  by its own Wi-Fi broadcast: "BfServer, 0 / 64, COOP, BERLIN" (vita-lists-2.png, -3.png; vl3 log). The ping
  shown (100 to 217 ms through two relays) is counted in whole frames and was not compared with a known delay.
  Found on the way: the 1.61 Linux server run without a public address listens only for broadcasts on 23000, not
  on 22000 as the notes had for the original's Local page; the Vita asks both.
  A fault of the test, not of the game: in the first run the two relays heard each other and passed about
  1.5 million packets round between Windows and WSL for 230 s (none left this PC); the set-up now listens on
  22000 only (5 packets each way in the last run).
- **Bug reports.** Pause menu row "Save a bug report": **on the Vita** in a battle (hands-off round "report",
  Omaha Beach) it kept report_03.log and report_03.jpg, the picture right side up and of the battle, and said so on
  the screen (vita-report_03.jpg, vita-report-2.png). That frame took 1748 ms: [bandwidth-bound: the card's writing;
  not CPU-, GPU-, RAM- or VMEM-bound]; the other 996 frames of the 30 s were in time, 32.8 to 33.0 ms on average.
  The notice after a bad session: **on the Vita** with a planted failing log, the menu opened on "THE LAST SESSION
  ENDED WITH AN ERROR ... report_04.log" with OK (vita-notice.jpg). tools/collect-reports.sh fetches the pictures too.
  report_03 and report_04 on the card are these tests' own, not real faults.
- Memory at the menu: engine heap 5.2 MiB, graphics pool 36 of 164 MiB, VMEM 19 of 96 MiB. Menu 17 ms a picture.
- **On the Vita now:** version 1.0, build of Jan 1 2027 02:46:26.
- Reports (the owner, 03:00): "Players send the files themselves for now." No address was given, so the pages and
  the README still say "the port's maintainer" (REPORT_TO in vita/game/app.h is empty).

## 2027-01-01, 03:00 to 03:10: the bubble: "Battlefield 1942" with the game's own art
The owner: "Rename the bubble to Battlefield 1942 and populate it with some game art." Evidence: out/sessions/release-1.0/.
- **Pictures** (tools/bubble_art.py, standard library only, into out/bubble; 8-bit PNGs with a palette):
  icon0 128x128: the installer's picture with the game's name (Setup.bmp, disc 1), whole, black above and below;
  startup 280x158: that installer picture; bg0 840x500: the loading picture "western" (the landing craft);
  pic0 960x544: the main menu's backdrop. Nothing drawn by us; scaled, cut and reduced to 256 colours.
  The owner named each at 03:11 to 03:14 ("This should be the bg0", "the icon0 and the startup", "pic0"); the
  icon was first laid across the menu's backdrop and was changed to the picture alone, bg.png renamed bg0.png.
- **Package:** title "Battlefield 1942" in param.sfo, the four pictures and template.xml in the .vpk (listed).
- **On the Vita:** installed; the shell lists the title as "Battlefield 1942" and the home screen shows the bubble
  with that name and the icon (vita-after-install.jpg, 03:15, the icon as the owner named it). The game starts from it (menu ready at 5.1 s).
- **The bubble's page, on the Vita (03:21, vita-bubble-page.jpg):** the landing craft behind, the installer's
  picture on the gate with Start over its lower part (Start covers "1942" there; that is where the Vita puts it).
  It took a fresh install: the two installs over the title already there (03:05, 03:15) left the plain page and
  the shell's copy (ur0:appmeta/BFVG00001) with the icon only. After the owner deleted the bubble and the
  package was installed again (03:20), that copy holds icon0, pic0 and livearea/contents (bg0, startup,
  template), the bubble came back in its old place, and the game started from it (menu ready at 5.1 s).
  So: **an install over a title that was first installed without a page does not give it one.**
- **03:25 to 03:30, the gate picture moved up** (the owner: "Move the startup picture up so 1942 shows above
  Start"): 28 of its 170 rows are off the top of the gate, and below the picture's end the gate shows its own
  last rows turned over (coat and ground). **On the Vita** (vita-bubble-page.jpg, 03:30): "1942" and its two
  lines end just above Start; the soldier's hat is cut at the brim. This time the install over the title was
  enough: the shell's copy of startup.png was the new file, byte for byte, and the page showed it.
- Not caught: pic0 on the screen (a picture one second after the start already shows the game's own first frame,
  the same backdrop between black bars; pic0 is that backdrop filling the screen).
- The package now carries pictures from the game; the program still holds no game data.

## 2027-01-01, 03:40 to 03:50: a git repository, the first run without game files, the release folder
The owner: "Yes" (to the first-run check and the release folder). "Also, set up a git repository."
- **Repository** at the project's root, branch main. Tracked: the engine (upstream/), pc/, vita/, tools/, release/,
  the notes, external/SOURCES.txt and the two vitaGL files this port changes (external/vitaGL-changes). Not
  tracked (.gitignore): the owner's game files and disc images, everything under out/ (builds, logs, the bubble's
  pictures), the test servers, the WSL disk, sdk-overlay, the third-party sources themselves. 4 MiB in all;
  searched for keys, key sums and personal paths before the first commit: none. No remote; nothing published.
- **First run, on the Vita** (vita-firstrun.jpg): with the app's own preview file on the card the game shows "NO
  GAME FILES FOUND ... UX0:DATA/BF1942/MODS/BF1942/" in the built-in font, 2.8 s after the start. The file was
  taken away again and the menu came as before (5.1 s). The preview takes the path an empty card takes, but a
  card really without ux0:data/bf1942 was not tried (the owner's files were not moved).
- **Release folder** out/release-1.0 (tools/make-release.sh; copies only): the package as installed, README.txt
  for players (release/README.txt), LICENSE.txt, SOURCE-OFFER.md, THIRD-PARTY.txt, SHA256.txt. **Not ready to
  give out:** SOURCE-OFFER.md has no address for the source yet, and the reports have no address to go to.
  The README says what was not tried: other game versions than 1.6, a console without the DMR and CapUnlocker
  plugins (the test console has both), a PS TV.
- GitHub's command-line tool (the owner: "Install gh so I can sign in"): gh 2.108.0 from GitHub's own release,
  checked against the release's checksum list, unpacked to sdk-overlay/gh with its settings there
  (GH_CONFIG_DIR); the owner signed in. Commits carry the account's name and GitHub's no-reply address.

## 2027-01-01, 04:05 to 04:20: these notes made fit to be public
The owner: "Can you provide a sterilized verified.md?" (before the source goes anywhere public).
- This file is now the public copy: the entries of 2026-12-29 to 2027-01-01 about other people's servers were
  written again without the servers' names and addresses, addresses on the owner's network, and the particulars of
  faults seen in other people's server programs. What was tried, what was measured, what is not explained and the
  decisions taken are still told. Every other entry is word for word as before.
- The full notes are in private/VERIFIED-full.md on the owner's PC, which the repository does not track.
- tools/public_notes.py check refuses a public file that names one of those servers or carries a network address.
- The same done for the rest of the source (the owner: "Yes, clean those five files and rebuild"):
  upstream/docs/formats/network.md written again where it named servers; three comments (net_session.cpp,
  net_ghosts.cpp, vita/game/main.cpp) reworded; in the engine test the recorded first payload's server name
  replaced by one as long (10 of its 67 bytes) and the made-up master list's address by one from the range kept
  for examples. PC build exit 0, "engine tests ok". tools/public_notes.py check, now over every tracked file: clean.
  The Vita package was NOT rebuilt: its source changed in one comment only, so the program is the same.

## 2027-01-01, 04:25 to 04:35: the source published
The owner, asked "private for now, or public?": "Public".
- https://github.com/edhogan1224/bf1942-vita, public, branch main. Before the push: tools/public_notes.py check
  clean over every tracked file; no game data, key, token or address of the owner's in it (searched).
- Added for it: README.md, LICENSE at the top (the engine's, AGPL 3.0), the address in SOURCE-OFFER.md, and
  SOURCE-COMMIT.txt in the release folder (tools/make-release.sh).
- The package in out/release-1.0 is the build of Jan 1 2027 02:46; the source has since changed in comments and
  notes only. The package itself is NOT published anywhere.

## 2027-01-01, 04:40 to 04:55: release 1.0 no longer reads join.txt
The owner: "Remove the join.txt join path for 1.0".
- The reading of ux0:data/bf1942/join.txt (and the writing of it for a rejoin) is compiled only into test builds
  (BF_JOIN_FILE; tools/build.ps1 -Step vita -JoinFile), which say "TEST BUILD" in the first lines of their log. A
  plain build has no way into a server's battle: Multiplay's JOIN is closed, and nothing else sets the address.
  tools/make-release.sh refuses a program that holds the file's name.
- Vita build exit 0 (no overclock in the run). The program holds neither "join.txt" nor "TEST BUILD".
- **On the Vita** (vita-nojoin.jpg, vita-nojoin.log in out/sessions/release-1.0): with a join.txt on the card naming
  an address where nothing is, the build of Jan 1 2027 04:31:31 went to the menu as always: no JOIN line in the
  log, "menu ready" at 5.3 s, the file still on the card afterwards, untouched (then taken away). Menu memory as
  before: engine heap 5.2 of 174 MiB, graphics pool 36 of 164, VMEM 19 of 96.
- NOT done: a battle on this build (the change is before the menu); a test build made with the switch. The server
  tests' scripts in out/temp need a -JoinFile build from now on.

## 2027-01-01, 05:00 to 14:10: the players' install steps tried on the Vita, from nothing
The owner: "Yes" (to trying the install as a player would do it). Evidence: out/sessions/release-1.0/vita-player-*.
- **How:** a test build whose data folder is ux0:data/bf1942t (BF_TEST_DATA, tools/build.ps1 -Step vita -DataDir;
  its log says "TEST BUILD" and tools/make-release.sh refuses it), otherwise the same source as 1.0. The owner's
  ux0:data/bf1942 was not touched. No overclock.
- **No data folder at all:** the setup screen, 2.8 s after the start; the game made its own folders (decks, reports,
  shaders) and did not stop. This is the real path, not the preview file.
- **The files:** Mods/bf1942 and Mods/XPack1 whole, 130 files, 1,230 MiB, every name in the case it has in the
  owner's copy (Archives/Bf1942/Levels, menu_001.rfa beside Menu.rfa), nothing renamed or left out. One small file
  was refused once by the bridge ("denied by file policy") and went over on the next try; why is not known.
- **With them in place:** 18,821 files found, as in the owner's own folder; menu ready at 5.0 s, 17 maps; CUSTOM GAME
  lists "BF1942" and "BF1942: The Road To Rome", both 1.6.
- **Omaha Beach**, 64 soldiers, 40 s, seen in a picture: the first battle on the card, 84 s to load, 39 s of it the
  renderer compiling 43 shaders (kept on the card from then on). Played to the end. Its frame times do not count:
  my test line asked for 60 a second, not the 30 lock.
- **Anzio (The Road to Rome)**, 64 soldiers, 20 s at the 30 lock: 73 s to load, 45 shaders from the card, none
  compiled; played to the end, 16 of 584 frames late, worst 192 ms in the first ten seconds, in the drawing
  (cause not looked into; the run is too short to judge frame times by). Heap peak 110 of 174 MiB, graphics pool
  113 of 164, VMEM 93 of 96. By its log only: the picture came too late and shows the home screen.
- release/README.txt: load times and letter case added; its steps stood as written.
- **NOT tried:** files copied from a real PC installation (these were unpacked from the owner's disc images by this
  project's tools), a copy made by hand with VitaShell, Secret Weapons laid out this way, choosing the expansion
  in the menu on this folder, a console without DMR and CapUnlocker.

## 2027-01-01, 14:05 to 14:30: the licence texts, and reports to the GitHub Issues page
The owner: "Ignore the artwork for now. Add the license texts. Use the issues page."
- release/licenses/: the licence or notice of every library in the program (THIRD-PARTY.txt is the list), copied into
  the release folder and into the package (licenses/), which may be passed on by itself. Checked in the source for
  what vitaGL brings with it: its 6x10 font (from the Linux kernel, GPL 2 only) is for a debug build and its data is
  not in our program; its preprocessor is GPL 3, which the engine's AGPL 3 allows. Not a lawyer's opinion.
- Reports: github.com/edhogan1224/bf1942-vita/issues in the menu's notice, the report files, the reports' README and
  release/README.txt. They say the page is public, and that a crash's system file (a copy of the game's memory) is
  to be kept and not posted.
- Vita build exit 0; the package holds the nine texts and no test settings. NOT yet run on the Vita (in use by another
  project): the notice's new lines have not been seen on the screen.

## 2027-01-01, 14:25 to 16:35: the release package seen starting on the Vita
- **The package of out/release-1.0** (build of Jan 1 2027 14:13:05), started by the owner from its bubble with their own
  files: after a planted failing log the menu opens with the notice, its five lines inside the box, the Issues address
  whole (the owner's photo). Log: 18,821 files, menu ready at 7.4 s, 17 maps, 16.7 ms a picture, sound 0.131 ms a
  block. The reports' README and the report's last lines carry the new wording. The planted reports were removed.
- Before that my own launches over the bridge (14:28, 16:16) did not open it, and no picture could be taken: the
  console showed a system screen over everything. No crash file came of it. Opened by hand it started at once; what
  the screen was is not known.
- **Anzio again on the players' layout** (test build, 30 s): played to the end, 65 of 856 frames late, worst 91 ms;
  another program was using the console in that hour, so this is no measurement. Still no picture of it.
- NOT done: a battle on this package; a play-through by a person.

## 2027-01-01, 16:45: version 1.0 published
The owner: "Keep the artwork and put the vpk on GitHub".
- https://github.com/edhogan1224/bf1942-vita/releases/tag/v1.0, the tag at commit 2acf678, the source the package was
  built from. Files: the package (the build of 14:13:05, as on the owner's Vita), README.txt, SHA256.txt,
  SOURCE-OFFER.md, SOURCE-COMMIT.txt, LICENSE.txt. Downloaded again without an account: the same bytes.
- Before it: the package and the uncompressed program searched for the owner's CD key, account, paths and addresses,
  and for other people's servers: none. The bubble's pictures are made from the game's art, by the owner's decision.
- Published BEFORE a play-through by a person; the release page says what was not tested.

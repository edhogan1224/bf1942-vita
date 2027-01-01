# How close to the original
Goal (user, 2026-12-16): the actual game, as close as reasonably possible. This lists what is the game's own and what is
not yet. Source: upstream README, docs/roadmap/debt.md and the "shortcut:" comments in its code, read 2026-12-16, not checked
against the original by us. The original program itself cannot be used: it is a closed Windows program for PC processors, so
its engine is replaced by OpenBF1942-Plus, which reads the original data.

## The game's own, from the user's discs (version 1.6)
Maps, terrain, models, textures, lightmaps, animations, sounds, weapon and vehicle scripts, effects, HUD pictures, font,
texts, bot path maps and the levels' AI strategies. Menus, spawn screen, scoreboard, weapon bar, loading and result pages, run
from the original's own menu files; bot names from the levels' scripts; points from its ScoreManager. Single player (since 2026-12-16): the campaign's 16 battles in the
game's order with its own briefings, orders and results; the levels' own single-player scripts; numbers of soldiers, tickets, difficulty
steps, bots' aim, grades of victory and the campaign score as in the original program (upstream/docs/formats/campaign.md). Rules upstream read from the original server: capture and ticket
rates, respawn waves, friendly fire, weapon spread, vehicle respawn times, gravity.
Object scripts (since 2026-12-28): every file under objects/ in the original's order (whole paths, sorted), and a second
ObjectTemplate.create of an existing name is refused as in the original, so the first definition stands. Before, the last one won:
61 retail templates (kit parts, heads and hands two armies share, a few effects and seats) now come from the other army's folder.
Checked by numbers only (engine tests, 150 s battles on Berlin and Wake); not looked at on the Vita.

## Missing
1. The end-of-campaign music; menu films and music (a still picture instead); the "Default" buttons and
   rebinding; the video page changes nothing; the reload part of the battle display. The pause menu is ours.
   (Kits are picked up and left since 2026-12-23, the player only. Changing team while alive since 2026-12-23:
   it costs the soldier's life on "Done".)
2. Tank tracks move since 2026-12-23 (PC by numbers only; the Vita shader variants are compiled into the build but
   have never run on the device, where a failed variant leaves the tracks standing). Ours, not the original's: the
   original adds engine speed x a script ratio per drawn frame, so its pace changes with the frame rate; here the
   texture runs with the ground under each track (speed and turning, each side by itself), by how much texture a
   metre of that track's mesh carries (Sherman 2.03, Tiger 1.97, Panzer IV 3.68), capped at 0.45 of the texture a
   frame. Animated objects: the only skinned level objects are the flag cloths, which have no collision data in
   the game either, so nothing is missing there.
3. Since 2026-12-23, PC only, none of it seen on the Vita (rules in out/re/world_rules_spec.md):
   - Outside the combat area: after 10 s the soldier or the vehicle loses 5 points a second, with the original's
     warning text. The area is the map's rectangle less the ground painted "outside" (material 7; a third of Kursk,
     99% of Berlin's square). The player only: what the original does with bots is unknown.
   - Collision damage by the original's formula and the game's material tables: vehicle against vehicle, vehicle
     against soldier (nothing under 8 m/s; a jeep at 10 m/s does 40 points), with the kill to the driver.
     Since 2026-12-29: a kit part's "Damping" scales the height a fall or a blow counts (the rocket pack's is 0, so
     its wearer's landing never counts the height); a fall into water deep enough to swim is a landing on the
     table's water, the angle squared (from 30 m: 26 m/s on entry).
     Material 99, on since 2026-12-29: the original's handlers (soldier, vehicle, any object) destroy what touches
     a face of that material; the material table has no entry for it. In the game's models (46 base-game, 275
     faces, out/sessions/material99-faces.txt) 251 are level faces looking up that span a building's footprint,
     wound as the floors are: 0.3 to 0.45 m under the real floor of a building one can enter (suburbhouse_4: 0.84
     and 1.28), and the only floor inside a sealed one (the _closed houses, the solid parts of Omaha's concrete,
     bunkers, the heaps of the ruins; Secret Weapons' _death wrecks). Some houses also carry it inside their walls,
     3 to 5 cm behind the outer side (italianhouse08, Kbely's hangar posts). Read as: what gets inside a shell, a
     wall or under a floor is destroyed.
     The original's test gives what a moving object meets first, so these faces are never met from outside. Ours:
     a soldier's touch counts when nothing fixed stands within 1 m in front of the face where he touched it; a
     vehicle's when its hull has been in the face for half a second (a ram at 6 m/s is 20 cm inside a wall for one
     step of 1/30 s and is pushed out again). A jammed vehicle passing through what holds it (ours: driven back the way it
     came for 0.7 s without moving, it passes through objects for 4 m or 2.5 s; made for hulls caught inside hollow
     models, which the winding below explains, so it may no longer be needed) is set back to where it began if it
     meets such a face. Measured: 0 deaths by it in 150 s battles on 19 maps (15 of
     the base game, cassino, husky, Essen, Kbely). What it showed on the way, both ours and both fixed:
     - Stuck bots were put on the next point of their way at the terrain's height. On Omaha the way leads over the
       tops of the concrete, 2 m above the terrain hidden inside it: they stood inside the block. Now the place is
       looked for (Physics::footing): a fixed surface with a soldier's height free, not inside a sealed part.
     - Vehicles went through every wall, roof and heap of rubble from outside and were held from inside: the game's
       files wind their collision faces clockwise seen from outside (all 36 000 m2 of open level faces measured),
       and the physics library's moving bodies meet a triangle only from the counter-clockwise side. Static
       objects are now wound the other way round (OLD_WINDING=1 for comparing). Time bots were held up driving,
       before and after, in 150 s: Berlin 87 of 264 s and 63 of 199, Omaha 107 of 518 and 116 of 496, Kursk 80 of
       557 and 89 of 562, Wake 127 of 1092 and 99 of 1061, El Alamein 64 of 919 and 44 of 1215. Not changed, and
       not checked: the decks of ships and the fixed guns (their own triangle lists).
   - Fall damage by the original's formula (speed over 8 m/s, squared, times the squared height lost since the last
     footing): 5 m costs 3.6 points, 7 m 18, 8 m and more kills a 30-point soldier. Bots too. The ground's material
     is the terrain's also when landing on an object. Since 2026-12-29 the height counts from the highest point
     since the last footing, as the original's (a soldier thrown up by a blast falls from where the throw ended).
   - Trees collide with the collision mesh in their own file (trunks; 6 kinds on Bocage, 14 on Guadalcanal).
     shortcut: one mesh for all (the original may give large vehicles a second one).
   - Submarines dive: the pitch input moves the depth asked for (2 m a second, to 50 m), the floats lift less
     until the boat is that deep. Below 40 m the hull takes 5 points a second; below periscope depth the air runs
     down (about 110 s) and then the crew takes 1 point a second. Their centre of mass is the model's origin (the
     Gato lay 13.5 degrees by the bow). Left: the vertical water drag is a placeholder, other ships' floats keep
     full lift at any depth, the depth instruments' scale on the HUD is unknown, no periscope view, bots never dive.
5. Multiplayer: since 2026-12-28 the port joins a 1.61 server as a client and shows its vehicles, flags, tickets
   and the own soldier (PC only, local server only; what is missing is listed in `docs/formats/network.md`
   "The client's game"). The Vita joins too, in test builds only (a file on the card names the server; release 1.0 does not read it: the owner, 2027-01-01, "Remove the join.txt join path for 1.0"); since 2027-01-01 Multiplay opens and its Internet and Local pages list servers, but JOIN there is closed in release 1.0 and a band on the page says "THIS FEATURE IS STILL IN PROGRESS": the owner's words. Closed because a public server reset after each visit of ours and the cause is not found. Not the original's: the Internet list is the addresses of ux0:data/bf1942/servers.txt, each asked what it plays, because the master server's list cannot be read yet (its packing is not written) and the Vita build has no TCP or name lookup; no filters, no sorting by the headings, no favourites, no Add Server box, no player and rules lists for the chosen server; Create Game and Rent Server are greyed out. The Local page asks by broadcast on ports 22000 and 23000: which of the two the original's client uses is not settled, see network.md): local servers since 2026-12-30, a public community server's spawn page 2026-12-31, and in the battle on a public co-op server 2027-01-01 (VERIFIED.md). shortcut, ours, measured: the load's answer goes to the server at once, not after the load as the original's does, because the Vita takes about two minutes over a level and a community-patched server build with a battle on does not take an answer that comes so late; so the Vita counts as connected while it still loads. The fighting came 2026-12-31 (PC test client on the local server; Vita: see VERIFIED.md): health, wounds with their direction mark, deaths with the kill message, the kill list, the score board and the weapons' rounds are the server's; shots are shown and heard. Still missing online: grenades, rockets and shells to see, recoil, the marks where the player's own rounds strike, other soldiers' stances and their aim up and down, entering vehicles, chat, a map change without a restart, the server browser. With it Raid on Agheila (Secret Weapons) and the base game's maps without a single-player script.
6. Secret Weapons (rules in out/re/secret_weapons_spec.md; since 2026-12-23, PC only, nothing seen on the Vita):
   - The Wasserfall is flown: firing puts the player into the rocket at the ramp (100 m/s along it), the launcher's
     seat stays theirs, the exit key (dead for the first second) or the rocket's own shot ends the flight, and
     destroyed or left the player is back at the launcher alive; destroyed under them, the view stays 15 m behind
     the wreck for 5 s. Fuel is the engine's heat (about 20 s). Ours: each launcher keeps one rocket in reserve
     (the original creates it at the shot); it passes through its launcher for half a second; the fuel rate assumes
     60 engine updates a second. Left out: the rocket shown on the ramp, the rocket's own camera and field of view
     (the aircraft chase view is used), bots at the launcher (they do not fire it).
   - The elite kits' knives: the main trigger throws (5 knives, leaving the hand 0.43 s after the press), the
     second trigger stabs (one blow a press, landing 0.3 s later, reach 3.3 m). Since 2026-12-29: after the last
     knife the soldier takes the kit's first weapon that has rounds (changeWeaponWhenNoAmmo: the rifle, 0.43 s
     after the press), and the empty knife cannot be taken in hand until it has rounds again (cantSelectWhenNoAmmo).
     Ours: the next-weapon step passes over a weapon that cannot be taken. Left out: the original's other conditions
     for the change (an animation state flag, a flag of the weapon in hand). Bots neither throw nor stab.
   - The transport plane as a spawn point: by the game's own data it is never offered (no Secret Weapons level
     gives the C-47's spawn group a team), so nothing is missing. Essen's parachute spawn (group 101) is offered.
     Spawn points on a manned submarine are switched off (disableSpawnPointsOnEnter).
   - Objective mode: the engine plays it on the Secret Weapons maps (Essen: the Allied counter runs down with the
     900 s clock, the Axis one with the three silos' damage). The original offers it only on the multiplayer
     Create Game screen, which is greyed out here; with multiplayer it comes back. No map icons for the targets.
   - Their fixed guns: 215 of 218 entry points on the 16 expansion maps can be reached and manned
     (out/sessions/guns-xpacks.log); one each on Kbely Airfield, Mimoyecques and Telemark has no place to stand.
   Both expansions: films and music, the small picture before their maps in the list.

## Guessed values, to replace by the original's
1. Vehicle handling: boat forces; on land the height of the centre of mass and the grip of different grounds (the rest of
   driving on land follows the original program since 2026-12-17). Aircraft follow the original's rules since 2026-12-22
   (out/re/flight_spec.md, read from the Mac client: wing lift and its fade with height, the self-levelling flaps' feedback,
   control-surface motion, propeller thrust and its fall-off with speed, per-axis drag and box inertia); still ours there:
   the drag and inertia box is all the aircraft's parts at rest (the original takes its main geometry's), which property
   switches an aircraft to simple drag is unread, the landing gear reads the engine's spooled throttle for its
   setGearDown/UpEngineInput, and the order of the original's physics nodes within a tick is unread (ours: one pass).
   The player's throttle is held, as the original's controls (release W and the engine winds down over ~5 s).
   Open there: bot pilots' rules (take-off line, limits on bank and dive, stall guard) are ours, the original's pilots
   are unread. (The B-17's left turn was the test rig's: it dropped the plane on its belly. In battles it stands on its
   wheels and steers both ways. The "Jetpack" aircraft template is a leftover no map uses.)
   Rocket pack and kits on the ground (Secret Weapons, since 2026-12-23; rules in out/re/soldier_kit_spec.md): the
   kit's ActiveKitPart follows the original's update (its Damping 0 in falls since 2026-12-29; push 72 m/s2 every other tick of 1/30 s while the jump key is
   held, heat 2.25 a second of pushing, cooling 0.07 a second, no push at heat 1, under 5 m of headroom, or climbing,
   crouching, swimming, lying; passive 7.7 m/s2 after a push; no free fall or parachute while worn); flame while it
   pushes, idle effect otherwise; heat on the original's Recover bar (mode 3). Kits: the pick-up key (G) within 1.1 m,
   2 s apart, not while firing; the kit worn is left at the feet for 30 s; a dead soldier's kit lies 30 s; a
   spawner's kit comes back SpawnDelay after the old one is gone for good.
   Still ours: on the Vita the use button (Triangle, or its touch prompt) takes a kit when no vehicle is in reach; only
   the player takes and leaves kits (bots' kits vanish with them; the original's bots do not pick kits up or use the
   pack either); a kit taken is full again (the original keeps its rounds); one lying model per kind of kit; the flame
   sits 1.25 m up the back, not on the backpack bone; the pack's sound (script patch 0 pushing, 1 idle) is unheard;
   the Recover bar's picture for the pack is unseen.
   Soldiers in the air (since 2026-12-23): velocity is kept, gravity 14.73, drag (drag / mass) x area x |v| x v with the
   template's drag 1 and mass 100, 0.75 x the walking velocity as steering, jump 6 m/s x the ground normal; free fall
   from 8 m/s more than 10 m up, steered by setParachuteSpeed (30 m/s2) along the view; the parachute (key 9, or
   jump on the Vita) only in free fall, drag 24, pushed along the body. guessed: the area, taken as 1 m2 (the
   soldier's collision model has no file to measure): free fall 37 m/s, parachute 7.6 m/s, a full pack burn 41 m.
   Bots keep their old parachute rule (spawned under one); the original's open theirs when more than 5 m up.
2. Soldier speeds (run 5, walk 2.5 m/s), crouch and prone speeds, ladder and swimming speeds: the original keeps them
   in program data the decompilation does not show, and no script sets them. (The jump and fall damage are the original's since 2026-12-23.)
3. Bots: piloting, and of their senses the angle of sight (45 degrees to each side; the original's three angles by depth are
   unread), the pause before the first shot (0.7 s), how readily they turn to a heard shot or a hit (always, for 2 s, sounds at
   most every 5 s) and that they turn at once. Read from the original and in since 2026-12-30 (campaign.md): sight only along
   their view and to the level's own view distance, no knowledge of who hit them, hearing by the weapons' sound radii,
   infantry's firing range, and the aim (corrected that day: the best bots shot four times tighter than the original's).
   Pilots still see all round. They get stuck in places.
   They never pick up kits or use the rocket pack: the original's AI has no code for either. In free fall they open the
   parachute (since 2026-12-23).
   Ours since 2026-12-18 (the original's is unread): a soldier holding an area walks to another place in it every 15 to 35 s; a driver with
   no flag to take drives to the area the strategic AI orders; from inside a building the route map shows as solid (bunker spawn
   points) the way out is felt out a step at a time; under 8 m in 20 s of walking counts as stuck (not while its route is
   still being planned, since 2026-12-21).
4. Weapon switch time, recoil and sway animation. Animation speeds, the order shot - bolt - aim and the cross-fades follow the game's
   table since 2026-12-17; idle animations and camera shake per state are not played.
5. Getting in: since 2026-12-21 by the game's EntryPoints (setEntryRadius, on the hull and on seats), the entry's seat.
   Since 2026-12-23 as the original's search: an entry whose seat is taken is passed over and the nearest free one
   wins; there is no "other free seat". Still guessed: entries on turrets stay where the turret rests; vehicles whose entries
   are added elsewhere (Chi-Ha, T-34-85, the trainer aircraft) use 4 m from the hull. Getting out is the original's exit location.
6. Look: two readings in the sea's settings (Wake's "shallowColor" taken for the "color" of the others; one number given for a
   colour taken for all three channels); sea tint on the small map (upstream's own; the levels' real map picture is not used yet);
   how far the sky takes the haze; size of the ground's fine texture (one repeat per 4 m); whether a scope counts for detail (here it
   does); soldiers' surrounding light; vehicles switch parts' detail but not the whole model; trees do not sway; hard-edged leaves
   instead of soft ones near by; no reflections on paint and glass; no moving shadows under soldiers and vehicles; no lens flares.
   Since 2026-12-17 from the original program: light on the ground and on objects, the baked shadow laid over what stands in it,
   soft wire, nets and glass, the slow change from trees to pictures.
7. Sound: no pitch change by speed (Doppler); the spread of a sound's random pitch is our reading; voices by loudness, not priority.

8. Menus: how list boxes and +/- boxes read their settings, the pointer (drawn by us: a cross), zoom steps
   of the small map, colours of the spawn-point circles.
9. Spawning: the first spawn is immediate; "Done" must be pressed. Zooming does not move the weapon.
10. Points (2026-12-28, from the original's ScoreManager and ControlPoint): taking a flag gives every living team mate in its
    radius the script's "attack" points (2); "capture" (10) and "defence" (5) are Capture the Flag's. Still ours: the
    original needs the flag's minimum number of attackers, unread here; a team kill's -2 is always given.
    A destroyed vehicle blasts (2026-12-28, the original's Armor::status and GameServer::handleExplosion): at once,
    explosionDamage x (explosionRadius - distance) / radius x the table's modifier for explosionMaterial (defaults
    10 points, 15 m), owned by whoever hit it in the last 2 s; the next vehicle it destroys blasts too. guessed:
    modifier 1 where the template names no material.
    Every blast, a shell's or a wreck's (2026-12-29, GameServer::handleExplosionOnObject and checkForHitOnSoldier):
    - Cover: a soldier takes the share of the blast that reaches him: lines to 3 points of a lying soldier, 9 of a
      crouching or standing one, over 3, 9 and 18. So a standing soldier in the open takes half of what a crouching
      or lying one takes, and one behind a wall nothing. guessed: where the points are (the original's tables are
      program data the decompilation lacks; ours: across the body at three heights). What stands in the way is
      whatever stops a look here; the original's own filter is unread.
    - The height counts yModOnExplosion times in the distance (tank shells: twice).
    - The push: for one step of 1/30 s an acceleration of the blast's force (forceOnExplosion, explosionForce; 150
      unset) x the victim's explosionForceMod / radius, at most its explosionForceMax. A soldier (75, at most 600)
      only within half the radius, by his share, a tenth in water, and mostly upwards: next to a wreck or a tank
      shell a crouching soldier who lives is thrown up at up to 20 m/s and dies of the fall, a standing one at
      about 12 m/s; weapons that set a small force lift far less (0.5 m/s measured for a force of 1 at 4 m radius;
      the hand weapons set 1, the bazookas 2, grenades 10). Vehicles are pushed and turned (measured in battles
      next to a wreck: a Katyusha truck 9.4 m/s, a T-34-85 8 m/s, a landing craft 6.6 m/s).
      Left out: a crew in open seats, the soldier's falling animation. The step of 1/30 s is the original's
      simulation rate as far as read (its stored value was not found).
11. Campaign: the score below which the war is lost early (-4) and the highest score (30) are guessed; the original has one of each
    per mission, unread. A side that can no longer spawn loses tickets only at the normal rate. In instant battles and the campaign
    the side cannot be changed during the battle (not checked against the original).

12. Bots with no way on foot (2026-12-28, ours; the original's is unread): one ordered to ground it cannot walk to
    (across the sea: Battle of Britain) waits where it is and takes a free aircraft up to 400 m away, instead of
    walking at the shore.

13. Online fighting (2026-12-31; the server decides every hit, so these are about what is shown, not who wins):
    - The reload is asked of the server by itself once the magazine is empty. The server does not reload an empty
      weapon (measured); whether the original client asks by itself is unread.
    - The player's own shots show from the trigger's pull and on while the server reports the soldier firing, with
      0.35 s allowed for the server's word (ours). No recoil, and no round flies here: no dust, sparks or blood
      where it strikes.
    - Other soldiers' shots come at their weapon's rate of fire while the server reports them firing (the server
      tells that a soldier fires, not each round), level along where they face. They show their kit's main weapon
      or pistol only; a knife, grenade or tool in the server's soldier's hand shows the main weapon.
    - A soldier's hit points are read as 0 - 30 (5 bits), retail bf1942's value; a mod with another value would be
      misread.
    - The hit mark's sides (sectors 1 - 3 taken as the right) are unverified.
    - After a change of team the spawn request waits two seconds from the server's answer (ours; the original
      sends the team when it is picked on the spawn screen and the place when that is picked, a person's pace
      apart). Why: one public server closed the line on a request in the same frame (VERIFIED.md 2027-01-01).
      Two seconds is not measured; whether that server minds the pace at all is not proven.
    - Of the server's soldiers 32 a side are shown (a full 64-player server), measured on the Vita 2027-01-01:
      frame times as with 16 a side, the main core up to 85 %. On larger servers the 32 nearest of each side are
      shown and the farther ones are not drawn (the original draws all the server sends); not measured above 32.
    - Vehicles move only where the engine has their part list (Berlin's four kinds); others stand where they
      were made. On a public Kharkov battle 1,851 of 114,000 updates were such vehicles'.

## Our own changes for the Vita (each needs a measurement and the user's knowledge)
- Sea and haze follow the original since 2026-12-17 (upstream/docs/formats/water.md). Two differences: the sea is drawn in one step
  instead of two with the same sum; the picture starts 0.5 m before the eye, 0.1 m as in the original only at the water's surface.
- Skinned normals fixed to bones (0.46 degrees off on average). Controls mapped to the Vita's sticks and buttons.
- For the small screen, 2026-12-17: health, ammunition and vehicle panels 1.3 to 1.6 times larger and in the corners, health also as a
  number, no F keys on the radio buttons; touch works menus, radio, map, weapon bar and the crew's seats only.
- In vehicles the camera follows behind and looks where the seat's gun points; the original sits at the seat's own inside camera.
- At the user's wish, 2026-12-30 ("The player needs way more health", and after the bots' aim and sight were corrected: "Still raise
  the health, bots hit too hard"): the player has 100 health points where the original's soldier has 30 (3.3 times; the bots keep
  39). Not on a server, which keeps the health itself. Medic packs and supply depots heal the same points a second as before.
- At the user's wish, 2026-12-30 (killed "without any indication of who/where/what"): the red arrow of a wound shows for 1 s (the
  original's file: 0.2 s) and stays on the fatal one while the player lies dead; the original's local kill message is repeated on
  the large spawn page, which covers the original's own text. Guessed there: the brackets of the kill line "killer [weapon] victim"
  (the program's literals are unread), and that a crew's kill names its vehicle.
- At the user's wish, 2026-12-17: soldiers have 1.3 times the original's health (39 instead of 30 points); no red flash over the
  screen when hit, only the red arrow (never fainter than half); haze and the distances at which things lose detail are up to twice the
  original's, drawn in towards the original's own while a scene takes too long; changes of detail dissolve within 0.4 s (the original switches at once).
- Dark colours are raised a little (as a gamma of about 1.3; the original leaves that to a slider in its options, which we lack).
- Tracer rounds: every round the weapon's script marks (setTracerTemplate) is drawn as a plain streak, yellow since 2026-12-29 (the user's wish; it was red);
  the original draws its own tracer effect, which is unread.
- Grenades, 2026-12-17: the game's own model is seen flying; the streak behind it and the bar for the strength of the throw
  are ours. A quick tap drops it at the feet, holding the trigger about 1.1 s throws it as far as it goes.
- Tanks lose less speed in turns (turning resistance 0.8 instead of the original's 1.5, the load averaged over the tracks), and the
  stick has a 25 degree wide lane straight ahead: made for a keyboard, the original's way stopped a tank on a thumb stick.
- Bots: routes keep away from walls, remember bad places and differ from bot to bot; one that stays stuck for 15 s out of the player's
  sight is put on the next point of its way (where a soldier can stand there, since 2026-12-29: see material 99). Wrecks go after 10 s (the original's default; which script line changes it is unread, and they do not fade over the last 2 s as the original's do). Reloading starts by itself (the original's default is off).
- Wounds: the arrows and the crosshair's hit marks are the original's; how long the marks last (0.5 s) and a flinch (0.4 s) is ours.
- The made-up village is a test rig, not part of the game.
- Vehicles wedged in a hollow model (a watchtower's foot) pass out of it when driven back the way they came (at most 4 m).
- Battles start with 200 % of the original's soldiers (28 to 40; its own setting goes from 50 to 400), at the user's wish.
- For speed, 2026-12-16 (measurements in VERIFIED.md): only the 32 loudest sounds are mixed, down to 16 in a din; soldiers standing idle are
  checked every 2nd physics step; physics runs 30 steps a second as the original's (the player 60); parked, untouched vehicles rest, moving parts included, until driven, hit or pushed; the
  test against passing through thin walls runs only above 5 m/s and never for ships; a vehicle counts as at rest below 0.2 m/s;
  soldiers do not push what weighs over 3 t.
- For speed, 2026-12-24 (64 soldiers; measurements in VERIFIED.md): the physics step runs on other cores while the picture is
  drawn, so the picture shows soldiers and vehicles where they were one step (33 ms) earlier than before; where the player looks is
  not delayed, and the simulation's results are the same. Soldiers standing in the same place (a wave on one spawn point, which the
  original allows) pass through each other and move apart at 1.5 m/s instead of pushing each other: untangling them cost 50 times a
  usual step. A soldier's body, head and kit are posed once together. A bot on a ship waits where it stands until its route over
  the decks is worked out on another core (under a second), instead of the battle stopping for it.
- For speed, 2026-12-24, second round: a wave of reinforcements comes in six soldiers a step, the rest in the next steps (a wave of 30
  within 0.17 s; the original puts it in at once). A bot asks whether a route leads to a fixed gun once for the gun and the 8 m square
  it stands in, one such search a step. Soldiers beyond 40 m are posed 15 times a second, not 30. Sounds nobody can hear are looked at
  every 0.14 s only, also those waiting for their trigger. Vehicles of one kind share one collision shape.
- For speed, 2026-12-24, third round (PC only so far): in a picture that owes two physics steps the bots' bodies take them as one move
  (the player's every step; the original steps everything each time). A map's own menu pictures stand before the game's.
- Not our changes but the original's own rules, followed since 2026-12-16: models get simpler at the distances in its files,
  small parts vanish (mostly at 100 m), buildings show their outside model from 70 m, trees turn into its flat pictures at 50 m.

## Additions that are not the original's (the owner asked for them)
- Aim down sights (2026-12-18): on when ux0:data/bf1942/sights.txt is there (delete the file for the original's zoom). The original only shifts the weapon a few cm (soldierZoomPosition) and keeps the crosshair. Guessed: 0.15 s to the eye; eye 18 cm behind a long gun's rear sight, 40 cm behind a pistol's; sights found as the highest points of the mesh's rear half and front quarter. Damage, spread and zoomFov are the original's.
- Larger textures (2026-12-18): on when ux0:data/bf1942/hd is there. Redrawn by ScureHD, so they differ from the original's look, not only in sharpness.
  2026-12-21: both now have a switch in the pause menu (kept in ux0:data/bf1942/port.cfg). Sights for 14 weapons;
  Type 99 keeps the original's zoom (its magazine fills the view; the model's front post is not offset like the rear);
  2026-12-21 later: Panzerschreck through its own sight frames (left of the tube), eye 30 cm behind; MP 18 eye 8 cm
  behind its rear sight (at 18 and 30 cm the soldier's arm filled the lower half), so 15 weapons;
  StG 44's rear sight placed by hand from its model (tools/sights.py FIXED). Pack now: ground detail texture for all
  21 maps, buildings, vehicles, hand weapons; no repainted ground tiles (the owner's choice).
- Far building levels (2026-12-21): the game's own .sm files have lightmap coordinates only on the nearest level (all
  0 on the others). The Vita renderer now lights those levels like unbaked objects instead of sampling lightmap
  texel 0,0 (which made distant houses black). How the original lights its far levels is not measured: guessed.
- Textures the game's own files name but never shipped (2026-12-21): texture/sherW2_f (a Sherman wheel shader, in the
  base game and both expansions), texture/wsdaater01 (Essen's water layer 1; a misspelling of water01, which every
  other map's file spells right) and "texture/" (no file name: some aimeshes and some visible meshes such as an Essen
  building part and Flakpanzer parts). None is in any archive of the owner's discs. Drawn as a white texture times the
  material's own diffuse colour and light, which is what Direct3D's fixed function gives a stage with no texture (it falls
  back to the diffuse colour, per Microsoft's D3DTEXTURESTAGESTATETYPE page). Not compared with the original on screen:
  how Refractor binds a texture it cannot find is not measured. The water's first layer drops out (white times layer 2).
- Vita menu pages (on the Vita since 2026-12-21): the front end is shown again at 960x544 with larger buttons
  and face-button control (upstream/engine/big_menu.*, big_front.*). Every word, value, picture and action is the
  original page's own: each large control clicks the original control under it. Adapted: layout (rows, not the
  original's panels side by side; long pages scroll), one 18 px font for buttons, Multiplay's Create Game and
  Rent Server greyed out (its Internet and Local pages: "Missing", item 5), Visit Web Page greyed out, key bindings and the player name shown but not edited here, lists shown whole
  instead of through the original's scroll arrows. Parts the original's script locks (its DisableNode) still show
  as normal controls that do nothing.
- Menu DisableNode: upstream let input through when its condition was false; the game's own uses only make sense the
  other way (Campaign difficulty editable for a new campaign, NewCampaignFlag; Music on/off except while
  InhibitMenuBehavior is 3 or 4), so it now answers while the condition holds. Before, both were locked.
- Vita pages around a battle (PC only so far; upstream/engine/big_battle.*): briefing/loading, result, campaign ending,
  spawn screen, scoreboard, larger, from the original pages' own words, pictures and buttons. Adapted: the briefing and
  objectives are set again in 14 px type (wrapped anew); the briefing map shows the original's 360 x 360 window of its
  picture; the loading bar is drawn as a khaki bar, not the original's bar picture; the spawn screen's map moves right
  (map_left 410 instead of 336) to leave room for the classes; on the spawn screen the class follows the d-pad and
  Cross (or a second touch) on the chosen class or spawn point deploys; each spawn point on the map is a 44 px touch target the d-pad also reaches; Right/Left step spawn points from a class row; L/R change side.
- Spawn screen while dead: it reopens by itself when it was shut without DONE/CLOSE, or when a wave and more pass
  without placing the player (ours, a safety net: the original's own screen cannot be shut while dead except by its
  buttons, as far as known). Circle on it means CLOSE.
- Barbed wire (the Obstacle template type) stops soldiers and not vehicles: from the game's own path maps (tank maps
  open, infantry maps blocked), not from a read rule of the original's physics. Vehicles pass through its model.
- Bot driving: sharp turns from standing at up to 0.8 throttle (ours; the original's bot driving is unread).
- Still stuck: jeeps in the cramped parts of the bases (lockers, tables, beds by the spawn buildings) and Berlin's
  rubble; the back-out / re-plan / put-on-the-way handling covers them.
- Bullets, shells and sight pass barbed wire: the user's choice (2026-12-22). The original puts it in collision group
  c_CGProjectiles, so its bullets most likely stopped there.
- Bot routes (ours; the original's bot steering is unread): 0.4 m clearance on straightened legs; corner waypoints
  passed only with a clear way on; the level's infantry map filled at gaps beside its blocked cells from low objects'
  collision (walls only, nothing that can be stood on, nothing over 2.6 m); low obstacles jumped; bots on a ship walk
  to its landing craft; ship spawn points below the deck surface put on the deck.
- Ships (anything over 20 m that is not an aircraft): soldiers, shots and sight meet the ship's own collision mesh (the
  original's: open decks, rooms, bulwarks); boats, other vehicles, the shore and other ships meet 8 m convex columns
  (ours: with the detailed mesh boats jammed at the hull twice as long). Moving turrets' collision stays where it is
  at rest (as the armour).
- Bots on a ship (ours; the original's bot ship rules are unread): a walk grid from the ship's mesh (0.5 m cells,
  0.45 m steps, 1.7 m headroom, 0.32 m from walls), routes round parked aircraft, to a goal on board or to the side
  over open sea, then over it; ladders join the floors at their foot and top (2 s a metre of climb).
- Fixed guns (2026-12-22): MG nests, AA guns, Flak 38s, coastal guns and the radar towers' AA guns load as vehicles
  that never move, from their own templates (seat, entry radius, weapon, turn and lift limits, hit points). Ours:
  entry measured from the soldier's nearest point, feet to head (from the feet an MG nest's 1.1 m round its gun-height
  entry could not be met); numeric setInputTo values read as c_PIYaw 0 ... c_PIMouseLookY 5 (order assumed); bots with
  nothing to shoot walk to a free gun within 40 m that their route map reaches, leave after 30 s with no target and
  get out where they got in (the player at the template's exit). Vehicles and soldiers meet guns by collision only.
- Ladders built into ships (parts in c_CGLadders) climb as the level's do, carried with the ship. Ours, for all ladders:
  a soldier climbing up keeps on up through the last 1.5 m whichever way it faces (it slipped back down past the
  ladder's middle); 2.5 m/s and the reach stay guesses.
- Lists under a finger (2027-01-01, the owner: "the menu scroll items (map select, etc) aren't really functional"):
  on the Vita pages a finger dragged up or down over a list or a long page scrolls it, and what it touched is pressed
  only if it lifts without having dragged. The original scrolls with its arrows and the mouse wheel only. The arrows
  are still there and now work (the map list used to jump back to the chosen map every frame).
- Bug reports (2027-01-01, the owner asked for them): the pause menu's row "Save a bug report" keeps the log so far
  and a picture of the screen in ux0:data/bf1942/reports (report_NN.log and .jpg; twenty in all with the crash
  reports). After a session that crashed or logged a failure the menu says once that a report was kept and where.
  Nothing is sent by the game. Saving stops the battle for about 1.7 s (measured once, Omaha Beach).
- The bubble (2027-01-01, the owner asked for it): named "Battlefield 1942"; its icon, start picture, page
  background and starting picture are made from the game's own pictures (the installer's Setup.bmp, the menu's
  backdrop, a loading picture) by tools/bubble_art.py. Which picture goes where is the owner's choice; the icon is the installer's
  picture whole, with black above and below it to make it square. Seen on the Vita 2027-01-01 (VERIFIED.md).

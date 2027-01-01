BATTLEFIELD 1942 FOR PS VITA - VERSION 1.0
==========================================

This is a port of Battlefield 1942 to the PS Vita. It is a new engine (OpenBF1942-Plus) that plays the
game's own files. THE GAME IS NOT INCLUDED: you need your own copy of Battlefield 1942.

What is in 1.0
--------------
- Single player: the campaign and Instant Battle, against bots, on the game's own maps.
- The game's own menus, enlarged for the Vita. Menus, the weapon bar and seat changes work by touch;
  moving, looking and shooting are on the sticks and buttons (pause the battle with Start and choose
  "Buttons and touch" for the list).
- Multiplay: the Internet and Local pages can list servers, but joining is NOT open in this version.
- Not there: menu films and music, changing the buttons, the video options (they change nothing).

What you need
-------------
- A PS Vita that runs homebrew (HENkaku / Enso), with VitaShell. (A PS TV has not been tried.)
- The shader compiler file libshacccg.suprx in ur0:data/ (most homebrew that draws in 3D needs it).
- Your own Battlefield 1942, installed on a PC. Tested with version 1.6 (the World War II Anthology
  discs). Other versions are not tested.
- About 1 GB free on the memory card for the game's files (1.7 GB with both expansions).

The console this was made and tested on also runs the plugins DMR (more memory for the game) and
CapUnlocker (a fourth processor core). Without them the game has NOT been tested: it may be slower or
run out of memory on large maps.

Installing
----------
1. Copy Battlefield1942-Vita-1.0.vpk to the Vita and install it with VitaShell. VitaShell warns that
   the package asks for extended permissions; the port needs them.
2. On the PC, open the folder Battlefield 1942 is installed in. Inside it is a folder "Mods", and in that
   a folder "bf1942" holding:
       Archives\        (the .rfa files, with more under Archives\bf1942 and Archives\bf1942\levels)
       init.con
       lexiconAll.dat
       contentCrc32.con
3. Copy those into this folder on the Vita (make the folders if they are not there):
       ux0:data/bf1942/Mods/bf1942/
   so that, for example, ux0:data/bf1942/Mods/bf1942/Archives/menu.rfa exists.
   Capital or small letters in the folder and file names do not matter. The Settings folder, movies and
   music are not needed (Settings does no harm if it is copied too).
4. Optional, the expansions: copy Mods\XPack1 (The Road to Rome) and Mods\XPack2 (Secret Weapons of WWII)
   the same way to ux0:data/bf1942/Mods/XPack1/ and ux0:data/bf1942/Mods/XPack2/. They appear under
   CUSTOM GAME in the menu.
5. Start "Battlefield 1942" from its bubble. If the files are not found, the game says so and names the
   folder. The very first battle takes about a minute and a half to load, later ones about a minute: the
   game prepares its graphics once and keeps them on the card.

If you installed an earlier test build: delete its bubble first, then install this one. Your settings and
campaign in ux0:data/bf1942 are kept.

Reporting a problem
-------------------
- If the game closes by itself or reports an error, it keeps a report. The menu tells you at the next
  start.
- You can make a report yourself: pause the battle (Start) and choose "Save a bug report". That keeps the
  game's log and a picture of the screen. The battle stops for a second or two while it is written.
- Reports are in ux0:data/bf1942/reports (report_NN.log, report_NN.jpg, and README.txt). Copy them
  off the Vita and open an issue at
      https://github.com/edhogan1224/bf1942-vita/issues
  with a line on what you were doing, and attach the .log and the .jpg. You need a free GitHub account.
  That page is public: anyone can read what you post there.
- For a crash the report also names a file in ux0:data (psp2core-...). Keep it, but do not post it: it is a
  copy of the game's memory. Say that you have it.
- Nothing is sent by the game itself. A report holds the maps played, frame times and memory figures.
  No CD key and no game files.

Licence and source
------------------
The port's program is free software under the GNU Affero General Public License, version 3
(LICENSE.txt). The written offer of its source is in SOURCE-OFFER.md; the other free software built
into it, with its licences, is in the folder licenses (start with THIRD-PARTY.txt). The package holds the
same texts.

Battlefield 1942 is the property of its owners. This port is not made, supported or approved by them.

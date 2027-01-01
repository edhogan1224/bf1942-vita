# Battlefield 1942 for PS Vita

A port of Battlefield 1942 to the PlayStation Vita. It is a new program built on the open-source engine
OpenBF1942-Plus, and it plays the files of **your own copy** of the game.

**No game files are in this repository or in the releases.** Battlefield 1942 is the property of its owners; this
port is not made, supported or approved by them.

## For players

Installing, what is needed, and how to report a problem: [release/README.txt](release/README.txt).

Version 1.0 plays the campaign and Instant Battle against bots, with the game's own menus enlarged for the Vita's
screen. Multiplay lists servers; joining one is not open yet.

## What is here

| Folder | What |
|---|---|
| `upstream/` | The engine: OpenBF1942-Plus at the commit named in `external/SOURCES.txt`, with this port's changes |
| `vita/` | The Vita program |
| `pc/` | Test tools that run the same engine on a PC |
| `tools/` | Build, deploy, bug-report collection, release folder |
| `external/` | The commits of the third-party sources used, and the two vitaGL files this port changes |
| `release/` | The players' instructions |

- [VERIFIED.md](VERIFIED.md): what has been seen working on a Vita, with measurements, and what has not.
- [FIDELITY.md](FIDELITY.md): where the port still differs from the original game.
- [AGENTS.md](AGENTS.md): the rules this project is worked under.

## Building

The build runs on Windows with WSL and VitaSDK, through `tools/build.ps1 -Step deps|pc|vita`. The scripts name the
author's own folders (`D:/BF1942-Vita`, a WSL distribution with VitaSDK in `/opt/vitasdk`), so they need those
paths changed to build elsewhere. `tools/build-deps.sh` builds the third-party libraries from `external/`; the
commits this port used are in `external/SOURCES.txt`.

## Licence

GNU Affero General Public License, version 3 ([LICENSE](LICENSE)), as the engine it is built on. The written offer
of source that goes with every release is [SOURCE-OFFER.md](SOURCE-OFFER.md). The third-party libraries keep their
own licences.

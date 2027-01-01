# BF1942 Vita port: project instructions

Goal: PS Vita port of Battlefield 1942 using OpenBF1942-Plus (AGPL-3.0) as the engine.
First milestone: one map, free camera, on the Vita, with measured frame times and memory.

## What the port must be (user, 2026-12-16, in their words)
"I dont want an amalgamation or an approximation of 1942, I want the actual game, as close as reasonably possible, on the vita."
- The game's own maps, models, textures, sounds, scripts, menus and rules, from the user's discs. The made-up level is a
  test rig only: never offer it as the product, never fill a gap with invented content.
- Where the engine guesses (upstream's "shortcut:" comments), find the original's value and use it; list what is
  still guessed in FIDELITY.md. Lower quality or a changed rule for speed only when measured, and told to the user.

## Location and storage (user, 2026-12-16: same rules as the earlier Vita projects)
- Project root is D:/BF1942-Vita. Engine source is upstream/. All source, temp files, caches, logs,
  captures and builds stay here: scratch in out/temp, logs/evidence in out/sessions.
  Set TEMP, TMP, TMPDIR to out/temp and PYTHONDONTWRITEBYTECODE=1. Never use C: for project files.
- User, 2026-12-18: "There should be absolutely zero Claude or project related files on the C: drive." Never open a
  download link in the browser pane (it saves its own copy under C:/Users/.../Claude-Data: a 5.9 GB one happened);
  fetch with curl straight into D:. Long command output goes to out/sessions, not to the terminal.
- Owned checkout + build budget: 3 GiB, excluding user game inputs.
- Keep at least 8 GiB free on D: and 6 GiB on C: before any build. No large link under 5 GiB on C:.

## Other projects
- D:/NFSU2-Vita/PS2Recomp has priority: never modify, interrupt or overlap its builds.
- D:/NFS3-Vita and D:/TDU-Vita are separate projects: read only, never modify.
- Toolchains are read-only: D:/NFSU2-NativeVita/toolchain, D:/TDU-Vita/vitasdk, and /opt/vitasdk in
  WSL distro Ubuntu-TDU (its D:/WSL disk also belongs to the TDU project; write nothing into it).
  No package or SDK installs without the user's yes. Extra libraries go in sdk-overlay/ only.

## Controls (user, 2026-12-17, in their words)
- "I want menus to be navigable by touch, and the inventory select and crew actions to be navigable by touch. So far, the
  standard FPS physical controls are fine for the actual movement, shooting, etc." So no looking, stance or reloading by touch.

## Build discipline
- Run tools/preflight.ps1 before any build or game run. One job at a time across all projects,
  at most two compile jobs and one linker. Long output goes to a log in out/sessions.
- Build only through tools/build.ps1.

## Game inputs
- Files come from a copy the user legally owns; read-only. Never acquire game files externally.
  If files look pirated or cracked, stop and tell the user.

## Targets (user's port brief, 2026-12-16)
- 30 FPS locked (user's choice), 33.3 ms per frame. Delta time everywhere.
  Floor (user, 2026-12-17): "a solid 25+ with good frame timing would be the absolute lower limit". The 60 Hz screen shows only 30 or 20
  evenly, so keep the 30 lock and judge by how many frames are late, not by the average alone.
- 381 MiB RAM (DMR), 112 MiB VMEM; report peaks in every build summary.
- 500/222 MHz default; overclocking is the user's own step, adds heat, say so each time.
- Four cores via CapUnlocker; report per-core load. Audio under 1 ms per frame.
- vitaGL first (the engine is OpenGL); native sceGxm only where measurements require it.
- Performance/error log lines carry [CPU-bound], [GPU-bound], [VMEM-bound], [RAM-bound] or
  [bandwidth-bound], what is not bound, and the specific cause.
- Deliberate lowp/mediump/highp; NEON measured before and after. Toksvig filter: not applicable now
  (no normal or specular maps in this renderer).
- Nothing is "working" until seen on the Vita. Keep VERIFIED.md current.

## Learned on the user's Vita (from the TDU project)
- Call sceKernelPowerTick every frame and in loading loops, or unattended apps freeze at ~13.5 s.
- A path may have at most 10 names after ux0: (measured here). Keep the game folder shallow.
- Threads must pin themselves from inside; equal-priority busy threads are not time-sliced.

## Authorization
- The brief authorizes deploying this project's builds through the bridge, screenshots and reading
  logs. Vita system/taiHEN config, plugins and clocks are the user's own steps.
- No publishing or uploads. Tell the user in one line when another model/effort suits the next stage.

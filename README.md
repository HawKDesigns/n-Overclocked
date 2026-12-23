# N(#)+ Overclocked: N+ Recomp (Xbox 360 XBLA → Windows 11)

A static recompilation of **N+** for Xbox Live Arcade (title `5841085C`, `default.xex` v0.0.1.4)
built on the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), with a native
[Plume](https://github.com/renderbag/plume) renderer (Direct3D 12 or Vulkan).

No game files are included. You supply your own XBLA package and level packs.

## Playing

1. Download **NPlusLauncher.exe** from the
   [latest release](https://github.com/HawKDesigns/n-Overclocked/releases/latest) and run it.
2. Under **Your files**, choose your N+ XBLA zip (the one holding `5841085C\000D0000\<package>`), and add
   the level pack zips if you have them.
3. Press **Build**. The launcher downloads the source of its release, offers to install Microsoft's free
   **C++ Build Tools** with Clang if they are missing (Windows asks for permission), and compiles the game
   on your PC. The first build takes roughly 20–60 minutes; later builds are incremental.
4. Pick your graphics settings and press **Play**.

The launcher works in `%LOCALAPPDATA%\NPlusOverclocked` (choose another folder before the first build if
you like): `game\` and `dlc\` hold copies of your zips, `user\` your saves. A newer launcher updates the
source in place, keeps saves and settings, and rebuilds only what changed. It tells you when a new
release is out.

## Building from source

1. Install **Visual Studio 2026** (2022 works if its Clang is 20+) with **Desktop development with C++**,
   and under *Optional* tick **C++ Clang Compiler for Windows**. (Or skip this: the launcher offers to
   install the Build Tools when you press Build.)
2. Clone this repository and run `build_launcher.bat`. It builds `NPlusLauncher.exe` in the repository
   folder and opens it. A launcher inside a source tree builds that tree; it never downloads anything.
3. Choose your game zip and level packs (they are copied to `game\` and `dlc\`), press **Build**, then **Play**.

To publish a release, push a version tag (`git tag v1.0`, `git push origin v1.0`). The
[release workflow](.github/workflows/release.yml) builds the standalone launcher and the source zip on
GitHub and attaches both to the release. See [docs/BUILD.md](docs/BUILD.md#making-a-release).

## What the launcher does

| Step | What happens |
|---|---|
| Get the source | Release launchers only: downloads their release's source zip, checks its SHA-256 and copies it into the install folder, replacing only files that changed |
| Check toolchain | Finds Visual Studio, Clang 20+, CMake, Ninja and Windows' `tar.exe`; offers to install Visual Studio Build Tools 2026 if they are missing |
| Check zips | Finds the game zip in `game\` and any DLC zips in `dlc\` |
| Unpack game package | Unzips and verifies the STFS package (title `5841085C`, type `000D0000`) |
| Install DLC | Copies each level pack (type `00000002`) to `user\0000000000000000\5841085C\00000002\`; they appear in Single Player → Select Category as N+ LEVELPACK 1-3 |
| Build ReXGlue SDK | `cmake --preset win-amd64` + install, once (again whatever `thirdparty/rexglue-sdk/NPLUS_PATCHES.txt` changes) |
| Extract game files | `rexglue vfs dump` into `project\assets\`, then checks `default.xex` against the analysed build |
| Configure | CMake configure of `project\` |
| Convert game shaders | Builds `fxconv`, converts the game's `.fx` effects to HLSL and compiles them to DXIL + SPIR-V |
| Recompile and build | ReXGlue codegen (`default.xex` → C++) and the Release build |
| Write game settings | `nplus.toml` next to `nplus.exe` |

## Renderers

- **Native (Plume)** – D3D12/Vulkan rendering at the output resolution (not upscaled 720p), MSAA, an
  FXAA-style post-process pass, sharpening, aniso, scaling filters, HDR swap chain. The game's own effects
  are converted at build time, so the GPU runs real host shaders with no Xenos translation.
  **Status: bring-up.** The game's draws are wired through it and the main menu renders fully (art, level
  preview, font), gameplay renders, and offscreen render targets (the episode-select level previews)
  are drawn at the internal resolution.
  See [docs/BRINGUP.md](docs/BRINGUP.md).
- **Xenos fallback (ReXGlue)** – ReXGlue's Xenos GPU path on D3D12/Vulkan. It runs the whole game today, and the
  launcher maps the same settings onto it (internal resolution as whole multiples of 720p, FXAA, aniso, vsync,
  frame cap, letterbox).

The fallback is a build option (Setup → *Include the Xenos fallback renderer*). Turning it off builds a native-only
game, which is the goal once the bridge is complete.

## Additions to the game

These need the native renderer (the Xenos fallback shows the menu row but draws nothing for them). See
[docs/ADDITIONS.md](docs/ADDITIONS.md).

- **Saves are written at once** (with either renderer). The game only writes your progress once every five minutes of console
  uptime, which here counts from launch; progress made in a short session was lost when you quit. It is now
  saved every time the game saves.
- **Exit to Windows.** The main menu's last item is EXIT TO WINDOWS and closes the game.
- **Graphics, Display and Control Settings.** Help & Options → SETTINGS is now GAME SETTINGS, with three new
  pages under it in the game's style: GRAPHICS (resolution scale, MSAA, edge smoothing, sharpening, texture
  filtering, scaling filter), DISPLAY (windowed/borderless/fullscreen, window size, aspect, VSync, frame queue,
  HDR) and CONTROL (the controller button and two keys or mouse buttons for every control). Changes apply at
  once and are kept in `nplus_overrides.toml`; the launcher picks up the ones it also has.
- **Bigger appearance preview.** GAME SETTINGS shows the ninja larger, running at the right of its box with the
  chosen trail streaming out behind it as in a level.
- **Achievements page.** Main menu → ACHIEVEMENTS opens a page in the game's own style (its panels, font,
  icons and colours) listing every achievement with its icon, gamerscore and unlock date. LS/D-pad scrolls, B goes back.
- **Achievement pop-ups.** Unlocking an achievement slides up a panel in the game's style with its icon, name,
  description and gamerscore.
- **Level colours.** Help & Options → Settings → LEVEL COLORS recolours the tiles and their shadow and replaces
  the background of every level: Classic and thirty schemes. Eight keep the game's circuit pattern in new
  colours (Circuit Board, Blueprint, Synthwave, Volcano, Noir, Midnight, Rose Gold, Terminal); the rest are
  painted scenes and patterns (Sandstone, Arctic, Jungle, Sakura, Candy, Ocean, Frontier, Orbit, Abyss, Notebook,
  Chalkboard, Autumn, Pixel Sky, Storm, Toxic, Honeycomb, Aurora, Neon City, Zen Garden, Crystal Cave, Lava Lamp,
  Mosaic). Most have an animated layer: snow, petals, fireflies, rain and lightning, aurora curtains, a city's
  windows, tumbleweeds, shooting stars, and in Abyss bioluminescent plankton, comb jellies, Tomopterid worms,
  squid and an anglerfish. Frontier, Orbit and Abyss go with the Cowboy, Astronaut and Deep-Sea Diver skins.
- **Ninja trails.** Help & Options → Settings has a new TRAIL row between APPEARANCE and VIBRATION with 41 trails:
  Streak, Rainbow, Fire, Sparkle, Smoke, Electric, Ghost, Shadow Clone, Neon Ghost, Cash, Shuriken, Hearts, Stars,
  Confetti, Bubbles, Snow, Sakura, Autumn, Music, Binary, 8-Bit, Plasma, Comet, Laser, Fireflies, and one per themed
  skin: Sandstorm, Horseshoes, Rocket, Doubloons, Forge Sparks, Runes, Frost, Gears, Food Fight, Deep Sea, Kapow,
  Bats, Harvest, UFO, Thunder and Wood Chips. MATCH SKIN (one step left of OFF) wears the themed skin's own trail.
  They're drawn in the level behind the ninja, not on the main menu's demo replays. The choice is saved in
  `nplus_mods.ini` next to `nplus.exe`.
- **Ghosts in the replay.** Every attempt at a level is recorded. After you clear it, watch the game's own
  replay (Y on the "level complete" prompt): the level resets and replays your winning run as usual, and every
  failed attempt runs alongside it as a grey ghost that pops where it died, like Super Meat Boy. Each ghost starts
  with the replay, standing still at the start for as long as you did on that attempt (waiting to time a move
  counts), and the replay carries on past the door until the last ghost has died or finished. A retry or the
  next level starts the attempts over; the replay of a death (Y on "ouch...") is never counted as an attempt.
  Single player only; nothing is saved to disk.
- **Press start screen.** Between the splash screens and the main menu. The main menu's scrolling column of demo
  replays runs down the right of the screen between animated sidebars, with arrows in the menu's style running
  towards it, and each demo comes in dressed in a look of its own, chosen at random: a level colour scheme, one
  of the new appearances, and (when it's shown large) a trail and a death style. None of it changes your own
  settings. Every few seconds the column slides away to the right and one demo, the whole level at full height,
  slides in from the right edge like a door; later the door closes and the column comes back. The title builds
  itself, N(#)+ with OVERCLOCKED typed out beneath and circuit traces with running pulses, in the game's own font,
  textures and colours; it glitches out as the door opens and glitches back in, small, at the left of the large
  demo, and the other way round as it closes. A or Start goes on to the menu (the first press during the title's
  reveal finishes it).
- **Trailer mode** (launcher → Dev Options, for recording footage). Starts on the default appearance, level
  colours, trail and death style, then: **RT** held cycles the level colours (one a second at the lightest press,
  four at a full press; it starts with the press and stops on release), **B** switches RT to cycling the trails
  and back, **LT** held cycles the appearances this recomp adds (costumes, then themed skins) the same way, and the
  death style moves on after every death (or every X press, as chosen). A themed skin brings its own trail and,
  where one fits, its level colours (Deep-Sea Diver ABYSS, Samurai SAKURA ...). Nothing it switches is saved; the
  triggers don't jump while it's on; a small label names what was switched to (can be turned off).
- **Death styles.** Help & Options → GAME SETTINGS has a DEATH row (under LEVEL COLORS) with CLASSIC, twenty
  styles and RANDOM (a different style each death): Confetti, Paint Splat, Ink Blot, Slime, Wormhole, Fireworks,
  Pixelate, Freeze, Gold Rush, Bubbles, Pillow Fight, Smoke Bomb, Electrocute, Flower Power, Stardust, Melt,
  Beam Up, Ghost, Heartbreak and Piñata. They replace the red blood blocks; the ragdoll and its sounds stay.
  Paint, ink and slime splat where the body's pieces hit and where their drops land and stay on the level until
  you move on to another level (retries keep them); Flower Power grows flowers there instead, Freeze leaves frost
  that melts, Melt leaves a puddle. Confetti, coins, feathers, sweets and pixels land on the floors and bounce or
  settle. Wormhole swirls the body into a vortex, Beam Up stretches it into a beam of light, Ghost lets the
  ninja's spirit rise out of it, Smoke Bomb makes it vanish. X (self-destruct) is a quick way to try them. Saved in
  `nplus_mods.ini`.

- **25 new appearances.** Help & Options → Settings → APPEARANCE lists them after the game's own: Spectrum,
  Wildfire, Frostbite, Midas, Neon Nights, Toxic Waste, Peppermint, Night Patrol, Stargazer, Ember, Magma, Riptide,
  Dusk, Hornet, Chameleon, Prism, Heartbeat, Static, Spirit, Thunderhead, Cherry Blossom, Desert Wind, Arctic Fox,
  Royal Guard and Verdigris. Most have animated headbands (rainbow, flame, shimmering ice or gold, glowing neon,
  candy stripes, police lights, a twinkling galaxy, lava and ocean waves, a heartbeat, TV static, lightning ...);
  Chameleon and Prism animate the outfit. They are saved with the game's own settings, like any costume.

- **17 themed skins**, after those in the APPEARANCE list, each with its own shapes and its own trail: Mummy
  (Sandstorm), Cowboy with ten-gallon hat, chaps, holster and spurs (Horseshoes), Astronaut (Rocket), Pirate with
  peg leg and hook (Doubloons), Knight (Forge Sparks), Wizard (Runes), Viking (Frost), Samurai (Sakura), Robot
  (Gears), Chef (Food Fight), Deep-Sea Diver (Deep Sea), Masked Hero (Kapow), Vampire (Bats), Scarecrow (Harvest),
  Alien (UFO), Punk Rocker (Thunder) and Lumberjack (Wood Chips). Capes, the chaps' fringe, plumes, loose bandages,
  braids and hoses swing as the ninja moves, like the headband does.

## Layout

```
game/          your N+ XBLA zip
dlc/           your level pack zips
launcher/      launcher source (SDL3 + Dear ImGui)
.github/       release workflow and release notes
project/       the recomp: CMake project, manifest, hooks, Plume renderer, effect runtime
tools/fxconv/  .fx (D3D9 effects) → SM6 HLSL + DXIL/SPIR-V + JSON
tools/re/      static-analysis helpers used to map the hook addresses
thirdparty/    rexglue-sdk (with all submodules), plume, dxc
docs/          BUILD.md, BRINGUP.md, ADDITIONS.md
```

## Licence

The code in this repository is under the [MIT licence](LICENSE). The libraries in `thirdparty/` keep
their own licences; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

This is an unofficial fan project. It is not affiliated with or endorsed by Metanet Software,
Slick Entertainment or Microsoft. N+ and its content belong to their respective owners, and the
name "N+" is used only to identify the game this project works with. No game files are included:
you need your own copy of the game.

# Additions to the game

Everything here lives in `project/src/mods/`. None of it ships game data: the new menu row, strings and
page are built at run time from the player's own `Data0.zip` and `default.xex`.

## DLC (fixed in the ReXGlue SDK)

The launcher installs each level pack as the original STFS package file under
`user\0000000000000000\5841085C\00000002\`. ReXGlue's `ContentManager::ListContent` only listed folders,
so the game never saw the packs. `thirdparty/rexglue-sdk/src/xam/content_manager.cpp` now also lists STFS
package files (CON/LIVE/PIRS) and names them from the package header; `ContentPackage` already mounted
them read-only. The packs appear in Single Player → Select Category as N+ LEVELPACK 1-3.

Every change to the vendored SDK is listed in `thirdparty/rexglue-sdk/NPLUS_PATCHES.txt`. The launcher
copies that file into the SDK install after building it and rebuilds the SDK whenever the two differ.

## Saves (`profile_saves.cpp`)

N+ keeps its progress and settings in the profile's three title settings (`0x63E83FFF`, `0x63E83FFE`,
`0x63E83FFD`, 1000 bytes each), which ReXGlue stores as files under `user\5841085C\profile\User\`.
They are written by `PlayerProfile::SaveSettings` (`sub_82226470`), which follows the Xbox 360 rule of at
most one profile write every five minutes: if the last write was sooner, it only queues the request. Its
clock is the console's uptime, which here starts with the process, so nothing at all was written in the
first five minutes of a session, and a queued save was lost when the window closed. The hook moves the
last-write time back past the limit before each call, so every save is written at once (three small files).

## Editing game data as it loads (`data_patch.cpp`)

Every loader in the game (screens, help text, localisation, ...) asks FSManager for a zip entry through
`0x822A1C40 (this, path, const void** data, u32* size)` and copies the bytes. The hook hands out an edited
copy for the files below, built once per run in memory from the original, and serves the themed skins'
character files, which exist nowhere on disk:

| File | Change |
|---|---|
| `DATA:Screens\Settings.nscr` | Adds TRAIL (`LabelTrail`, `SelectionBoxTrail`, ids 29/30), LEVEL COLORS (`LabelLevelColours`, `SelectionBoxLevelColours`, ids 31/32) and DEATH (`LabelDeath`, `SelectionBoxDeath`, ids 33/34) between APPEARANCE and VIBRATION; the eight rows move to a 34 px pitch and 31 px height; the panel is 160 px wider (836 instead of 676, still centred; its header, bars and buttons grow with it, ALLOW USER MAPS moves right); labels and boxes move left so the ninja's preview box can run from APPEARANCE down to ALLOW BLOOD (308 x 201 instead of 80 x 80), with the ninja at its right; up/down navigation is relinked |
| `DATA:Screens\HelpAndOptions.nscr` | Renumbers the list and adds GRAPHICS, DISPLAY and CONTROL SETTINGS buttons (`GraphicsSettingsBtn`, `DisplaySettingsBtn`, `ControlSettingsBtn`, ids 20-22) under SETTINGS; the panel grows by three rows and moves up |
| `DATA:Textures\UserInterface\ButtonIcons.png` | Draws three menu icons into free cells 26-28 (a framed picture, a monitor, a controller), grey and yellow, in the sheet's flat pixel style |
| `DATA:Loc\<language>\localize.dat` | Adds strings 03950-03993 (TRAIL and the 43 option names), 04000-04024 (costume names), 04030-04046 (themed skin names), 04050-04081 (LEVEL COLORS and the 31 scheme names), 04085-04087 (the three settings pages), 04100-04122 (DEATH and the 22 option names), 10390-10397 (help text, ACHIEVEMENT UNLOCKED); changes 01005 RETURN TO ARCADE to EXIT TO WINDOWS (with its help text 10006 and question 00500) and 01202 SETTINGS to GAME SETTINGS |
| `DATA:HelpInfo.txt` | Adds the help-bar entries for `SelectionBoxTrail`, `SelectionBoxLevelColours`, `SelectionBoxDeath` and the three new Help & Options buttons |
| `DATA:Costumes.txt` | Appends the 25 extra costumes (ids 101-125, names 04000-04024) and the 17 themed skins (ids 130-146, names 04030-04046) |
| `DATA:Characters\NPlusSkin_<name>.nchar` | Not in the game: when the lookup fails for one of these names, the hook builds the file from the game's `Ninja.nchar` (see Themed skins) and answers as if it had been found |

The same hook also reads, once, the game files the achievement pop-up draws with and the level background
pattern (see below), as soon as the game's file system answers.

The two Settings rows are filled in `settings_rows.cpp`: after the screen's constructor (`0x821861C8`) binds
its controls, each row's selection box is bound by name (`0x821493B8`, `0x8214A588`) and given its options
(`0x82216238`, text from the localisation table at `0x8277A8C8` via `0x8229B9E0`); after each input event
(`0x821869F8`) the box's current option (control + 104) is applied and saved to `nplus_mods.ini`.

The `.nscr` screen format (big-endian): `u32 version, str name`, then a tree of controls,
`u32 type, u32 id, str name, i32 x, y, w, h, [version >= 2] f32 x2`, then type data: panels (1) end with a
child count and their children, text (3) has a string id, alignment and colour, selection boxes (9) and
sliders (10) have left/right/up/down control ids. `str` is a length byte plus the characters.

## Exit to Windows (`main.cpp`)

The main menu's last item reads EXIT TO WINDOWS (its question: "Do you really want to exit to Windows?").
The game still calls `XamLoaderLaunchTitle` for the dashboard, which ends the title; `OnTitleExit` then
closes the app instead of ReXGlue's default prompt to restart or exit.

## Graphics, Display and Control Settings (`settings_pages.cpp`, `setting_overrides.cpp`)

Help & Options has three more pages under GAME SETTINGS (the game's own Settings screen, renamed). The new
buttons reach the screen's button handler (`0x82166BE8`, event kind 1 with the button control at +4, its
name an MSVC `std::string` at control + 20), which the hook answers for them and otherwise passes on. Like
the achievements page, the pages are drawn over the game's frame with its UI effect, font, icons and glyphs,
laid out like its Settings screen (panel, right-aligned labels, `< value >` boxes, RESET TO DEFAULTS and OK,
the help bar with button hints, and the same "discard your changes?" question), and take the controller
while open.

Their panels, the achievements page's and the discard question's share the game's own panel header
(`ui_draw.cpp`, `DrawGamePanel`): `Textures\UserInterface\PanelTop.png` (256 x 32: the yellow + in its first
32 px, a plain strip at 2-12 px, the circuit lines and the cut corner in the last 224 px) drawn 36 px tall, its
middle stretched to the panel's width.

| Page | Options | Settings |
|---|---|---|
| GRAPHICS | Resolution scale (50-200%), MSAA (off-8x), edge smoothing (FXAA), sharpening, texture filtering (off-16x), scaling filter | `nplus.internal_scale`, `msaa`, `post_aa`, `sharpen`, `anisotropy`, `scale_filter` |
| DISPLAY | Display mode (windowed, borderless, fullscreen), window size (sizes that fit the screen), aspect (16:9 or stretch), VSync, frame queue (1-3), HDR (after a restart) | `ui.fullscreen`, `ui.fullscreen_exclusive`, `ui.window_width/height`, `nplus.aspect` + `ui.aspect_ratio`, `nplus.vsync` + `gpu.vsync`, `nplus.frame_latency`, `nplus.hdr` |
| CONTROL | For each of the game's 24 pad inputs (jump, back, restart, the bumpers and triggers, pause, the sticks' directions, the d-pad, the stick clicks): the controller button, a key and an alternative key. A on a cell waits for the button or key (Esc cancels, it gives up after 8 s), X clears it. A key bound to another control moves; a controller button swaps with the input that had it. Stick directions keep their stick. | `hid.keybind_*` (keys and mouse buttons), `hid.pad_remap` |

Every change applies at once: the renderer takes new options at the start of the next frame
(`Renderer::Reconfigure`; MSAA and resolution scale rebuild the scene targets, anisotropy the samplers),
and the window follows ReXGlue's `ui.*` settings, which it watches. OK keeps the changes, B asks whether to
discard them, and RESET TO DEFAULTS puts back the defaults. Kept changes go to `nplus_overrides.toml` next to
the executable (the launcher rewrites `nplus.toml` on every launch), read at start-up above `nplus.toml`.
The launcher takes over the values it has options for when it starts and before it launches the game,
and removes them from that file; key bindings and the controller layout stay there.

`hid.pad_remap` is a small addition to the vendored ReXGlue SDK (`NPLUS_PATCHES.txt` 2): `TITLE=PAD` pairs
applied to controller readings before they are merged with the keyboard and mouse, so remapping a controller
button does not move a key.

## Ninja trails (`trails.cpp`)

| Address | What |
|---|---|
| `0x82199348` | Ninja movement update, `(state, ...)`; position (level units) at `state+4`. Called per ninja per tick |
| `0x821861C8` | Settings screen constructor `(this, scene)`: binds controls by name; the hook binds `SelectionBoxTrail` |
| `0x821869F8` | Settings screen event handler; the hook reads the trail box's selected index (control `+104`) |
| `0x821493B8` / `0x8214A588` | Bind a selection box by name / get its control |
| `0x8229B9E0` / `0x82216238` | Localised string by id / add an option to a selection box |

The trail is simulated per game tick and drawn by the engine bridge just before the ninja's body, a small
`RenderBatchEffect` batch around the ninja's position, through the camera matrix from that draw, so it sits
in the level: behind the ninja, under the HUD. Only playfield draws get one (a full-width viewport on the main
target): the main menu's demo replays and the Settings preview go without. The renderer can run a tick or more
behind the simulation, so the trail is shifted to start at the visible body as drawn.

There are three kinds of trail:

| Kind | Styles | How |
|---|---|---|
| Ribbons | Streak, Rainbow, Electric, Plasma, Comet, Laser | A strip along the last positions; width and colour per point, optional sideways jitter |
| Particles | Fire, Sparkle, Smoke, Cash, Shuriken, Hearts, Stars, Confetti, Bubbles, Snow, Sakura, Autumn, Music, Binary, 8-Bit, Fireflies, and the themed ones | Sprites from a table of emitters (`SpecsFor`, one or more per style): rate, life, size, spawn offset, velocity, gravity, drag, spin, sway, wander, tumble, sprite variants, turned along the velocity (sparks), mirrored to the way it moves (fish, crows), flapping (bats), springing in (comic bursts, runes) |
| Themed | Sandstorm, Horseshoes, Rocket, Doubloons, Forge Sparks, Runes, Frost, Gears, Food Fight, Deep Sea, Kapow, Bats, Harvest, UFO, Thunder, Wood Chips | One per themed skin (the Samurai's is Sakura). Some add a ribbon: Rocket's flame, Frost's icy streak, Kapow's speed lines, Thunder's crackle |
| Ghosts | Ghost, Shadow Clone, Neon Ghost | Earlier copies of the ninja's own body draw (kept for half a second), redrawn with the game's line shader and faded: Shadow Clone darkens the costume's colours, Ghost washes them pale blue, Neon Ghost replaces them with a cycling hue |

Level space has y pointing up. Particle settings are written as seen on screen (positive gravity falls, negative
velocity rises) and flipped when used, and sprites are drawn with the atlas's top row at +y.

Ribbons and particles draw with the game's `RenderVisualEffectBatch` shader: alpha blended, plus its additive
technique for the bright cores of the glowing styles (a soft coloured halo under an additive core reads on N+'s
light levels, where additive light alone would wash out to white).

The sprites (banknote, coin, shuriken, heart, star, snowflake, petal, leaf, note, 0/1 digits, pixel block, bubble,
glint, glow, dot; and for the themed trails horseshoe, doubloon, spark streak, three runes, ice shard, gear, nut,
pizza slice, tomato, carrot, fish, POW and BAM bursts, a bat in two wing positions, straw, crow, flying saucer,
lightning bolt, wood chip) are painted in code at start-up into one 512x512 atlas (`trail_sprites.cpp`); there
are no image files. Tintable sprites are white/grey, the rest carry their own colours.

MATCH SKIN (the last option, one step left of OFF) gives each ninja its themed skin's trail and no trail for
other appearances. A themed skin's body carries a hidden marker vertex, colour `(250, 4, skin index)`; the trail
reads it from the body draw it is attached to, so in multiplayer each ninja gets its own.

To add a style: add it to `TrailStyle` (before `kMatchSkin`) and `TrailStyleName`, raise `kTrailStyleCount`
(the string ids follow: 3951 + index, below 4000), then give it emitters and a colour (particles), a ribbon in
`Draw`, or a tint in `DrawGhosts`. The menu option and
its string are generated from the enum.

The choice is stored in `nplus_mods.ini` (`trail=N`, 0 = off) next to `nplus.exe`. It applies as soon as it
changes in the menu; Cancel on the Settings screen does not undo it.

### The preview in GAME SETTINGS

The Settings screen's ninja (`NinjaArt`) is drawn in the menus' camera (the screen is 3.56 by 2 units; it is
the only ninja body drawn that way) and runs on the spot. It gets a trail of its own: one simulated as if it
ran to the right at 5 units a second, scaled from level units to the art's size (its height against a
level ninja's), drawn just before the body like a level's trails, brought in front of the menus' depth and
clipped to the preview box, so the chosen trail, or the skin's own for MATCH SKIN, streams out behind it as
it would in a level. Ghost trails' copies of the body fall behind it at the same speed.

## Ghosts in the replay (`replays.cpp`)

| Address | What |
|---|---|
| `0x82128CD8` | Campaign overlay's level-end handler (overlay `this`). The result is at `Ld32(this+76)+20`: 1 cleared, 2 lost. It shows the `WinLevel` prompt with the screen manager's show call `0x82220910` (help bar: X retry level, A next level, Y watch replay). It comes again when the game's replay of the clear reaches the door |
| `0x82199348` | Ninja movement update, once per game tick (60 a second) while the ninja is alive: counts an attempt's ticks |
| `0x8219A058` | Ragdoll setup on death: ends an attempt as a death (and a replay of a death) |
| `0x823147C0` | `XInputGetState` (hooked in `achievements_page.cpp`): Y on the prompt |
| `0x8219F110` | Exit door's collision check (door, ninja list): door at `+56/+60`, its switch at `+84/+88`, `+96` set once the switch is hit (not hooked in the build; useful for testing) |

An attempt is one living stretch of a ninja on the playfield: from its (re)spawn to its death, a restart (its
position jumps by more than 3 units in a tick) or the exit. Its body is recorded as the game draws it (the
`RenderBatchEffect` line batch matched to the ninja's position, the costume's colours included), every second
game tick, positions quantised to 1/256 unit as 16-bit integers; colours (RGBA8 per vertex) only when they
change. Attempts never drawn on the playfield (the main menu's demo replays) are dropped. The recordings live in
memory only, for the current level (a new tile layout clears them), up to 160 MB, oldest failed attempts going
first.

When the level-end handler reports a clear with exactly one ninja still going (single player), the other
recorded attempts become ghosts. The game's replay (Y) resets the level and plays the winning run from its
inputs, objects, enemies and switches included; it starts once the ninja moves again after Y. While it plays:

- the replay's ninja is not recorded (nor is that of a death's replay, Y on "ouch...", which ends with its death);
- each ghost runs on its own recording from its first tick, in step with the replay's ninja tick for tick: the
  time an attempt stood at the start (waiting to time a move) is played too;
- ghosts are the body's colours darkened at 38% opacity, drawn with the body draw's own effect and vertex layout
  in the level camera (the tile pass's matrix) right after the tiles, nearer than them; one that died pops (a
  widening ring and specks in its colour, from the trails' sprite atlas), one that was restarted fades.

Reaching the door doesn't end them: once the replay's ninja stops updating (at the door, for half a second) the
ghosts carry on on their own clock (60 ticks a second) until the longest of them has died or finished, with its
pop. They can be watched again with Y. Anything else after the prompt (a retry, the next level) starts the
attempts over.

## Press start screen (`press_start.cpp`)

Shown once, from the first frame of the main menu after the splash screens, until A or Start.

The main menu draws a column of demo replays at its left: 480 x 360 panels, each a part of a level drawn close
up in its own camera, scrolling down the screen (about 3.7 pixels a frame) under a scissor rectangle clipped by
the screen's edges; a panel that leaves at the bottom comes back at the top with another level. Where a panel's
top is comes from that rectangle (a bottom above the screen arrives wrapped round 32768). Every draw that is not
in a panel (the menu, its text, its background) is skipped, and so is the colour of the panels' clears (each
clears the whole screen), so the screen's own backdrop, the menu's `Background.png`, stays under them.

**Panels and their looks.** Each panel is followed down the screen (its top, moved on by the scroll since its
tiles were last drawn, tells its draws from the others'); one that turns up where none was expected is a new
level and takes the next look: a level colour scheme, a costume, a trail (not OFF or MATCH SKIN) and a death
style, none of them on another panel. Every draw of a panel sets its scheme as `LevelColours`' temporary
(unsaved) scheme just before the scheme is applied, so the panels side by side each have their own;
`LevelColours` keeps up to six painted backgrounds and paints the looks waiting for the next panels ahead
(`Prepare`/`Pump`, one at a time on a worker, from the splash screens on). The demo ninjas' default colours (red
headband `FF0000`, black outfit `000000`, grey vest `A0A0A0`) are swapped for the panel's costume, animated parts
as marker colours for `Costumes` to animate. Nothing is recorded for ghosts.

**The column.** Every panel's draws are moved right (x 782), their matrices by a clip-space translation and their
scissor with them, between two sidebars.

**The door.** Every 6.5 seconds the panel just coming in at the top is picked. Each frame its first draw is the
level's background (`BackgroundEffect`), in the camera moved to the background's corner; with that offset, learnt
from frames where the tiles come later, it gives the exact camera before any piece of the level is drawn. The tile
pass (the level shader, `clip = level * M`) gives the camera itself and the level's extent (its tiles' vertices,
in level units). Its draws get their 4x4 matrices multiplied by a clip-space `D` that fits that extent to the
screen's height with its right edge on the right sidebar. Over 1.3 s (one progress value per frame, shared by the
draws and the sidebars):

1. the big title glitches out (0 - 27%),
2. the column slides off to the right (8 - 46%),
3. the large demo slides in from the right edge at its full size, its left edge a sidebar (35 - 81%),
4. the small title glitches in at the left of it (65 - 96%).

In place, its scissor is dropped and it is the playfield: its trail and death style (set as temporary
overrides in `Trails` and `Deaths`, put back when the screen goes) show. Once its panel is 520 pixels down the
menu's screen the sequence runs backwards, and the death styles' particles and decals are cleared.

**Drawing.** At the end of the frame, with the settings pages' drawer: the sidebars (a dark rail, chevrons with
pulses running along them, faster while they move, status lights); the title, the "n" and the "+" cut from
`N+Logo.png` (16-pixel strokes), the brackets and the hash between them drawn in the same stroke, OVERCLOCKED in
the game's 24-pixel font, circuitry of parallel traces bent at 45 degrees ending in pads with pulses running
along them, and the `StartBox.png` box with the A glyph from `CustomGlyphs.png`. A glitch draws its group in
horizontal bands, each through its own scissor and torn sideways, some missing, with colour noise over it and
now and then none of it. On the backdrop, under the replays, arrows like `Arrow.png` and `LevelSelectArrows.png`
(dark strokes, 45-degree bends, chevron heads cut square) run along their paths into the column. The files are
read through the game's FSManager (`0x8277A8CC`, lookup `0x822A1C40`) from the `XInputGetState` hook, once a
second until the archives are mounted. The controller reads come back idle while it shows, and the press that
leaves is held back from the menu until it is let go.

## Trailer mode (`trailer_mode.cpp`)

A Dev Options tab in the launcher turns it on (`[nplus] trailer_mode`, read at start), with when the death style
moves on (`trailer_death_cycle`: `death` or `x`) and whether a label names each switch (`trailer_notices`).

**Input.** In the `XInputGetState` hook, after the press start screen and before the replays and settings pages.
A trigger past the XInput threshold (30) steps once on the press, then keeps stepping while held at 1 + 3k a
second (k: how far past the threshold, 0 to 1), and stops on release. The trigger bytes are zeroed for the game
(they are JUMP by default). B switches RT between level colours and trails. Nothing happens while the press start
screen shows.

**Level colours, trails, death styles** are the modules' temporary (unsaved) overrides, set once a frame from what
was chosen. Trailer mode keeps every painted level background (`LevelColours::SetCacheSize`) and queues all 30 for
painting at start, in RT's order, so once they are painted a switch is immediate (before that, the last painted
background shows until the new one is ready). The death style moves on after a death on the playfield (the ragdoll
hook; menu demos don't count), taken up on the ninja's next live update (it is back), so the death in progress
keeps its effects; or on each X press. The cycle is CLASSIC and the twenty styles; RANDOM is left out. The trail
cycle leaves out MATCH SKIN.

**Appearances.** The game keeps a table of costume records (`0x8277A85C`; 48 bytes each: id, name, colours, the
`.nchar` path) looked up by id with `sub_8210A4E0`, and puts one on a player's ninjas with `sub_821920D8`
(manager, player, record): it stores the record per player and, for each of that player's ninjas, loads the
record's character file and colours (`sub_821973A8`), so a themed skin's shapes come in too. A profile change and
a player joining a level call it; the hook notes the manager and player and, with trailer mode, hands it the
trailer's record instead, so the appearance stays on through restarts and new levels. An LT step calls it directly
(on the game thread, in the input hook) while the player's ninja is on the playfield. The cycle is the 25 added
costumes and the 17 themed skins. A themed skin also sets the trail to its own and the level colours to one that
fits where there is one: Mummy SANDSTONE, Cowboy FRONTIER, Astronaut ORBIT, Pirate OCEAN, Viking ARCTIC, Samurai
SAKURA, Robot CIRCUIT BOARD, Deep-Sea Diver ABYSS, Vampire MIDNIGHT, Scarecrow AUTUMN, Alien TOXIC, Punk Rocker NEON
CITY, Lumberjack JUNGLE, Wizard AURORA, Knight STORM (Chef and Masked Hero keep what RT chose). A plain costume
puts back the level colours and trail RT last chose. The profile's appearance is never written.

## Death styles (`deaths.cpp`)

| Address | What |
|---|---|
| `0x82190860` | Effect dispatcher `(manager, message)`. Message type 3 (`+0`) plays an effect: `+16` a 2x2 rotation, `+32/+36` the position, `+40` the angle (turns the effect's up to the surface's normal), `+88` the `.visfx` path (0: no visual, the name still plays its sound), `+92` the name, `+96` the strength |
| `0x8219A058` | Ragdoll setup on death `(ninja state, character, ?)`: position at `state+4/+8`, the death kind at `state+80` (1 and 2 a normal ragdoll, 7 detached: self-destruct and mines) |
| `0x82199348` | Ninja movement update (see trails): stops while the ninja is dead, starts again on a retry |
| `0x82082154`, `0x820820E8` | The game's own `ExplosionNoBlood.visfx` and `NinjaDieLaserNoBlood.visfx` paths |

When a ninja dies the game plays an explosion (`Mine`) or a laser burst where it died, sets up the ragdoll, and
then, for several seconds, a `NinjaDieRagdollWet` (or `Dry`) effect wherever a piece of the body hits the level:
`RagdollHit.visfx`, the red block blood. With a style other than CLASSIC the dispatcher hook:

- swaps the explosion and laser burst that kill a ninja on the playfield (one drawn there in the last half second,
  near the effect) for the game's blood-free versions;
- for the Wet/Dry hits near a death it is dressing, clears the `.visfx` path for that call only (the sound plays)
  and queues the hit (position, surface angle, strength) for the death.

Deaths of the main menu's demo replays are left alone: a death is only taken on when its ninja was matched to a
body draw on the playfield. Nothing changes with the Xenos fallback renderer.

The render thread then does three things:

| | How |
|---|---|
| The body | The ragdoll is still drawn by the game, a `RenderBatchEffect` line batch in the level camera with the same vertex count as the ninja's living body (that count is noted each frame for living ninjas, matched by position). Its vertices are changed in place before the draw: tinted (paint, ink, slime, ice, gold, pink, charred, ghostly), faded, swirled into the vortex (Wormhole), squashed onto the floor (Melt), stretched into a beam (Beam Up), flickered (Electrocute), or not drawn at all. Points on it (with their colours) are sampled for the styles that spawn from the body (Pixelate, Stardust, Bubbles, Electrocute's arcs, Freeze's glints). Ghost redraws the ninja's last living pose, pale blue, rising above it |
| Particles | Sprites from the trails' painted atlas (five sprites were added: feather, paint splat, flower, wrapped sweet, ring), simulated on the render thread in steps of at most 1/60 s: gravity, drag, spin, sway, flutter, rocking, swelling, popping into a ring, fireworks rockets that trail sparks and burst, spirals into a point. Some go with the body (drawn just before it, under the tiles), the rest over the tiles |
| Decals | Paint, ink and slime splats (flattened along the surface, pushed slightly into it), drips that run down walls and hang from ceilings, frost (melts after a few seconds), flowers that grow out of the surface on a stem and sway, and Melt's puddle. Up to 300, kept until the level changes |

Over-the-tiles drawing happens at the first draw after the level's tiles (`levelShader` in the game's own tile
colour, `LevelColours::IsTilePass`, tested before the level colours recolour it), in the tiles' viewport and
the level camera (the tile pass's matrix), a little nearer than the tiles (z -0.5; the camera maps z to depth as `0.05 z + 0.55`).

The tile pass's vertices are the level's solid tiles in level units (1 unit a tile, a triangle list). All of
them are hashed each frame: a new hash is a new level, which clears the decals and rasterises the triangles
into a grid of 1/8-unit cells. Particles test that grid as they move: paint drops splat where they land (a
decal facing the side they hit), coins, sweets, shards and pixels bounce and come to rest, confetti, feathers
and petals settle flat, bubbles and hearts pop. Retrying the same level keeps the grid and the decals.

Glowing things are drawn as a soft coloured halo, the coloured sprite and a small additive highlight, and pale
sprites get a faint drop shadow, so the effects read on N+'s light levels as well as the dark colour schemes.

The style is saved in `nplus_mods.ini` (`death=N`, 0 = CLASSIC, 21 = RANDOM). To add one: add it to `DeathStyle`
before `kRandom` and to `DeathStyleName`, raise `kDeathStyleCount` (string ids 4101 + index), and give it a
`Script` case (what it spawns over time), a `TransformBody` case and, if its pieces hitting the level should do
something, a `HandleImpact` case.

## Appearances (`costumes.cpp`)

`Costumes.txt` holds blocks of `id`, `name` (a string id), `char` (the `.nchar`) and headband/outfit/vest colours.
The game draws the ninja's body as a `RenderBatchEffect` line batch whose vertex colours are exactly those
colours, so animated parts are written with a reserved marker colour, `(250, part, effect)` with part 1 for the
headband and 2 for the outfit. Before each such draw, the bridge recolours marked vertices for the current time:
along the headband from knot to tail, or down the body for outfits. Glowing headbands also get a halo and an
additive core at each headband vertex, drawn just behind the body with the trail atlas. Because it works on the
draw itself, the effects show everywhere the ninja appears: levels, the Settings preview, ghosts.

Costume definitions are in `ExtraCostumes()`: a name, three colours and an optional effect for the headband
and the outfit. Effects are `PartFx` cases in `FxColour`.

## Themed skins (`skins.cpp`, `skin_builder.cpp`, `nchar.cpp`, `dangles.cpp`)

Seventeen appearances with their own shapes, not just colours: Mummy, Cowboy, Astronaut, Pirate, Knight, Wizard,
Viking, Samurai, Robot, Chef, Deep-Sea Diver, Masked Hero, Vampire, Scarecrow, Alien, Punk Rocker and Lumberjack,
all original designs. Each is a character file built at run time from the player's own `Ninja.nchar`: the
ninja's parts are kept (recoloured or hidden as needed) and new parts are added on its bones (hats, helmets,
beards, coats, armour, chaps, boots, a peg leg, a staff ...), so they animate, ragdoll and fall apart with the
game's own skeleton. Nothing from the game is shipped; nothing is written to disk.

`.nchar` (big-endian; `str` is a length byte plus the characters):

```
"CHAR", u32 version (3), u32 bone count (19)
bones:     i32 parent, str name, u32 child count, u32 children[]
rest pose: u32 bone count, then per bone f32 length, f32 angle
animations ("run", "wallslide", "skid", "jump", "fall", "stand", "ragdoll", ..., "victory0-8"):
           str name, u32 0, f32 1, u32 bone count, then per bone u32 key count and keys of
           7 floats (time, length, angle relative to the parent bone, 0, 1, 1, 1)
parts:     u32 count (16 for the ninja), then per part:
           u32 1, f32 m00 m01 m10 m11 tx ty sx sy (part to bone space), u32 bone, u8 flags[4], str name,
           u32 point count, f32 x y per point, u32 triangle count, per triangle u32 a b c + ARGB colour
```

A bone starts at the end of its parent and points along its angle (relative to the parent's); in its own space
x runs along it and +y is a quarter turn counter-clockwise. Triangle colours `ff00ff00`, `ff0000ff` and
`ffff0000` take the costume's outfit, vest and headband colours; any other colour is drawn as is; alpha 0
hides a triangle. Parts draw in file order (head first, then legs, far arm, torso, near arm, headband), which
is why `SkinBuilder` places new parts relative to the existing ones (just over or under a bone's own parts, or
after a named part: a beard on the head bone drawn over the torso, a holster on the hip drawn over the belt).
Skins are written in (along, forward) coordinates so "front" means the way the ninja faces on every bone.

Things that swing (capes, the cowboy's chap fringe and bandana, the knight's plume, loose bandages, braids, the
diver's air hose, antennae, a wallet chain ...) are not in the file. The skin marks each one's root with an
invisible triangle coloured `(250, 3, id)` whose corners are the root, a point 0.02 along the bone and a point
0.03 forward. In each body draw `Dangles` finds the markers, which give the root, the bone's direction, the way
the ninja faces and the scale; each dangle is a short verlet chain (gravity, drag, a spring back to its rest
direction, fixed segment lengths) drawn with the body's own effect and camera, behind the body or in front of it.
Their sizes, colours and stiffness are the `DangleSpec`s in `ThemedSkins()`.

The builder has no game dependencies (`nchar.cpp`, `skin_builder.cpp`, `skins.cpp`), so a skin can be worked on
by compiling those three with a small `main` that writes the files from an extracted `Ninja.nchar`.

## Level colours (`level_colours.cpp`, `level_backdrops.cpp`, `level_life.cpp`)

Settings → LEVEL COLORS: CLASSIC (the game's own) and thirty schemes. Each recolours the tiles and their
shadow and replaces the background; most also have an animated layer between the background and the level.

The first eight keep the game's circuit pattern, in new colours:

| Scheme | Tiles / shadow | Background | Animated |
|---|---|---|---|
| CIRCUIT BOARD | dark green / jade | green board, gold traces | gold glints |
| BLUEPRINT | white / pale blue | blueprint blue, white grid | |
| SYNTHWAVE | cyan / magenta | purple, neon pink grid | a scan line sweeping up |
| VOLCANO | obsidian / glowing orange | basalt, red-hot lines | rising embers |
| NOIR | black / red | paper, halftone dots | |
| MIDNIGHT | pale silver / steel blue | deep navy, pale blue lines | starry glints |
| ROSE GOLD | rose / blush | cream, copper lines | |
| TERMINAL | bright green / dark green | dark green, bright green traces | falling ones and zeros |

The rest are painted pictures or patterns with no circuit at all:

| Scheme | Background | Animated |
|---|---|---|
| SANDSTONE | sand with wind ripples | |
| ARCTIC | pale sky, snowy hills and pines | falling snow |
| JUNGLE | leaves, hanging vines, light shafts | fireflies |
| SAKURA | blossom branches in a pink haze | falling petals |
| CANDY | mint stripes, polka dots | |
| OCEAN | sunlit water, rippling light | rising bubbles |
| FRONTIER (cowboy) | desert sunset, mesas, saguaros | tumbleweeds rolling and bouncing |
| ORBIT (astronaut) | nebulae, stars, a ringed planet and a moon | twinkling stars, shooting stars |
| ABYSS (diver) | murky depths, the last light from above | see below |
| NOTEBOOK | ruled paper, margin, pencil doodles | |
| CHALKBOARD | smudged board, chalk doodles | |
| AUTUMN | warm gradient, leaves | falling leaves |
| PIXEL SKY | banded sky, blocky hills | blocky clouds drifting |
| STORM | heavy clouds | rain, lightning |
| TOXIC | grimy riveted panels, hazard stripes, glowing spills | glowing bubbles |
| HONEYCOMB | honeycomb, capped and empty cells | glints |
| AURORA | night sky, snowy hills and pines | rippling aurora curtains |
| NEON CITY | skyline at night, moon, neon signs | windows switching on and off, flickering TVs, blinking beacons |
| ZEN GARDEN | raked sand rippling around mossy stones | |
| CRYSTAL CAVE | amethyst clusters in rock | glints |
| LAVA LAMP | glowing glass | blobs rising and sinking |
| MOSAIC | eight-point star tiles | |

ABYSS is lit only by its own creatures: marine snow sinking, plankton twinkling cyan, comb jellies
(*Mnemiopsis*) with rainbow light running down their eight comb rows, Tomopterid worms rowing with pairs of
paddles and glowing yellow, squid jetting and gliding with blinking light organs, and an anglerfish with its
lure.

A level is drawn in three kinds of draw, recoloured on their way to the renderer wherever a level appears
(play, the menus' previews and replays, the editor):

- The background is one quad through `BackgroundEffect` with the circuit pattern
  `Textures\Backgrounds\CirB001.png` (2048x2048, repeating every 51.2 level units). Its texture is swapped
  for one painted here. For the circuit schemes, the pattern's brightness in the player's own copy of that file
  (lines ~193, background ~215) is mapped between the scheme's line and base colours; the other backgrounds are
  painted from scratch (`level_backdrops.cpp`). The level always shows the same part of the texture (u −0.078
  to 0.586, v −0.052 to 0.456, v increasing upward), so pictures are laid out in the level's own frame, 34
  units across and 26 up; patterns that run everywhere still repeat seamlessly. A background is painted with
  its mips on a worker thread the first time its scheme is drawn (0.1 to 0.8 s); the last one stays up until
  it is ready.
- The tiles and their shadow (the lighter parallax shape behind the walls) are both `levelShader`: a white
  tile atlas (`TileTexture.dds`) times `tileColorMultiplier`, 0.533 0.510 0.486 for the tiles and
  0.627 0.608 0.584 for the shadow. The multiplier is replaced by the scheme's colours; any other multiplier
  the game uses is placed between the two by its brightness, and its alpha is kept.
- The screen around the level is cleared to the game's tile colour (`0x88827C`), so the outer walls run into
  it. That clear takes the scheme's tile colour, lifted toward white for dark tiles (NOIR, VOLCANO, CIRCUIT BOARD, ABYSS)
  so the level timer's dark digits, drawn there, stay readable.

The animated layer (`level_life.cpp`) draws right after the background quad, so the game's tiles, objects
and ninja all go over it. It is stateless: every sprite's place is a function of the time and its own fixed
random numbers, so nothing builds up and it looks the same at any frame rate. Sprites come from the trail
atlas (`trail_sprites.cpp`, which gained a tumbleweed, two clouds, a squid, an anglerfish and a comb jelly)
and draw through `RenderVisualEffectBatch` with the background's own camera, in level units worked out from
the background quad's positions and texture coordinates. NEON CITY's painter leaves the places of some
windows and beacons for the animated layer.

To add a scheme, add a row to `kSchemes` in `level_backdrops.cpp` (the name is its option text; raise
`kLevelSchemeCount`, and keep the string ids below 4100), choosing a `Backdrop` (what `c0`..`c3` mean is
noted on each one in `level_colours.h`), an optional `Motif` and an optional `Life`.

The choice is saved as `level_colours=` in `nplus_mods.ini` and applies at once.

## Achievement pop-ups (`achievement_toast.cpp`)

When the game unlocks an achievement (`XUserWriteAchievements`), ReXGlue's achievement store raises its
notification callback; the pop-up listens to it. It slides up at the bottom centre in the game's panel style
(dark frame with the cut top-right corner, the yellow "+", ACHIEVEMENT UNLOCKED, the trophy and gamerscore,
the achievement's icon, name and description, a yellow edge as on a selected row), stays five seconds and
slides away. Unlocks that arrive together queue up. It draws over everything after the game's frame, with the
same fonts and icons as the achievements page.

## Achievements page (`achievements_page.cpp`, `ui_draw.cpp`)

| Address | What |
|---|---|
| `0x82313188` | `XShowAchievementsUI(user)`, called by the main menu's ACHIEVEMENTS item; the hook opens the page |
| `0x823147C0` | `XInputGetState(user, state)`; while the page is open the game sees an idle pad and the page reads it |

The page draws with the game's `UI.fx`, its `uni 05_53` bitmap fonts (`Loc\English\*.font`), `ButtonIcons.png`,
`CustomGlyphs.png` and `N+Logo.png`, all read through the game's own FSManager, and the achievement icons
from the XEX's XDBF. Names, descriptions, gamerscore and unlock times come from ReXGlue's achievement store
(`user\achievements\5841085C.toml`). LS or the D-pad scrolls, B or Back closes it. After B closes the page,
the pad stays idle for the game until B is released, so the main menu does not also go back.

`.font` files (big-endian): `u32 version, u32 size, u32 count`, then 60-byte glyph records:
`u32 code, u32 pad, 4 x (f32 u, f32 v)` corners (top-left, top-right, bottom-left, bottom-right),
`f32 x offset, f32 y offset` from the baseline, `u32 width, u32 height, f32 advance`. Letter spacing comes from
`localize.dat` strings 2 and 4 (-1 and -2).

## Limits

- The Xenos fallback renderer has neither the pages, the pop-ups, the trails, the death styles, the replay ghosts nor the level colours: the original
  `XShowAchievementsUI` runs, the TRAIL, LEVEL COLORS and DEATH rows are there but change nothing, and the three new
  Help & Options buttons do nothing. Costumes appear there too, but animated parts show their marker
  colour (a plain red) instead of the effect, and themed skins have no capes, fringe or other swinging parts.
- English font files are used for the pages in every language (they are the same font), and their text is
  English.
- Changing the resolution scale keeps the size of the game's own offscreen images (the level previews) until
  they are next created; the frame queue's swap-chain depth and HDR apply when the game next starts.

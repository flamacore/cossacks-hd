# Cossacks HD

**A modern renderer for _Cossacks: Back to War_ (GSC Game World, 2002): a real perspective camera, sunlight and shadows, a living sea,
muzzle flashes that light the ranks, ray tracing and DLSS, at any resolution. One drop-in `ddraw.dll`.**

<p align="center">
  <img src="docs/media/hero.webp" alt="Flying from a naval battle along the coast to a castle town, long shadows on the grass" width="820">
</p>

<p align="center">
  <b><a href="https://github.com/flamacore/cossacks-hd/releases/latest">⬇ Download the latest release</a></b>
</p>

The game still runs its own 2002 engine: the armies, the economy, the AI, the missions, your saves. This `ddraw.dll` listens in while the
game draws its flat 8-bit picture, and draws the battlefield again on OpenGL 4.6 as a scene in 3D: the ground from the game's own height
map, the sea as an ocean, and every soldier, ship, tree and building standing in it. None of it is new art. Everything is computed from
what the game already has.

- 🎥 **A perspective camera:** near is large, far is small, hills rise and cliffs drop. Zoom with the mouse wheel, and set the angle and
  field of view. Clicks, selection boxes and orders follow the picture, so you select what you point at.
- ☀️ **Sunlight and shadows:** buildings, ships, trees and every single soldier throw real shadows on the land. Put the sun where you like.
- 🏰 **Buildings with a body:** each building gets a 3D shape worked out from its picture, so its shadow has the right size and direction.
- 🌊 **A new sea:** an FFT ocean with long swells, foam, a swash on the beach, clear shallows, and ships that throw shadows on the water.
- 🔥 **Gunfire that lights the field:** muzzle flashes, cannon and fires are point lights, and the smoke is soft.
- 🎨 **Smoother art, sharper ground:** the 256-colour speckle is evened out, the ground gets fine coded grain, and sprites catch the light
  on their relief. It is all code: no AI and no replacement art.
- 💡 **Ray tracing (optional, DXR 1.1):** traced sun shadows, ambient occlusion, bounced sunlight and reflections in the water.
- 🟩 **NVIDIA DLSS (optional):** DLAA and upscaling, and the unofficial DLSS 5 neural rendering model. You bring NVIDIA's DLLs yourself.
- 🏃 **Smooth motion:** the game moves its units about 16 times a second. They now glide between those steps, up to your monitor's refresh rate.
- 🖥️ **A modern display:** matches in the shape of your monitor, borderless fullscreen, a sharp interface, instant alt-tab, TAA, sharpening,
  haze, light shafts, bloom and depth of field.
- 🎚️ **Live settings (Ctrl+O)**, and **Ctrl+Shift+O** turns it all off and on for a quick comparison.

### Before & after

<p align="center">
  <img src="docs/media/before-after.webp" width="820" alt="One naval battle with the HD switch on, off and on again">
  <br><sub>One battle, played live, with the HD switch (Ctrl+Shift+O) on and off.</sub>
</p>

| A volley lights the ranks | Dragging the sun around the town |
|:---:|:---:|
| <img src="docs/media/battle.webp" width="400" alt="Cavalry in blue firing at lines of soldiers in orange, muzzle flashes lighting them"> | <img src="docs/media/sun.webp" width="400" alt="Shadows sweeping around the buildings of a harbour town"> |
| **From the cobbles to the whole bay** | **Warships on the new sea** |
| <img src="docs/media/zoom.webp" width="400" alt="Zooming out from a street until the whole harbour is in view"> | <img src="docs/media/sea.webp" width="400" alt="Flying over a moving sea to a fleet of frigates, foam and shadows on the water"> |
| **Angle, field of view and zoom, live** | **Every soldier has a shadow** |
| <img src="docs/media/camera.webp" width="400" alt="The camera tilting and widening over a bay while its sliders are dragged"> | <img src="docs/media/soldiers.webp" width="400" alt="Soldiers on a cobbled square next to a tower, each with a long shadow"> |

<sub>Filmed in play at 2560×1440 with tuned light settings, ray tracing and DLAA on. The zoom, sea, camera and soldier clips also have the
unofficial DLSS 5 on. The volley is the game's own demo battle at 1920×1080.</sub>

---

## Effects one by one

The perspective and shadow pairs switch one thing and leave the rest as it is. The sea and ground pairs compare the game's own picture
with the HD one. All are straight from the game at 1920×1080 with the standard settings.

| Effect | Off | On |
|---|:---:|:---:|
| **Perspective**<br><sub>The original's flat projection, against a real camera above a real landscape.</sub> | <img src="docs/media/fx-perspective-off.webp" width="360"> | <img src="docs/media/fx-perspective-on.webp" width="360"> |
| **Sun shadows**<br><sub>Shadow map, or traced with ray tracing on.</sub> | <img src="docs/media/fx-shadows-off.webp" width="360"> | <img src="docs/media/fx-shadows-on.webp" width="360"> |
| **The sea**<br><sub>The game's own water, against waves, foam, clear shallows and shadows on the surface.</sub> | <img src="docs/media/fx-sea-off.webp" width="360"> | <img src="docs/media/fx-sea-on.webp" width="360"> |
| **Ground and art**<br><sub>The game's 256 colours, against evened-out art on lit ground.</sub> | <img src="docs/media/fx-ground-off.webp" width="360"> | <img src="docs/media/fx-ground-on.webp" width="360"> |

Ray tracing, ambient occlusion, relief, haze and depth of field each have their own switch or slider too. They are quieter, and easier to
judge in motion than in small pictures.

<p align="center">
  <img src="docs/media/settings-menu.webp" width="620" alt="The settings menu over the harbour town, its Light and shadow tab open">
  <br><sub>The settings menu (Ctrl+O).</sub>
</p>

---

## Requirements

| | |
|---|---|
| **Game** | Your own copy of _Cossacks: Back to War_, **version 1.35** (`dmcr.exe`). The port hooks the game's own code and checks for this build. With any other build it stays out of the way and the game runs as it always did. Steam and GOG versions haven't been tried; if HD doesn't come on there, please [open an issue](https://github.com/flamacore/cossacks-hd/issues). |
| **GPU** | OpenGL 4.6. Ray tracing needs DirectX Raytracing 1.1 (NVIDIA RTX 20 series or later, AMD RX 6000 or later, Intel Arc). DLSS needs an NVIDIA RTX GPU. Developed on an RTX 4080 SUPER; other cards are untested. |
| **OS** | Windows 10 or 11. |

## Installation

1. **Download** `cossacks-hd.zip` from the [latest release](https://github.com/flamacore/cossacks-hd/releases/latest).
2. **Open the game folder**, the one with `dmcr.exe`. If there is a `ddraw.dll` already (from another wrapper), rename it to
   `ddraw.dll.before-hd`. Make a copy of `mode.dat` too: the game keeps its screen size there, and matches will run in the shape of your
   monitor.
3. **Copy** `ddraw.dll`, `cossrt.exe` and `cossrt_nvngx.dll_forwarder.dll` from the zip into the folder. `cossrt.exe` and the forwarder are
   optional: without them you get everything except ray tracing and DLSS.
4. **DLSS (optional).** Put NVIDIA's `nvngx_dlss.dll` in the folder, from NVIDIA's
   [DLSS repository](https://github.com/NVIDIA/DLSS) (`lib/Windows_x86_64/rel/`) or a game that ships it. For DLSS 5, also
   `nvngx_dlssnr.dll` from the DLSS 5 tool you use. Neither is included here.
5. **Play.** Start the game as usual and press **Ctrl+O** in a match for the settings.

**Uninstall:** delete the three files, and put your old `ddraw.dll` and `mode.dat` back if you had them.

## Controls

| Keys | What it does |
|---|---|
| **Ctrl+O** | Settings menu (Esc or Ctrl+O closes it) |
| **Ctrl+Shift+O** | HD off and on, to compare with the original picture |
| **Mouse wheel** | Zoom |
| **Alt+Enter** | Full screen or window |
| **F11** | Screenshot into the game's `Screenshots` folder |

Everything else is the game's own.

## Settings

Everything is in the menu (**Ctrl+O**), on seven tabs, and applies at once. Closing the menu writes `cossacks-hd.ini` in the game folder.

| Tab | What you can change |
|---|---|
| Picture | HD on/off, full screen, v-sync, 3D resolution, DLSS, DLSS 5, TAA, sharpening, smooth motion, smooth art |
| Camera | angle, field of view, zoom |
| Ray tracing | on/off, traced sun shadows, traced ambient occlusion, bounced light, water reflections, rays per pixel, tracing resolution |
| DLSS 5 | strength, colour, brightening cap, style, model preset, intensity, structure, tone, resolution |
| Light and shadow | sunlight, sun height and direction, shadow quality, strength and softness, contact shadows, ambient occlusion, fire and gun light, relief |
| Ground and water | ground detail, waves, foam, water clarity |
| Atmosphere | exposure, contrast, saturation, bloom, sun shafts, haze, depth of field |

Every `cossacks-hd.ini` key and its default is listed in [docs/HOW_IT_WORKS.md](docs/HOW_IT_WORKS.md#the-ini-file).

**Performance:** at 4K with DLSS on Quality and ray tracing on, an RTX 4080 SUPER ran a large town at about 50 to 70 frames a second. If it
is slow, turn off *Ray tracing* first, then lower *3D resolution* or pick a faster DLSS mode.

## Ray tracing and DLSS (optional)

The game is 32-bit and DXR and DLSS are 64-bit only, so a small helper, `cossrt.exe`, does that work on the same GPU and hands the picture
back. It starts when ray tracing or DLSS is on and quits with the game. Ray tracing needs no NVIDIA DLLs.

`cossacks-hd.log` and `cossrt.log` in the game folder say what was found (GPU, DLSS, ray tracing) and why something is off.

## Known limitations

- **One game build:** version 1.35 of `dmcr.exe`. The scenario editor and other programs in the folder are left alone.
- **Multiplayer** is untested with the port.
- **Snow maps and burning buildings** haven't been checked closely yet. Screenshots with anything odd are welcome.
- **Sprites are still sprites:** units, trees and buildings are the game's own pictures standing upright in the scene, so the camera doesn't
  turn around them. Very close up you see the original pixels.
- **Map edges and unexplored land** come into view sooner than in the flat picture, because a perspective camera sees further.

## 🚩 Bug and crash reports

Open a [GitHub issue](https://github.com/flamacore/cossacks-hd/issues) with your GPU, what you were doing, and a screenshot (F11), and attach
`cossacks-hd.log`, `cossrt.log` and `cossacks-hd.ini` from the game folder. The score list in the corner of a match shows your player name,
which can be your PC's name: crop it if you don't want it public.

## How it works

`ddraw.dll` stands in for DirectDraw and hooks the game's drawing calls by address. While the game draws a battlefield, every sprite, line
and mark is recorded as an object with its place on the map, for a larger piece of the map than the flat view shows. The renderer then
builds the scene: ground, sea, upright cards for what stands, decals for what lies flat, and the interface on top as the game made it. The
mouse goes the other way: a ray from your cursor finds the spot in the scene, and the game is handed the pixel that means the same place in
its own flat view.

More detail and every ini key: [docs/HOW_IT_WORKS.md](docs/HOW_IT_WORKS.md). To build it yourself (Visual Studio 2022, and the DLSS SDK for
the helper): [docs/BUILDING.md](docs/BUILDING.md).

## Credits & legal

- Made by [flamacore](https://github.com/flamacore).
- `cossrt.exe` is derived from d2rt, the helper of [d2gl-mxl-hd](https://github.com/flamacore/d2gl-mxl-hd) (MIT). The same treatment, for
  other games: [Median XL HD-2D](https://github.com/flamacore/d2gl-mxl-hd), [Red Alert 2 HD-2D](https://github.com/flamacore/redalert2-recomp-hd),
  [Populous: The Beginning HD](https://github.com/flamacore/poptb-hd), [Unreal Tournament RTX](https://github.com/flamacore/ut-rtx),
  [tpw-rtx](https://github.com/flamacore/tpw-rtx).
- [Dear ImGui](https://github.com/ocornut/imgui) (Omar Cornut), [GLEW](https://github.com/nigels-com/glew) and
  [stb](https://github.com/nothings/stb) (Sean Barrett). Techniques the code follows are credited in
  [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- **NVIDIA DLSS:** `cossrt.exe` uses the NVIDIA DLSS / NGX SDK. NVIDIA, DLSS and RTX are trademarks of NVIDIA Corporation; NVIDIA's DLLs are
  not distributed here. The DLSS 5 hookup follows the community integration of the DLSS 5 model, which loads only for callers named like
  `nvngx.dll` (hence the forwarder DLL).

This project is not affiliated with or endorsed by GSC Game World. _Cossacks_ is a trademark of its owner. You need your own copy of the
game; no game files are distributed here. The pictures on this page are screenshots of the game.

The source code is under the [MIT licence](LICENSE). Third-party notices are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

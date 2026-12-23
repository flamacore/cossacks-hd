# How it works

`ddraw.dll` stands in for DirectDraw. The game only ever asks it for one 8-bit surface and a palette, so the rest happens in hooks on the game's own functions, by address, in version 1.35 of `dmcr.exe`. At start the port compares the code at those addresses. If it doesn't match, nothing is hooked and every call goes to Windows' own DirectDraw.

`cossrt.exe` is a 64-bit helper, because DLSS and DirectX Raytracing are 64-bit only. It shares the frame's images and triangles with the game through shared memory and shared GPU images, traces rays, runs DLSS and hands the picture back.

## Recording (`src/record.cpp`)
- While the game draws a battlefield, its sprite, line and ground functions are recorded instead of painted. Each sprite is kept with the place on the map it stands on, taken from the game's own sorting list.
- The game is told its view is larger than it is, so units, trees and land outside the flat picture are there for the perspective camera.
- Sprites are decoded once by the game's own painters, on white and on black, which gives colour and transparency. They are kept in an atlas.
- The interface is drawn on a layer of its own and goes on top, untouched.
- The order in which things cover each other is worked out from their foot points and foot lines.

## The scene (`src/hd.cpp`)
- The map's X, Y and height come straight from the game: a point is drawn by the original at `x, y/2 - height`, which is a camera 30 degrees above the ground. The port's camera uses the same world with real perspective.
- **Ground:** the game's height map and ground textures, shaded per pixel, with coded fine grain on top.
- **Sea:** an FFT ocean in three cascades with a JONSWAP wind-sea spectrum, tiled stochastically so nothing repeats, with foam, swash, depth colour and sun glints.
- **Cards:** units, trees and ships stand upright at their foot. The parts of a building or ship stand on one common plane, so they stay together from every angle. What lies on the ground (corpses, ruins, marks) is a decal.
- **Bodies (`src/body.h`):** for shadows and ray tracing, a building is a 3D shape fitted to its picture. Buildings stand diagonally, so much of a picture's height is depth. The shape has a diagonal footprint and a height per point.
- **Smooth motion:** the game moves things about 16 times a second. The renderer shows them in between, one game step late.
- **Lights:** fire-coloured pixels in flashes and flames make point lights where they are.

## Light and picture (`src/passes.h`)
Sun with a shadow map, ambient occlusion, contact shadows, point lights, haze, light shafts, bloom, depth of field, tone mapping, then TAA or DLSS and sharpening.

## Ray tracing (`helper/rt.hlsl`)
Sun shadows, ambient occlusion, one bounce of sunlight and water reflections, traced against the land, the cards (alpha-tested) and the building bodies. Buildings are bodies for light and their own pictures in reflections.

## The mouse (`src/input.cpp`)
A ray from the cursor finds the sprite or the ground it meets. The game is handed the pixel of its own flat view that shows the same spot, so selecting, ordering and building work as they always did.

## The ini file

Press **Ctrl+O** in the game. Closing the menu writes `cossacks-hd.ini` in the game folder, which you can also edit by hand while the game is closed. On the first start DLSS is set to DLAA instead of Quality on monitors below 4K.

| Tab | Key | Default | Values | |
|---|---|---|---|---|
| Picture | `on` | 1 | 0 or 1 | HD picture. Off: the game's own flat picture (Ctrl+Shift+O switches) |
| Picture | `fullscreen` | 1 | 0 or 1 | Fullscreen. Borderless at the monitor's size, or a window (Alt+Enter) |
| Picture | `vsync` | 1 | 0 or 1 | V-sync |
| Picture | `render_scale` | 1 | 0.5 to 2 | 3D resolution. Relative to the window |
| Picture | `dlss` | 2 | 0 off, 1 dlaa, 2 quality, 3 balanced, 4 performance, 5 ultra performance | NVIDIA DLSS. Needs an RTX card |
| Picture | `dlss5` | 0 | 0 or 1 | DLSS 5 neural rendering. Unofficial; needs nvngx_dlssnr.dll in the game folder |
| Picture | `taa` | 1 | 0 or 1 | Anti-aliasing (TAA). When DLSS is off or missing |
| Picture | `sharpen` | 0.35 | 0 to 1 | Sharpening |
| Picture | `smooth` | 1 | 0 or 1 | Smooth motion. Units and scrolling between two of the game's steps |
| Picture | `smooth_art` | 0.6 | 0 to 1 | Smooth art. Evens out the palette's speckles in sprites and ground |
| Camera | `pitch` | 34 | 25 to 60 | Angle. Degrees down; the original art is drawn at 30 |
| Camera | `fov` | 34 | 10 to 60 | Field of view. Larger: stronger perspective |
| Camera | `zoom` | 1 | 0.6 to 2.5 | Zoom |
| Ray tracing | `rt` | 1 | 0 or 1 | Ray tracing. Needs a card with DirectX ray tracing |
| Ray tracing | `rt_shadows` | 1 | 0 or 1 | Traced sun shadows |
| Ray tracing | `rt_ao` | 1 | 0 or 1 | Traced ambient occlusion |
| Ray tracing | `rt_gi` | 1.0 | 0 to 2 | Bounced light |
| Ray tracing | `rt_reflections` | 1.0 | 0 to 2 | Water reflections |
| Ray tracing | `rt_ao_radius` | 90 | 20 to 300 | Occlusion reach |
| Ray tracing | `rt_rays` | 2 | 1 to 8 | Rays per pixel |
| Ray tracing | `rt_scale` | 0.5 | 0.25 to 1 | Tracing resolution |
| DLSS 5 | `nr_strength` | 1.17 | 0 to 2 | Strength |
| DLSS 5 | `nr_colour` | 1.0 | 0 to 2 | Colour. How much of the model's colour (0: only its detail) |
| DLSS 5 | `nr_guard` | 4.872 | 1 to 8 | Brightening cap |
| DLSS 5 | `nr_style` | 1 | 0 default, 1 natural, 2 cinematic | Style |
| DLSS 5 | `nr_preset` | 2 | 0 to 3 | Model preset |
| DLSS 5 | `nr_intensity` | 1.532 | 0 to 3 | Intensity |
| DLSS 5 | `nr_structure` | 1.84 | 0 to 3 | Structure |
| DLSS 5 | `nr_tone` | 1.989 | 0 to 3 | Tone |
| DLSS 5 | `nr_scale` | 77 | 33 to 100 | Model resolution % |
| Light and shadow | `sun` | 1.0 | 0 to 2 | Sunlight |
| Light and shadow | `sun_elevation` | 38 | 10 to 85 | Sun height |
| Light and shadow | `sun_azimuth` | 60 | 0 to 360 | Sun direction. Clockwise from the top of the map |
| Light and shadow | `shadows` | 2 | 0 off, 1 medium, 2 high | Sun shadows |
| Light and shadow | `shadow_strength` | 0.62 | 0 to 1 | Shadow strength |
| Light and shadow | `shadow_softness` | 1.0 | 0.3 to 4 | Shadow softness |
| Light and shadow | `game_shadows` | 0 | 0 or 1 | The art's own shadows. Painted into the sprites |
| Light and shadow | `contact` | 0.55 | 0 to 1 | Contact shadows. Where things meet the ground |
| Light and shadow | `ao` | 0.8 | 0 to 2 | Ambient occlusion |
| Light and shadow | `ao_radius` | 60 | 10 to 200 | Occlusion size |
| Light and shadow | `lights` | 1.0 | 0 to 3 | Fire and gun light |
| Light and shadow | `relief` | 1.0 | 0 to 2 | Sprite relief |
| Ground and water | `detail` | 1.0 | 0 to 2 | Ground detail |
| Ground and water | `wave_height` | 1.0 | 0 to 2.5 | Waves |
| Ground and water | `foam` | 1.0 | 0 to 2 | Foam |
| Ground and water | `water_clarity` | 1.0 | 0.2 to 3 | Water clarity |
| Atmosphere | `exposure` | 1.0 | 0.5 to 2 | Exposure |
| Atmosphere | `contrast` | 1.05 | 0.7 to 1.5 | Contrast |
| Atmosphere | `saturation` | 1.08 | 0 to 2 | Saturation |
| Atmosphere | `bloom` | 0.35 | 0 to 1.5 | Bloom |
| Atmosphere | `shafts` | 0.35 | 0 to 1.5 | Sun shafts |
| Atmosphere | `haze` | 0.35 | 0 to 1.5 | Haze |
| Atmosphere | `dof` | 0.5 | 0 to 2 | Depth of field |
# Building

Visual Studio 2022.
- `build.bat` builds `build\ddraw.dll` (32-bit).
- `helper\build.bat` builds the 64-bit helper `cossrt.exe`. It needs the NVIDIA DLSS SDK in `DLSS_SDK` and uses dxc from the Windows SDK.
- `install.bat "game folder" ["folder with NVIDIA's DLLs"]` copies both builds into the game and keeps what was there; `uninstall.bat "game folder"` takes them out again.
- `package.bat` puts the release files in `dist\` and zips them (run both builds first). It never packs an NVIDIA DLL.

`ddraw.dll` and `cossrt.exe` talk through shared memory laid out in `helper\cossrt_shared.h`. Raise `COSSRT_VERSION` when that changes; the two must then be updated together.

## The hidden test game

With `COSHD_TEST=<name>` set, the game runs unseen: hidden window, no sound, no cursor, no message boxes, and it never touches the real mouse or keyboard. It takes commands on the pipe `\\.\pipe\coshd_<name>`, one line each, one line back. Without the variable the pipe doesn't exist.

Put a copy of your game into `run\` with `dmcr.exe` named `cosx.exe` (`run\`, `work\` and `build\` are ignored by git). Then, in `tools\` (Python 3, Pillow, numpy):

- `python cos.py start COSHD_SIZE=1920x1080 COSHD_MODE=1920x1080` copies the newest build there and starts it.
- `python cos.py "click 290 345; sleep 1; pic C:\out.png"` sends commands: `click`, `rclick`, `move`, `key`, `wheel`, `pic FILE [1 = the layers too]`, `set KEY VALUE` (any ini key), `menu 1`, `stats`, `check` (self-tests of the drawing order and the building shapes), `rec FILE FRAMES FPS`, `bare 1` (no interface), `glide DX DY FLIPS`, `u32 ADDR`, `poke ADDR VALUE`. All of them are in `src\test.cpp`.
- `python soak.py MINUTES` jumps, zooms, clicks and fights at random in a match and reports memory at the end.
- `clip.py` records clips (the ones in the README), `units.py` lists the units of the running match.

`COSHD_SIZE` is the size of the picture, `COSHD_MODE` the monitor size the game is told. `COSHD_GLDEBUG=1` logs OpenGL errors, `COSHD_BENCH=2` times each pass (`stats`).

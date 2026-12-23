@echo off
rem Builds ddraw.dll (32-bit) with Visual Studio 2022.
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
cl /nologo /MP /std:c++17 /EHsc /MT /W3 /wd4244 /wd4267 /wd4305 /wd4996 /O2 /DNDEBUG /Zi /Ivendor\include /Ivendor\include\imgui /Fobuild\ /Fdbuild\ src\*.cpp vendor\include\imgui\imgui.cpp vendor\include\imgui\imgui_draw.cpp vendor\include\imgui\imgui_tables.cpp vendor\include\imgui\imgui_widgets.cpp vendor\include\imgui\imgui_impl_opengl3.cpp ^
  /LD /Fe:build\ddraw.dll /link /DEF:src\ddraw.def /DEBUG /OPT:REF /OPT:ICF vendor\lib\glew32s.lib opengl32.lib user32.lib gdi32.lib winmm.lib ole32.lib || exit /b 1
echo built build\ddraw.dll

@echo off
rem Puts the release files in dist\ and zips them (build.bat and helper\build.bat first). Never NVIDIA DLLs.
setlocal
cd /d "%~dp0"
if exist dist rmdir /s /q dist
mkdir dist\cossacks-hd\licenses || exit /b 1
for %%f in (build\ddraw.dll helper\bin\cossrt.exe helper\bin\cossrt_nvngx.dll_forwarder.dll INSTALL.txt) do copy /y %%f dist\cossacks-hd\ >nul || exit /b 1
copy /y helper\LICENSE dist\cossacks-hd\licenses\cossrt.txt >nul || exit /b 1
copy /y vendor\include\imgui\LICENSE.txt dist\cossacks-hd\licenses\imgui.txt >nul || exit /b 1
copy /y vendor\include\GL\LICENSE.txt dist\cossacks-hd\licenses\glew.txt >nul || exit /b 1
copy /y vendor\include\stb\LICENSE.txt dist\cossacks-hd\licenses\stb.txt >nul || exit /b 1
powershell -NoProfile -Command "Compress-Archive -Force -Path dist\cossacks-hd\* -DestinationPath dist\cossacks-hd.zip" || exit /b 1
echo packaged dist\cossacks-hd.zip

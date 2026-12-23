@echo off
rem uninstall.bat "game folder"   takes out what install.bat put in; saves and settings of the game stay
setlocal
set "GAME=%~1"
if not exist "%GAME%\cossrt.exe" echo Cossacks HD is not in "%GAME%" & exit /b 1
"%SystemRoot%\System32\tasklist.exe" /fi "imagename eq dmcr.exe" | "%SystemRoot%\System32\find.exe" /i "dmcr.exe" >nul && (echo Cossacks is running: close it first & exit /b 1)
for %%f in (ddraw.dll cossrt.exe cossrt_nvngx.dll_forwarder.dll nvngx_dlss.dll nvngx_dlssnr.dll cossacks-hd.ini cossacks-hd.log cossrt.log) do if exist "%GAME%\%%f" del "%GAME%\%%f"
if exist "%GAME%\ddraw.dll.before-hd" move "%GAME%\ddraw.dll.before-hd" "%GAME%\ddraw.dll" >nul
if exist "%GAME%\mode.dat.before-hd" move /y "%GAME%\mode.dat.before-hd" "%GAME%\mode.dat" >nul
echo Cossacks HD is out of "%GAME%"

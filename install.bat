@echo off
rem install.bat "game folder" ["folder with nvngx_dlss.dll / nvngx_dlssnr.dll"]   (uninstall.bat takes it all out again)
setlocal
set "GAME=%~1"
if not exist "%GAME%\dmcr.exe" echo No dmcr.exe in "%GAME%" & exit /b 1
"%SystemRoot%\System32\tasklist.exe" /fi "imagename eq dmcr.exe" | "%SystemRoot%\System32\find.exe" /i "dmcr.exe" >nul && (echo Cossacks is running: close it first & exit /b 1)
rem another wrapper's ddraw.dll is put aside, ours is replaced
if exist "%GAME%\ddraw.dll" if not exist "%GAME%\cossrt.exe" move "%GAME%\ddraw.dll" "%GAME%\ddraw.dll.before-hd" >nul || exit /b 1
if exist "%GAME%\mode.dat" if not exist "%GAME%\mode.dat.before-hd" copy "%GAME%\mode.dat" "%GAME%\mode.dat.before-hd" >nul || exit /b 1
for %%f in (build\ddraw.dll helper\bin\cossrt.exe helper\bin\cossrt_nvngx.dll_forwarder.dll) do copy /y "%~dp0%%f" "%GAME%\" >nul || exit /b 1
if not "%~2"=="" for %%f in (nvngx_dlss.dll nvngx_dlssnr.dll) do if exist "%~2\%%f" copy /y "%~2\%%f" "%GAME%\" >nul
echo Cossacks HD is in "%GAME%"

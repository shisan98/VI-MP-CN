@echo off
rem tools\install.cmd <larp root>: copies vimp.dll into <larp root>\mods. Its vimp.ini and logs are in
rem %%APPDATA%%\ViMP\client (client\datadir.h).
setlocal
set "ROOT=%~dp0.."
set "LARP=%~1"
if "%LARP%"=="" set "LARP=C:\larp"
if not exist "%LARP%\bin\larp.exe" (echo no larp.exe in "%LARP%\bin" & exit /b 1)
if not exist "%LARP%\mods" mkdir "%LARP%\mods"
rem The host is inside vimp.dll: with a ViceHook.dll there too, larp leaves vimp.dll to it.
if exist "%LARP%\mods\ViceHook.dll" (echo take "%LARP%\mods\ViceHook.dll" out first ^(VI:MP no longer uses it^) & exit /b 1)
copy /y "%ROOT%\build\client\Release\vimp.dll" "%LARP%\mods\" >nul || exit /b 1
rem An older VI:MP's: vimp.dll leaves the game to a vimp.asi beside it.
if exist "%LARP%\mods\vimp.asi" (del "%LARP%\mods\vimp.asi" || exit /b 1)
if exist "%LARP%\mods\vimp_stream.dll" (del "%LARP%\mods\vimp_stream.dll" || exit /b 1)
set "DATA=%APPDATA%\ViMP\client"
if not exist "%DATA%" mkdir "%DATA%"
if not exist "%DATA%\vimp.ini" if exist "%LARP%\mods\vimp.ini" copy /y "%LARP%\mods\vimp.ini" "%DATA%\vimp.ini" >nul
if not exist "%DATA%\vimp.ini" copy /y "%ROOT%\client\vimp.ini.example" "%DATA%\vimp.ini" >nul
echo Installed %LARP%\mods\vimp.dll; its settings are %DATA%\vimp.ini

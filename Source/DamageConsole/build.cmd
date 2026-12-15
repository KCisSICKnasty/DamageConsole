@echo off
setlocal
if "%~3"=="" (
  echo Usage: build.cmd "F4SE-src" "Papyrus Compiler" "Papyrus flags directory"
  exit /b 2
)
set "S=%~f1"
set "PC=%~f2"
set "FLAGS=%~f3"
set "F=%S%\f4se\f4se"
cd /d "%~dp0" || exit /b 1
if not exist obj mkdir obj
if not exist dist\F4SE\Plugins mkdir dist\F4SE\Plugins
if not exist dist\Scripts mkdir dist\Scripts
cd obj || exit /b 1
cl /nologo /MP /utf-8 /std:c++17 /EHsc /MT /O2 /Gy /Gw /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /DRUNTIME /DRUNTIME_VERSION=0x010A0A30 /DNDEBUG /I"%S%" /I"%S%\common" /I"%S%\f4se" /I"%S%\f4se\f4se_common" /FIcommon/IPrefix.h /LD ..\DamageConsole.cpp "%S%\f4se\f4se_common\Relocation.cpp" "%F%\GameAPI.cpp" "%F%\GameData.cpp" "%F%\GameRTTI.cpp" "%F%\GameUtilities.cpp" "%F%\GameReferences.cpp" "%F%\GameForms.cpp" "%F%\GameHandle.cpp" "%F%\GameTypes.cpp" "%F%\GameFormComponents.cpp" "%F%\PapyrusArgs.cpp" "%F%\PapyrusVM.cpp" "%F%\PapyrusValue.cpp" "%F%\PapyrusInterfaces.cpp" "%F%\GameExtraData.cpp" /link /OPT:REF /OPT:ICF /OUT:..\dist\F4SE\Plugins\DamageConsole.dll /IMPLIB:DamageConsole.lib
if errorlevel 1 exit /b 1
cd ..
"%WINDIR%\Microsoft.NET\Framework\v4.0.30319\csc.exe" /nologo /platform:x86 /out:obj\Compile.exe "/reference:%PC%\PCompiler.dll" Compile.cs
if errorlevel 1 exit /b 1
obj\Compile.exe "%PC%" "%CD%;%FLAGS%" DamageConsole
if errorlevel 1 exit /b 1
"%PC%\PapyrusAssembler.exe" DamageConsole
if errorlevel 1 exit /b 1
copy /Y DamageConsole.pex dist\Scripts\DamageConsole.pex
exit /b %errorlevel%

@echo off
setlocal
cd /d "%~dp0"
echo running> build.status
if "%VCPKG_ROOT%"=="" set VCPKG_ROOT=C:\vcpkg
where cmake >nul 2>nul
if errorlevel 1 set "PATH=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%PATH%"

set /p VER=<version.txt
for /f "tokens=* delims= " %%v in ("%VER%") do set VER=%%v
set "OUT=C:\dev\_build\SlopMultipleMarriages\release"
set "PKG=C:\dev\_build\SlopMultipleMarriages\pkg"
if not exist "%OUT%" mkdir "%OUT%"
set "ZIP=%OUT%\SlopMultipleMarriages-%VER%.zip"
set "SRCZIP=%OUT%\SlopMultipleMarriages-%VER%-source.zip"

> build.log echo === Slop Multiple Marriages %VER% ===
if exist "%ZIP%" (
  >> build.log echo %ZIP% already exists - bump version.txt instead of overwriting a release.
  goto fail
)

>> build.log echo === configure ===
cmake --preset release >> build.log 2>&1
if errorlevel 1 goto fail
>> build.log echo === build ===
cmake --build C:/dev/_build/SlopMultipleMarriages --config RelWithDebInfo >> build.log 2>&1
if errorlevel 1 goto fail

rem ---- voice files: vanilla lines copied from Skyrim - Voices_en0.bsa and renamed to this plugin's lines
if "%VOICE_BSA%"=="" set "VOICE_BSA=Z:\Skyrim - Voices_en0.bsa"
set "VOICES=C:\dev\_build\SlopMultipleMarriages\voices"
set "PY="
for /d %%d in ("%LOCALAPPDATA%\Programs\Python\Python3*") do if exist "%%d\python.exe" set "PY=%%d\python.exe"
if "%PY%"=="" (
  where py >nul 2>nul && set "PY=py -3"
)
if "%PY%"=="" (
  >> build.log echo Python not found ^(looked in %LOCALAPPDATA%\Programs\Python and for the py launcher^)
  goto fail
)
if not exist "%VOICE_BSA%" (
  >> build.log echo Voice archive not found: %VOICE_BSA%
  goto fail
)
>> build.log echo === sync README version ^(%VER%^) ===
%PY% -c "import re, sys; p='README.md'; s=open(p,'rb').read().decode('utf-8'); n=re.sub(r'^(# Slop Multiple Marriages )[^\r\n]*', r'\g<1>'+sys.argv[1], s, count=1); open(p,'wb').write(n.encode('utf-8')) if n!=s else None" "%VER%" >> build.log 2>&1
if errorlevel 1 goto fail
>> build.log echo === voice files ^(%PY%^) ===
if exist "%VOICES%" rmdir /s /q "%VOICES%"
%PY% tools\copy_voices.py "%VOICE_BSA%" tools\voice_map.tsv "%VOICES%" >> build.log 2>&1
if errorlevel 1 goto fail

if exist "%PKG%" rmdir /s /q "%PKG%"
xcopy /e /i /q dist "%PKG%" >> build.log
xcopy /e /i /q "%VOICES%\Sound" "%PKG%\Sound" >> build.log
copy /y C:\dev\_build\SlopMultipleMarriages\RelWithDebInfo\SlopMultipleMarriages.dll "%PKG%\SKSE\Plugins\" >> build.log
copy /y C:\dev\_build\SlopMultipleMarriages\RelWithDebInfo\SlopMultipleMarriages.pdb "%OUT%\SlopMultipleMarriages-%VER%.pdb" >> build.log
tar -a -c -f "%ZIP%" -C "%PKG%" SlopMultipleMarriages.esp Seq SKSE Sound >> build.log 2>&1
if errorlevel 1 goto fail
>> build.log echo packaged %ZIP%
if exist "%SRCZIP%" (
  >> build.log echo %SRCZIP% already exists - not overwriting.
) else (
  tar -a -c -f "%SRCZIP%" --exclude=tools/__pycache__ --exclude=*.pyc src include tools dist\SlopMultipleMarriages.esp dist\Seq dist\SKSE\Plugins\SlopMultipleMarriages.ini CMakeLists.txt CMakePresets.json vcpkg.json version.txt build.bat README.md >> build.log 2>&1
  if errorlevel 1 goto fail
  >> build.log echo packaged %SRCZIP%
)
echo ok> build.status
echo Build OK: %ZIP%
exit /b 0

:fail
echo fail> build.status
echo Build FAILED, see build.log
exit /b 1

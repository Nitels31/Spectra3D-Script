@echo off
setlocal enabledelayedexpansion

rem Spectra3D Script - build via CMake (portable).
rem Usage:
rem   build.bat              # release build
rem   build.bat debug        # debug build

if not defined MSYS_BIN set "MSYS_BIN=C:\msys64\ucrt64\bin"
if exist "%MSYS_BIN%\gcc.exe" set "PATH=%MSYS_BIN%;%PATH%"

set "MODE=%~1"
if "%MODE%"=="" set "MODE=Release"
if /I not "%MODE%"=="Release" if /I not "%MODE%"=="Debug" (
    echo [error] unknown build mode: %MODE%  ^(use Release or Debug^)
    exit /b 1
)

set "BUILD_DIR=%CD%\build"

echo [build] configuring CMake (mode=%MODE%)
cmake -S . -B "%BUILD_DIR%" -DCMAKE_BUILD_TYPE=%MODE% -DSPS_WITH_TELEGRAM=ON
if errorlevel 1 (
    echo [error] CMake configure failed.
    exit /b 1
)

echo [build] building all targets
cmake --build "%BUILD_DIR%" --config %MODE%
if errorlevel 1 (
    echo [error] CMake build failed.
    exit /b 1
)

echo [build] syncing binaries into bin/ and out/sdk/
if exist "%BUILD_DIR%\bin\spsc.exe" copy /Y "%BUILD_DIR%\bin\spsc.exe" "bin\spsc.exe" >nul
if exist "%BUILD_DIR%\bin\spsvm.exe" copy /Y "%BUILD_DIR%\bin\spsvm.exe" "bin\spsvm.exe" >nul
if exist "%BUILD_DIR%\bin\spl_compat_test.exe" copy /Y "%BUILD_DIR%\bin\spl_compat_test.exe" "bin\spl_compat_test.exe" >nul
if exist "%BUILD_DIR%\bin\host_example.exe" copy /Y "%BUILD_DIR%\bin\host_example.exe" "bin\host_example.exe" >nul
if exist "%BUILD_DIR%\lib\libsps.a" copy /Y "%BUILD_DIR%\lib\libsps.a" "bin\libsps.a" >nul
if exist "%BUILD_DIR%\lib\libspecgram.a" copy /Y "%BUILD_DIR%\lib\libspecgram.a" "bin\libspecgram.a" >nul
if exist "%BUILD_DIR%\bin\specgram_sps_bot.exe" copy /Y "%BUILD_DIR%\bin\specgram_sps_bot.exe" "bin\specgram_sps_bot.exe" >nul
if exist "%BUILD_DIR%\bin\*.dll" copy /Y "%BUILD_DIR%\bin\*.dll" "bin\" >nul
if exist "%BUILD_DIR%\bin\ca-bundle.crt" copy /Y "%BUILD_DIR%\bin\ca-bundle.crt" "bin\" >nul
if exist "%BUILD_DIR%\bin\spsc.exe" copy /Y "%BUILD_DIR%\bin\spsc.exe" "out\sdk\bin\spsc.exe" >nul
if exist "%BUILD_DIR%\bin\spsvm.exe" copy /Y "%BUILD_DIR%\bin\spsvm.exe" "out\sdk\bin\spsvm.exe" >nul
if exist "%BUILD_DIR%\lib\libsps.a" copy /Y "%BUILD_DIR%\lib\libsps.a" "out\sdk\lib\libsps.a" >nul
if exist "%BUILD_DIR%\lib\libspecgram.a" copy /Y "%BUILD_DIR%\lib\libspecgram.a" "out\sdk\lib\libspecgram.a" >nul
if exist "%BUILD_DIR%\bin\specgram_sps_bot.exe" copy /Y "%BUILD_DIR%\bin\specgram_sps_bot.exe" "out\sdk\bin\specgram_sps_bot.exe" >nul

echo [build] ok - binaries in %BUILD_DIR%\bin, SDK in %BUILD_DIR%\out\sdk
exit /b 0

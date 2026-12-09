@echo off
windres src/app.rc -O coff -o src/app.res
if %ERRORLEVEL% neq 0 (
    echo [ERROR] windres failed!
    exit /b 1
)
g++ -std=c++20 -O2 -municode -mwindows -static -static-libgcc -static-libstdc++ src/main.cpp src/braille_engine.cpp src/braille_display_bridge.cpp src/braille_device_detector.cpp src/braille_calibration_dialog.cpp src/screen_reader_context.cpp src/browse_navigator.cpp src/auto_updater.cpp src/sound_player.cpp src/audio_controller.cpp src/speech_announcer.cpp src/input_injector.cpp src/logger.cpp src/settings.cpp src/settings_dialog.cpp src/app.res -o WinBraille.exe -lwinmm -lshlwapi -lole32 -loleaut32 -luuid -lwinhttp -limm32 -ladvapi32 -lcomdlg32 -lsetupapi
if %ERRORLEVEL% equ 0 (
    copy /Y WinBraille.exe BKey_Standalone.exe >nul 2>&1
    echo [SUCCESS] WinBraille.exe built successfully.
) else (
    echo [ERROR] Build failed!
    exit /b 1
)

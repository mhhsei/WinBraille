#pragma once
#include <windows.h>

class BrailleCalibrationDialog {
public:
    static void Show(HWND hParent);
    static bool IsActive();

    // Called from WH_KEYBOARD_LL for LLKHF_INJECTED events while dialog is active.
    // Must stay non-blocking (no file I/O or MessageBox inside hook callback).
    // Returns true if the injected event should be eaten.
    static bool OnHookKeyEvent(WPARAM wParam, const KBDLLHOOKSTRUCT* pKbd);
};

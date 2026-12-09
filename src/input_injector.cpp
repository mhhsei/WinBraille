#include "input_injector.h"
#include "logger.h"
#include <vector>
#include <imm.h>

static void (*g_preInjectHook)() = nullptr;

void InputInjector::SetPreInjectHook(void (*fn)()) {
    g_preInjectHook = fn;
}

void InputInjector::EnsureHookOnTop() {
    if (g_preInjectHook) {
        g_preInjectHook();
    }
}

static BOOL CALLBACK FindEditChildProc(HWND hWnd, LPARAM lParam) {
    wchar_t cls[64] = { 0 };
    GetClassNameW(hWnd, cls, 64);
    if (wcscmp(cls, L"RichEditD2DPT") == 0 || wcscmp(cls, L"Edit") == 0) {
        *reinterpret_cast<HWND*>(lParam) = hWnd;
        return FALSE;
    }
    return TRUE;
}

static HWND ResolveDeepestEditControl(HWND hWnd) {
    if (!hWnd) return NULL;
    wchar_t cls[64] = { 0 };
    GetClassNameW(hWnd, cls, 64);
    if (wcscmp(cls, L"RichEditD2DPT") == 0 || wcscmp(cls, L"Edit") == 0) {
        return hWnd;
    }
    HWND hEdit = NULL;
    EnumChildWindows(hWnd, FindEditChildProc, (LPARAM)&hEdit);
    return hEdit ? hEdit : hWnd;
}

static HWND GetTargetInputHwnd() {
    HWND hFocus = GetFocus();
    if (hFocus) return ResolveDeepestEditControl(hFocus);

    HWND hFore = GetForegroundWindow();
    if (!hFore) return NULL;

    DWORD foreThread = GetWindowThreadProcessId(hFore, NULL);
    GUITHREADINFO gti = {};
    gti.cbSize = sizeof(GUITHREADINFO);
    if (GetGUIThreadInfo(foreThread, &gti) && gti.hwndFocus) {
        return ResolveDeepestEditControl(gti.hwndFocus);
    }

    DWORD curThread = GetCurrentThreadId();
    if (foreThread != curThread && AttachThreadInput(curThread, foreThread, TRUE)) {
        hFocus = GetFocus();
        AttachThreadInput(curThread, foreThread, FALSE);
    }

    if (hFocus) return ResolveDeepestEditControl(hFocus);
    return ResolveDeepestEditControl(hFore);
}

static HWND GetTargetImeWnd() {
    HWND hTarget = GetTargetInputHwnd();
    if (hTarget) {
        HWND hIme = ImmGetDefaultIMEWnd(hTarget);
        if (hIme) return hIme;
    }
    HWND hFore = GetForegroundWindow();
    if (hFore) {
        return ImmGetDefaultIMEWnd(hFore);
    }
    return NULL;
}

bool InputInjector::IsChineseImeActive() {
    HWND hIme = GetTargetImeWnd();
    if (hIme) {
        LRESULT conv = SendMessageW(hIme, WM_IME_CONTROL, 0x0001 /* IMC_GETCONVERSIONMODE */, 0);
        if (conv != -1) {
            return (conv & IME_CMODE_NATIVE) != 0;
        }
    }

    HWND hTarget = GetTargetInputHwnd();
    if (!hTarget) hTarget = GetForegroundWindow();
    if (!hTarget) return false;

    HIMC hIMC = ImmGetContext(hTarget);
    if (hIMC) {
        DWORD conv = 0, sent = 0;
        BOOL ok = ImmGetConversionStatus(hIMC, &conv, &sent);
        ImmReleaseContext(hTarget, hIMC);
        if (ok) {
            return (conv & IME_CMODE_NATIVE) != 0;
        }
    }

    return false;
}

void InputInjector::SendShiftTap() {
    EnsureHookOnTop();

    INPUT in[2] = {};
    in[0].type = INPUT_KEYBOARD;
    in[0].ki.wVk = VK_SHIFT;
    in[0].ki.wScan = (WORD)MapVirtualKeyW(VK_SHIFT, MAPVK_VK_TO_VSC);
    in[0].ki.dwExtraInfo = EXTRA_INFO_TYPING;

    in[1] = in[0];
    in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    in[1].ki.dwExtraInfo = EXTRA_INFO_TYPING;

    SendInput(1, &in[0], sizeof(INPUT));
    Sleep(15);
    SendInput(1, &in[1], sizeof(INPUT));
    Logger::Instance().Log("IME", "Sent synthetic Shift tap to synchronize Windows IME mode");
}

void InputInjector::EnsureChineseImeMode() {
    if (IsChineseImeActive()) return;

    HWND hIme = GetTargetImeWnd();
    if (hIme) {
        SendMessageW(hIme, WM_IME_CONTROL, 0x0002 /* IMC_SETCONVERSIONMODE */, IME_CMODE_NATIVE);
        Sleep(10);
    }
    if (!IsChineseImeActive()) {
        SendShiftTap();
        Sleep(15);
    }
}

void InputInjector::EnsureEnglishImeMode() {
    if (!IsChineseImeActive()) return;

    HWND hIme = GetTargetImeWnd();
    if (hIme) {
        SendMessageW(hIme, WM_IME_CONTROL, 0x0002 /* IMC_SETCONVERSIONMODE */, 0);
        Sleep(10);
    }
    if (IsChineseImeActive()) {
        SendShiftTap();
        Sleep(15);
    }
}

void InputInjector::SendUnicode(const std::wstring& text) {
    if (text.empty()) return;

    EnsureHookOnTop();
    Logger::Instance().LogFormat("INPUT", "Sending Unicode string (len=%zu)", text.size());

    std::vector<INPUT> inputs;
    inputs.reserve(text.size() * 2);

    for (wchar_t ch : text) {
        INPUT down = {};
        down.type = INPUT_KEYBOARD;
        down.ki.wScan = ch;
        down.ki.dwFlags = KEYEVENTF_UNICODE;
        down.ki.dwExtraInfo = EXTRA_INFO_TYPING;

        INPUT up = down;
        up.ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        up.ki.dwExtraInfo = EXTRA_INFO_TYPING;

        inputs.push_back(down);
        inputs.push_back(up);
    }

    UINT sent = 0;
    if (!inputs.empty()) {
        sent = SendInput((UINT)inputs.size(), inputs.data(), sizeof(INPUT));
    }

    if (sent == 0) {
        HWND hTarget = GetTargetInputHwnd();
        if (hTarget) {
            for (wchar_t ch : text) {
                SendMessageW(hTarget, WM_CHAR, (WPARAM)ch, 1);
            }
        }
    }
}

void InputInjector::SendUnicode(wchar_t ch) {
    EnsureHookOnTop();
    Logger::Instance().LogFormat("INPUT", "Sending Unicode char: U+%04X", (unsigned int)ch);

    INPUT inputs[2] = {};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wScan = ch;
    inputs[0].ki.dwFlags = KEYEVENTF_UNICODE;
    inputs[0].ki.dwExtraInfo = EXTRA_INFO_TYPING;

    inputs[1] = inputs[0];
    inputs[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
    inputs[1].ki.dwExtraInfo = EXTRA_INFO_TYPING;

    UINT sent = SendInput(2, inputs, sizeof(INPUT));
    if (sent == 0) {
        HWND hTarget = GetTargetInputHwnd();
        if (hTarget) {
            SendMessageW(hTarget, WM_CHAR, (WPARAM)ch, 1);
        }
    }
}

void InputInjector::SendVirtualKey(WORD vk, bool shift) {
    EnsureHookOnTop();
    std::vector<INPUT> inputs;

    if (shift) {
        INPUT shiftDown = {};
        shiftDown.type = INPUT_KEYBOARD;
        shiftDown.ki.wVk = VK_SHIFT;
        shiftDown.ki.wScan = (WORD)MapVirtualKeyW(VK_SHIFT, MAPVK_VK_TO_VSC);
        shiftDown.ki.dwExtraInfo = EXTRA_INFO_TYPING;
        inputs.push_back(shiftDown);
    }

    INPUT keyDn = {};
    keyDn.type = INPUT_KEYBOARD;
    keyDn.ki.wVk = vk;
    keyDn.ki.wScan = (WORD)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    keyDn.ki.dwExtraInfo = EXTRA_INFO_TYPING;
    inputs.push_back(keyDn);

    INPUT keyUp = keyDn;
    keyUp.ki.dwFlags = KEYEVENTF_KEYUP;
    keyUp.ki.dwExtraInfo = EXTRA_INFO_TYPING;
    inputs.push_back(keyUp);

    if (shift) {
        INPUT shiftUp = {};
        shiftUp.type = INPUT_KEYBOARD;
        shiftUp.ki.wVk = VK_SHIFT;
        shiftUp.ki.wScan = (WORD)MapVirtualKeyW(VK_SHIFT, MAPVK_VK_TO_VSC);
        shiftUp.ki.dwFlags = KEYEVENTF_KEYUP;
        shiftUp.ki.dwExtraInfo = EXTRA_INFO_TYPING;
        inputs.push_back(shiftUp);
    }

    UINT sent = SendInput((UINT)inputs.size(), inputs.data(), sizeof(INPUT));
    if (sent == 0) {
        HWND hTarget = GetTargetInputHwnd();
        if (hTarget) {
            if (shift) SendMessageW(hTarget, WM_KEYDOWN, VK_SHIFT, 0);
            SendMessageW(hTarget, WM_KEYDOWN, vk, 0);
            if (vk == VK_SPACE) {
                SendMessageW(hTarget, WM_CHAR, L' ', 1);
            }
            SendMessageW(hTarget, WM_KEYUP, vk, 0xC0000001);
            if (shift) SendMessageW(hTarget, WM_KEYUP, VK_SHIFT, 0xC0000001);
        }
    }
}

void InputInjector::SendNavigationKey(WORD vk, bool shift, bool ctrl) {
    EnsureHookOnTop();

    auto isExtendedVk = [](WORD k) -> bool {
        switch (k) {
            case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT:
            case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
            case VK_INSERT: case VK_DELETE:
                return true;
            default:
                return false;
        }
    };

    const bool physicalShiftDown = ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
    const bool physicalCtrlDown = ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0);
    const bool injectShift = shift && !physicalShiftDown;
    const bool injectCtrl = ctrl && !physicalCtrlDown;

    std::vector<INPUT> inputs;
    inputs.reserve(6);

    auto makeKeyInput = [](WORD keyVk, DWORD flags) -> INPUT {
        INPUT in = {};
        in.type = INPUT_KEYBOARD;
        in.ki.wVk = keyVk;
        in.ki.wScan = static_cast<WORD>(MapVirtualKeyW(keyVk, MAPVK_VK_TO_VSC));
        in.ki.dwFlags = flags;
        in.ki.dwExtraInfo = EXTRA_INFO_NAVIGATION;
        return in;
    };

    if (injectCtrl) {
        inputs.push_back(makeKeyInput(VK_LCONTROL, 0));
    }
    if (injectShift) {
        inputs.push_back(makeKeyInput(VK_LSHIFT, 0));
    }

    const DWORD extFlag = isExtendedVk(vk) ? KEYEVENTF_EXTENDEDKEY : 0;
    inputs.push_back(makeKeyInput(vk, extFlag));
    inputs.push_back(makeKeyInput(vk, extFlag | KEYEVENTF_KEYUP));

    if (injectShift) {
        inputs.push_back(makeKeyInput(VK_LSHIFT, KEYEVENTF_KEYUP));
    }
    if (injectCtrl) {
        inputs.push_back(makeKeyInput(VK_LCONTROL, KEYEVENTF_KEYUP));
    }

    UINT sent = SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
    Logger::Instance().LogFormat("NAV", "SendNavigationKey vk=0x%02X shift=%d ctrl=%d sent=%u",
                                 static_cast<unsigned int>(vk), shift ? 1 : 0, ctrl ? 1 : 0, sent);
}

void InputInjector::SendZhuyinKeys(const std::string& keys) {
    if (keys.empty()) return;

    EnsureChineseImeMode();
    Logger::Instance().LogFormat("INPUT", "Sending Zhuyin keys: %s", keys.c_str());

    for (char c : keys) {
        WORD vk = 0;
        bool shift = false;

        SHORT res = VkKeyScanA(c);
        if (res != -1) {
            vk = LOBYTE(res);
            if (HIBYTE(res) & 1) {
                shift = true;
            }
        } else {
            if (c >= 'a' && c <= 'z') vk = (WORD)(c - 'a' + 'A');
            else if (c >= 'A' && c <= 'Z') { vk = (WORD)c; shift = true; }
            else if (c >= '0' && c <= '9') vk = (WORD)c;
            else if (c == ' ') vk = VK_SPACE;
            else if (c == ',') vk = VK_OEM_COMMA;
            else if (c == '.') vk = VK_OEM_PERIOD;
            else if (c == '/') vk = VK_OEM_2;
            else if (c == ';') vk = VK_OEM_1;
            else if (c == '-') vk = VK_OEM_MINUS;
        }

        if (vk != 0) {
            SendVirtualKey(vk, shift);
            Sleep(5);
        }
    }
}

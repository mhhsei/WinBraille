#include <windows.h>
#include <shellapi.h>
#include <dbt.h>
#include <string>
#include "braille_engine.h"
#include "sound_player.h"
#include "audio_controller.h"
#include "speech_announcer.h"
#include "input_injector.h"
#include "logger.h"
#include "settings.h"
#include "settings_dialog.h"
#include "braille_display_bridge.h"
#include "braille_calibration_dialog.h"
#include "braille_device_detector.h"

#define WM_TRAYICON (WM_USER + 101)
#define WM_APP_OPEN_SETTINGS (WM_APP + 1)
#define WM_APP_OPEN_CALIBRATE (WM_APP + 2)
#define WM_APP_DETECT_UPDATED (WM_APP + 3)
#define ID_HOTKEY_TOGGLE         1001

#define ID_TIMER_SYNC_SHIFT   3001
#define ID_TIMER_HOOK_REFRESH 3002

#define ID_MENU_TOGGLE_ENABLE 2001
#define ID_MENU_TOGGLE_MODE   2002
#define ID_MENU_KEY_MAPPING   2003
#define ID_MENU_ABOUT         2004
#define ID_MENU_SETTINGS             2005
#define ID_MENU_EXIT                 2006
#define ID_MENU_CALIBRATE            2008

static HINSTANCE g_hInstance = NULL;
static HWND g_hWnd = NULL;
static HHOOK g_hHook = NULL;
static HWINEVENTHOOK g_hWinEventHook = NULL;
static NOTIFYICONDATAW g_nid = {};

static std::wstring GetExecutableDir() {
    wchar_t path[MAX_PATH] = { 0 };
    GetModuleFileNameW(NULL, path, MAX_PATH);
    wchar_t* lastSlash = wcsrchr(path, L'\\');
    if (lastSlash) {
        *lastSlash = L'\0';
    }
    return std::wstring(path);
}

static void UpdateTrayTooltip() {
    std::wstring tip = L"WinBraille 點字輸入法 - ";
    if (BrailleEngine::Instance().IsEnabled()) {
        tip += (BrailleEngine::Instance().GetInputMode() == InputMode::Chinese) ? L"中文模式 (已啟用)" : L"英文模式 (已啟用)";
        if (BrailleDeviceDetector::Instance().IsDetectedFast()) {
            tip += L" [已偵測點顯器]";
        }
    } else {
        tip += L"已暫停 (按 Ctrl+Alt+6 啟用)";
    }
    if (AudioController::Instance().IsMasterMuted()) {
        tip += L" [系統靜音]";
    }

    static std::wstring s_lastTip;
    if (tip == s_lastTip) {
        return;
    }
    s_lastTip = tip;

    wcsncpy_s(g_nid.szTip, tip.c_str(), _countof(g_nid.szTip) - 1);
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

// Modifier keys tracking
static bool g_shiftDown = false;
static bool g_shiftOtherKeyPressed = false;
static bool g_ctrlDown = false;
static bool g_altDown = false;
static bool g_winDown = false;

static bool IsModifierComboActive() {
    if (g_ctrlDown || (GetAsyncKeyState(VK_CONTROL) & 0x8000)) return true;
    if (g_altDown  || (GetAsyncKeyState(VK_MENU) & 0x8000)) return true;
    if (g_winDown  || (GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000)) return true;
    return false;
}

LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION) {
        KBDLLHOOKSTRUCT* pKbd = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);

        // Directly pass BKey's synthetic keystrokes to the OS without calling downstream hooks
        if (pKbd->dwExtraInfo == 0xBEEFCAFE) {
            return 0;
        }

        // Route injected key events (from JAWS / NVDA / Narrator) separately from physical keyboard keys
        bool isInjected = (pKbd->flags & LLKHF_INJECTED) != 0;
        if (isInjected) {
            if (BrailleCalibrationDialog::IsActive()) {
                if (BrailleCalibrationDialog::OnHookKeyEvent(wParam, pKbd)) {
                    return 1;
                }
                return CallNextHookEx(g_hHook, nCode, wParam, lParam);
            }
            if (!IsModifierComboActive() && BrailleEngine::Instance().IsEnabled() &&
                BrailleDeviceDetector::Instance().IsDetectedFast()) {
                if (BrailleDisplayBridge::Instance().OnInjectedKeyEvent(wParam, pKbd, BrailleEngine::Instance())) {
                    UpdateTrayTooltip();
                    return 1;
                }
            }
            return CallNextHookEx(g_hHook, nCode, wParam, lParam);
        }

        DWORD vk = pKbd->vkCode;

        // Track Ctrl modifier
        if (vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_CONTROL) {
            g_ctrlDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
        }
        // Track Alt modifier
        else if (vk == VK_LMENU || vk == VK_RMENU || vk == VK_MENU) {
            g_altDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
        }
        // Track Win modifier
        else if (vk == VK_LWIN || vk == VK_RWIN) {
            g_winDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
        }
        // Track physical Shift tap to synchronize mode between Windows IME and BKey
        else if (vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_SHIFT) {
            if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
                g_shiftDown = true;
                g_shiftOtherKeyPressed = false;
            } else if (wParam == WM_KEYUP || wParam == WM_SYSKEYUP) {
                if (g_shiftDown && !g_shiftOtherKeyPressed) {
                    if (g_hWnd) {
                        SetTimer(g_hWnd, ID_TIMER_SYNC_SHIFT, 50, NULL);
                    }
                }
                g_shiftDown = false;
            }
        } else {
            if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
                g_shiftOtherKeyPressed = true;
            }
        }

        // Q3: If Ctrl, Alt, or Win is currently active, all braille keys act as standard keyboard keys!
        if (IsModifierComboActive()) {
            BrailleEngine::Instance().ResetState();
            return CallNextHookEx(g_hHook, nCode, wParam, lParam);
        }

        // Normal chord / key handling
        if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
            if (BrailleEngine::Instance().OnKeyDown(vk)) {
                return 1; // Eat the key event
            }
        } else if (wParam == WM_KEYUP || wParam == WM_SYSKEYUP) {
            if (BrailleEngine::Instance().OnKeyUp(vk)) {
                BrailleDisplayBridge::Instance().ResetToggleChordState();
                UpdateTrayTooltip();
                return 1; // Eat the key event
            }
        }
    }
    return CallNextHookEx(g_hHook, nCode, wParam, lParam);
}

static void RefreshKeyboardHookIfIdle() {
    if (BrailleEngine::Instance().HasHeldKeys() || g_shiftDown || IsModifierComboActive()) {
        return;
    }
    HHOOK hNew = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, GetModuleHandleW(NULL), 0);
    if (hNew) {
        if (g_hHook) {
            UnhookWindowsHookEx(g_hHook);
        }
        g_hHook = hNew;
    }
}

static void CALLBACK ForegroundWinEventProc(HWINEVENTHOOK hWinEventHook, DWORD event, HWND hwnd,
                                            LONG idObject, LONG idChild, DWORD dwEventThread, DWORD dwmsEventTime) {
    if (event == EVENT_SYSTEM_FOREGROUND) {
        RefreshKeyboardHookIfIdle();
    }
}

static void ShowContextMenu(HWND hWnd, POINT pt) {
    HMENU hMenu = CreatePopupMenu();
    bool enabled = BrailleEngine::Instance().IsEnabled();
    bool isChinese = (BrailleEngine::Instance().GetInputMode() == InputMode::Chinese);

    UINT enableFlag = MF_STRING | (enabled ? MF_CHECKED : MF_UNCHECKED);
    AppendMenuW(hMenu, enableFlag, ID_MENU_TOGGLE_ENABLE, L"啟用點字輸入 (Ctrl+Alt+6)");

    std::wstring modeStr = isChinese ? L"目前模式：中文點字 [點4,5,6+空白切換]" : L"目前模式：英文點字 [點4,5,6+空白切換]";
    AppendMenuW(hMenu, MF_STRING, ID_MENU_TOGGLE_MODE, modeStr.c_str());

    bool hasDisplay = BrailleDeviceDetector::Instance().IsDetectedFast();
    std::wstring devName = BrailleDeviceDetector::Instance().GetDetectedDeviceName();
    BrailleDeviceDetector::Instance().RequestAsyncRefresh();
    std::wstring devStatus = hasDisplay
        ? (L"點字顯示器：已自動偵測 (" + (devName.empty() ? L"未知機型" : devName) + L")")
        : L"點字顯示器：未偵測到（插上後按 Ctrl+Alt+6 自動支援）";
    AppendMenuW(hMenu, MF_STRING | MF_GRAYED, 0, devStatus.c_str());

    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING, ID_MENU_KEY_MAPPING, L"點字鍵位對照表...");
    AppendMenuW(hMenu, MF_STRING, ID_MENU_SETTINGS, L"設定 (Settings) [點2,3,4(D,S,J)+空白]...");
    AppendMenuW(hMenu, MF_STRING, ID_MENU_CALIBRATE, L"點字顯示器校準精靈...");
    AppendMenuW(hMenu, MF_STRING, ID_MENU_ABOUT, L"關於 WinBraille 點字輸入法...");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING, ID_MENU_EXIT, L"結束 (Exit)");

    SetForegroundWindow(hWnd);
    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hWnd, NULL);
    DestroyMenu(hMenu);
}

static void ToggleBrailleInputUnified() {
    bool willEnable = !BrailleEngine::Instance().IsEnabled();
    if (willEnable) {
        BrailleDeviceDetector::Instance().RequestAsyncRefresh();
    }
    BrailleDisplayBridge::Instance().Reset();
    BrailleEngine::Instance().ToggleEnabled();
    UpdateTrayTooltip();
}

LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_APP_OPEN_SETTINGS:
            SettingsDialog::Show(NULL);
            UpdateTrayTooltip();
            break;

        case WM_APP_OPEN_CALIBRATE:
            BrailleCalibrationDialog::Show(NULL);
            UpdateTrayTooltip();
            break;

        case WM_APP_DETECT_UPDATED:
            BrailleDisplayBridge::Instance().Reset();
            UpdateTrayTooltip();
            break;

        case WM_DEVICECHANGE:
            if (wParam == DBT_DEVNODES_CHANGED ||
                wParam == DBT_DEVICEARRIVAL ||
                wParam == DBT_DEVICEREMOVECOMPLETE) {
                BrailleDeviceDetector::Instance().RequestAsyncRefresh();
            }
            break;

        case WM_HOTKEY:
            if (wParam == ID_HOTKEY_TOGGLE) {
                ToggleBrailleInputUnified();
            }
            break;

        case WM_TIMER:
            if (wParam == ID_TIMER_SYNC_SHIFT) {
                KillTimer(hWnd, ID_TIMER_SYNC_SHIFT);
                BrailleEngine::Instance().OnPhysicalShiftTap();
                UpdateTrayTooltip();
            } else if (wParam == ID_TIMER_HOOK_REFRESH) {
                RefreshKeyboardHookIfIdle();
            }
            break;

        case WM_TRAYICON:
            if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
                POINT pt;
                GetCursorPos(&pt);
                ShowContextMenu(hWnd, pt);
            } else if (lParam == WM_LBUTTONDBLCLK) {
                ToggleBrailleInputUnified();
            }
            break;

        case WM_COMMAND: {
            int wmId = LOWORD(wParam);
            switch (wmId) {
                case ID_MENU_TOGGLE_ENABLE:
                    ToggleBrailleInputUnified();
                    break;
                case ID_MENU_TOGGLE_MODE:
                    BrailleEngine::Instance().ToggleInputMode();
                    UpdateTrayTooltip();
                    break;
                case ID_MENU_SETTINGS:
                    SettingsDialog::Show(NULL);
                    UpdateTrayTooltip();
                    break;
                case ID_MENU_CALIBRATE:
                    BrailleCalibrationDialog::Show(NULL);
                    UpdateTrayTooltip();
                    break;
                case ID_MENU_KEY_MAPPING: {
                    std::wstring info = L"【WinBraille 點字輸入法 鍵位與快捷功能】\n\n" +
                                        BrailleEngine::Instance().GetKeyMappingSummary() +
                                        L"\n空白鍵=Space\n\n" +
                                        L"功能快捷和弦鍵（同時按下並放開）：\n" +
                                        L"1. 點 4, 5, 6 (J, K, L) + 空白鍵 或 單按 Shift：中/英文點字切換。\n" +
                                        L"2. 點 2, 3, 4 (D, S, J) + 空白鍵：開啟系統設定視窗。\n" +
                                        L"3. 點 1, 3, 4 (F, S, J) + 空白鍵：Windows 系統主音量靜音 / 恢復切換。\n" +
                                        L"4. 點 3, 4, 6 (S, J, L) + 空白鍵：Windows 系統主音量調大 (+5%)。\n" +
                                        L"5. 點 3, 6 (S, L) + 空白鍵：Windows 系統主音量調小 (-5%)。\n" +
                                        L"6. 點 3, 5, 6 (S, K, L) + 空白鍵：多媒體 播放 / 暫停。\n" +
                                        L"7. 點 2 (D) + 空白鍵：多媒體 下一首歌曲/影片。\n" +
                                        L"8. 點 2, 3 (D, S) + 空白鍵：多媒體 上一首歌曲/影片。\n" +
                                        L"9. Ctrl + Alt + 6：同時開關一般鍵盤與點字顯示器點字輸入（插上點顯器即自動支援，與一般鍵盤並存不衝突）。\n" +
                                        L"10. 點顯器中英文切換：快速連按兩下點 4+5+7 (^)，或按實體 Shift。\n" +
                                        L"11. Backspace / 點 7：刪除未完成的點字拼音。";
                    MessageBoxW(hWnd, info.c_str(), L"點字鍵位說明", MB_OK | MB_ICONINFORMATION);
                    break;
                }
                case ID_MENU_ABOUT: {
                    std::wstring about = L"WinBraille 點字輸入法 (BKey Standalone 現代獨立版)\n\n"
                                         L"適用於視障者雙手 6 點 / 8 點鍵盤並擊輸入。\n"
                                         L"全新 64 位元原生架構，無需依賴特定螢幕報讀軟體。\n"
                                         L"支援單按 Shift 或 J+K+L+Space 雙向同步中英文模式。\n\n"
                                         L"本軟體點字鍵位與輸入對照規則，借鑑自淡江大學無字天書輸入法。";
                    MessageBoxW(hWnd, about.c_str(), L"關於 WinBraille", MB_OK | MB_ICONINFORMATION);
                    break;
                }
                case ID_MENU_EXIT:
                    DestroyWindow(hWnd);
                    break;
            }
            break;
        }

        case WM_DESTROY:
            KillTimer(hWnd, ID_TIMER_SYNC_SHIFT);
            KillTimer(hWnd, ID_TIMER_HOOK_REFRESH);
            BrailleDeviceDetector::Instance().StopAsyncWorker();
            if (g_hWinEventHook) {
                UnhookWinEvent(g_hWinEventHook);
                g_hWinEventHook = NULL;
            }
            Shell_NotifyIconW(NIM_DELETE, &g_nid);
            UnregisterHotKey(hWnd, ID_HOTKEY_TOGGLE);
            if (g_hHook) {
                UnhookWindowsHookEx(g_hHook);
                g_hHook = NULL;
            }
            Logger::Instance().Log("SYS", "BKey Standalone Stopped");
            SpeechAnnouncer::Instance().Cleanup();
            PostQuitMessage(0);
            break;

        default:
            return DefWindowProcW(hWnd, message, wParam, lParam);
    }
    return 0;
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR pCmdLine, int nCmdShow) {
    // Ensure process attaches to the interactive Default desktop even if launched from a sandboxed console
    HDESK hDefaultDesk = OpenDesktopW(L"Default", 0, FALSE, GENERIC_ALL);
    if (hDefaultDesk) {
        SetThreadDesktop(hDefaultDesk);
    }

    g_hInstance = hInstance;
    std::wstring exeDir = GetExecutableDir();

    // Initialize subsystems
    Settings::Instance().Init(exeDir);
    Logger::Instance().Init(exeDir);
    Logger::Instance().SetEnabled(Settings::Instance().IsLogEnabled());
    Logger::Instance().Log("SYS", "=== BKey Standalone Started ===");

    const wchar_t CLASS_NAME[] = L"BKeyStandaloneWindowClass";

    // Check if another instance is already running
    HANDLE hSingleInstanceMutex = CreateMutexW(NULL, TRUE, L"Local\\WinBraille_SingleInstance_Mutex");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        Logger::Instance().Log("SYS", "Another instance already running (Mutex exists). Exiting.");
        if (hSingleInstanceMutex) CloseHandle(hSingleInstanceMutex);
        return 0;
    }

    Settings::Instance().MigrateLegacyAutoStartIfNeeded();

    SoundPlayer::Instance().Init(exeDir);
    SpeechAnnouncer::Instance().Init();
    BrailleEngine::Instance().Init(exeDir + L"\\BKey.ini", exeDir + L"\\tables");

    // Set callback for opening settings via DSJ+Space chord
    BrailleEngine::Instance().SetOpenSettingsCallback([]() {
        if (g_hWnd) {
            PostMessageW(g_hWnd, WM_APP_OPEN_SETTINGS, 0, 0);
        }
    });

    // Register Window Class
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = CLASS_NAME;
    wc.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);

    if (!RegisterClassExW(&wc)) {
        Logger::Instance().LogFormat("SYS", "RegisterClassExW failed, GetLastError=%lu", GetLastError());
        return 1;
    }

    // Create hidden top-level tool window so we receive WM_DEVICECHANGE hardware plug/unplug broadcasts
    g_hWnd = CreateWindowExW(WS_EX_TOOLWINDOW, CLASS_NAME, L"BKey Standalone", WS_POPUP,
                             0, 0, 0, 0, NULL, NULL, hInstance, NULL);
    if (!g_hWnd) {
        Logger::Instance().LogFormat("SYS", "CreateWindowExW failed, GetLastError=%lu", GetLastError());
        return 1;
    }


    // Register Global Hotkeys:
    // Ctrl + Alt + 6: Toggle Enable/Disable (applies to both physical keyboard and auto-detected braille displays)
    RegisterHotKey(g_hWnd, ID_HOTKEY_TOGGLE, MOD_CONTROL | MOD_ALT, '6');

    // Setup System Tray Icon
    g_nid.cbSize = sizeof(NOTIFYICONDATAW);
    g_nid.hWnd = g_hWnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    wcsncpy_s(g_nid.szTip, L"WinBraille 點字輸入法 (已啟用)", _countof(g_nid.szTip) - 1);
    Shell_NotifyIconW(NIM_ADD, &g_nid);
    UpdateTrayTooltip();

    BrailleDeviceDetector::Instance().StartAsyncWorker(g_hWnd, WM_APP_DETECT_UPDATED);
    BrailleDeviceDetector::Instance().RequestAsyncRefresh();

    // Install Low-Level Keyboard Hook and keep it at the top of the hook chain
    g_hHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, GetModuleHandleW(NULL), 0);
    Logger::Instance().LogFormat("SYS", "Keyboard hook installed: hHook=%p", (void*)g_hHook);

    Logger::Instance().Log("SYS", "Setting WinEventHook...");
    g_hWinEventHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL,
                                      ForegroundWinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT);
    Logger::Instance().Log("SYS", "Setting timer...");
    SetTimer(g_hWnd, ID_TIMER_HOOK_REFRESH, 2000, NULL);

    Logger::Instance().Log("SYS", "Announcing startup...");
    if (Settings::Instance().IsSpeechEnabled()) {
        SpeechAnnouncer::Instance().Speak(L"點字輸入");
    }
    SoundPlayer::Instance().Play(SoundType::TurnOn);

    Logger::Instance().Log("SYS", "Entering message loop...");
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    Logger::Instance().LogFormat("SYS", "Message loop exited with wParam=%d", (int)msg.wParam);

    return (int)msg.wParam;
}

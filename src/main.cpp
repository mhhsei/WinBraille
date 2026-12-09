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
#include "screen_reader_context.h"
#include "version.h"
#include "auto_updater.h"

#define WM_TRAYICON (WM_USER + 101)
#define WM_APP_OPEN_SETTINGS (WM_APP + 1)
#define WM_APP_OPEN_CALIBRATE (WM_APP + 2)
#define WM_APP_DETECT_UPDATED (WM_APP + 3)
#define WM_APP_CONTEXT_UPDATED (WM_APP + 4)
#define WM_APP_UPDATE_AVAILABLE (WM_APP + 5)
#define WM_APP_UPDATE_UPTODATE (WM_APP + 6)
#define WM_APP_UPDATE_ERROR (WM_APP + 7)
#define WM_APP_UPDATE_READY_EXIT (WM_APP + 8)
#define WM_APP_CHECK_UPDATE_MANUAL (WM_APP + 9)
#define ID_HOTKEY_TOGGLE         1001

#define ID_TIMER_SYNC_SHIFT       3001
#define ID_TIMER_HOOK_REFRESH     3002
#define ID_TIMER_STARTUP_UPDATE   3003
#define ID_TIMER_PERIODIC_UPDATE  3004

#define ID_MENU_TOGGLE_ENABLE 2001
#define ID_MENU_TOGGLE_MODE   2002
#define ID_MENU_KEY_MAPPING   2003
#define ID_MENU_ABOUT         2004
#define ID_MENU_SETTINGS             2005
#define ID_MENU_EXIT                 2006
#define ID_MENU_CALIBRATE            2008
#define ID_MENU_BROWSE_KEEP          2009
#define ID_MENU_BROWSE_RELEASE       2010
#define ID_MENU_BROWSE_NAV           2011
#define ID_MENU_TOGGLE_BROWSE_MODE   2012
#define ID_MENU_CHECK_UPDATE         2013

static HINSTANCE g_hInstance = NULL;
static HWND g_hWnd = NULL;
static HHOOK g_hHook = NULL;
static HWINEVENTHOOK g_hWinEventForegroundHook = NULL;
static HWINEVENTHOOK g_hWinEventFocusHook = NULL;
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
    std::wstring tip = L"WinBraille - ";
    if (BrailleEngine::Instance().IsEnabled()) {
        tip += (BrailleEngine::Instance().GetInputMode() == InputMode::Chinese) ? L"中文" : L"英文";
        if (ScreenReaderContext::Instance().IsBrowseModeActiveFast()) {
            int action = Settings::Instance().GetBrowseModeAction();
            if (action == static_cast<int>(BrowseModeAction::ReleaseToNormalKeyboard)) {
                tip += L" [瀏覽-釋放點字]";
            } else if (action == static_cast<int>(BrowseModeAction::BrailleSingleLetterNav)) {
                tip += L" [瀏覽-單鍵導航]";
            } else {
                tip += L" [瀏覽-維持輸入]";
            }
        } else {
            tip += L" (已啟用)";
        }
        if (BrailleDeviceDetector::Instance().IsDetectedFast()) {
            tip += L" [點顯器]";
        }
    } else {
        tip += L"已暫停 (Ctrl+Alt+6)";
    }
    if (AudioController::Instance().IsMasterMuted()) {
        tip += L" [靜音]";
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
static bool g_capsLockDown = false;
static bool g_insertDown = false;
static ULONGLONG g_srModDownTick = 0;

static bool IsModifierComboActive() {
    if (g_ctrlDown || (GetAsyncKeyState(VK_CONTROL) & 0x8000)) return true;
    if (g_altDown  || (GetAsyncKeyState(VK_MENU) & 0x8000)) return true;
    if (g_winDown  || (GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000)) return true;
    return false;
}

static bool IsScreenReaderTrackingActive() {
    return (ScreenReaderContext::Instance().GetActiveScreenReaderFast() != ActiveScreenReader::None) ||
           (Settings::Instance().GetScreenReaderProfile() != static_cast<int>(ScreenReaderProfile::Auto));
}

LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION) {
        KBDLLHOOKSTRUCT* pKbd = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);

        // Directly pass BKey's synthetic typing keystrokes to the OS without calling downstream hooks
        if (pKbd->dwExtraInfo == InputInjector::EXTRA_INFO_TYPING) {
            return 0;
        }
        // Forward synthetic navigation keys to downstream hooks (NVDA / Narrator)
        if (pKbd->dwExtraInfo == InputInjector::EXTRA_INFO_NAVIGATION) {
            return CallNextHookEx(g_hHook, nCode, wParam, lParam);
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

        const DWORD vk = pKbd->vkCode;
        const bool isKeyDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
        const bool isKeyUp   = (wParam == WM_KEYUP   || wParam == WM_SYSKEYUP);

        static bool s_srSpaceHandled = false;
        const ULONGLONG nowTick = GetTickCount64();
        if ((g_capsLockDown || g_insertDown) && g_srModDownTick != 0 && (nowTick - g_srModDownTick) > 10000) {
            g_capsLockDown = false;
            g_insertDown = false;
            g_srModDownTick = 0;
            s_srSpaceHandled = false;
        }

        // Track Ctrl modifier
        if (vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_CONTROL) {
            g_ctrlDown = isKeyDown;
        }
        // Track Alt modifier
        else if (vk == VK_LMENU || vk == VK_RMENU || vk == VK_MENU) {
            g_altDown = isKeyDown;
        }
        // Track Win modifier
        else if (vk == VK_LWIN || vk == VK_RWIN) {
            g_winDown = isKeyDown;
        }
        // Track Screen Reader modifier keys (CapsLock / Insert)
        else if (vk == VK_CAPITAL) {
            g_capsLockDown = isKeyDown;
            if (!g_capsLockDown && !g_insertDown) {
                s_srSpaceHandled = false;
                g_srModDownTick = 0;
            } else if (g_capsLockDown && g_srModDownTick == 0) {
                g_srModDownTick = nowTick;
            }
        }
        else if (vk == VK_INSERT) {
            g_insertDown = isKeyDown;
            if (!g_capsLockDown && !g_insertDown) {
                s_srSpaceHandled = false;
                g_srModDownTick = 0;
            } else if (g_insertDown && g_srModDownTick == 0) {
                g_srModDownTick = nowTick;
            }
        }
        // Track physical Shift tap to synchronize mode between Windows IME and BKey
        else if (vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_SHIFT) {
            if (isKeyDown) {
                g_shiftDown = true;
                g_shiftOtherKeyPressed = false;
            } else if (isKeyUp) {
                if (g_shiftDown && !g_shiftOtherKeyPressed) {
                    if (g_hWnd) {
                        SetTimer(g_hWnd, ID_TIMER_SYNC_SHIFT, 50, NULL);
                    }
                }
                g_shiftDown = false;
            }
        } else {
            if (isKeyDown) {
                g_shiftOtherKeyPressed = true;
            }
        }

        // Fix Bug 1: Suppress key auto-repeat on CapsLock+Space / Insert+Space so mode toggles once per press,
        // and pass all CapsLock/Insert combos through cleanly to NVDA / Narrator.
        if ((g_capsLockDown || g_insertDown) && IsScreenReaderTrackingActive()) {
            if (vk == VK_SPACE) {
                if (isKeyDown && !s_srSpaceHandled && !g_shiftDown && !IsModifierComboActive()) {
                    s_srSpaceHandled = true;
                    ScreenReaderContext::Instance().OnScreenReaderModeToggleKey();
                    if (g_hWnd) {
                        PostMessageW(g_hWnd, WM_APP_CONTEXT_UPDATED, 0, 0);
                    }
                } else if (isKeyUp) {
                    s_srSpaceHandled = false;
                }
            }
            if (!BrailleEngine::Instance().HasHeldKeys()) {
                BrailleEngine::Instance().ResetState();
            }
            return CallNextHookEx(g_hHook, nCode, wParam, lParam);
        }
        if (vk == VK_SPACE && isKeyUp) {
            s_srSpaceHandled = false;
        }

        // Pressing Escape in forced Edit mode on a Browse document reverts back to Browse mode
        if (vk == VK_ESCAPE && isKeyDown && !IsModifierComboActive()) {
            if (ScreenReaderContext::Instance().ClearManualEditOverrideOnEscape() && g_hWnd) {
                PostMessageW(g_hWnd, WM_APP_CONTEXT_UPDATED, 0, 0);
            }
        }

        // Pressing Enter on an editable web control switches to Edit mode when EnterOrHotkeyForEdit is active
        if (vk == VK_RETURN && isKeyDown && !IsModifierComboActive()) {
            if (ScreenReaderContext::Instance().OnEnterKeyPressed() && g_hWnd) {
                PostMessageW(g_hWnd, WM_APP_CONTEXT_UPDATED, 0, 0);
            }
        }

        // Q3: If Ctrl, Alt, or Win is currently active, all braille keys act as standard keyboard keys!
        if (IsModifierComboActive()) {
            BrailleEngine::Instance().ResetState();
            return CallNextHookEx(g_hHook, nCode, wParam, lParam);
        }

        // Release physical dot/space keys to normal keyboard during Browse Mode if configured
        const bool releaseInBrowse =
            (Settings::Instance().GetBrowseModeAction() == static_cast<int>(BrowseModeAction::ReleaseToNormalKeyboard)) &&
            ScreenReaderContext::Instance().IsBrowseModeActiveFast();
        if (releaseInBrowse) {
            if (isKeyUp && BrailleEngine::Instance().HasHeldKeys()) {
                if (BrailleEngine::Instance().OnKeyUp(vk, g_shiftDown)) {
                    BrailleDisplayBridge::Instance().ResetToggleChordState();
                    UpdateTrayTooltip();
                    return 1;
                }
            }
            return CallNextHookEx(g_hHook, nCode, wParam, lParam);
        }

        // Normal chord / key handling (or Browse single-letter navigation inside BrailleEngine)
        if (isKeyDown) {
            if (BrailleEngine::Instance().OnKeyDown(vk)) {
                return 1; // Eat the key event
            }
        } else if (isKeyUp) {
            if (BrailleEngine::Instance().OnKeyUp(vk, g_shiftDown)) {
                BrailleDisplayBridge::Instance().ResetToggleChordState();
                UpdateTrayTooltip();
                return 1; // Eat the key event
            }
        }
    }
    return CallNextHookEx(g_hHook, nCode, wParam, lParam);
}

static void RefreshKeyboardHookIfIdle() {
    if (BrailleEngine::Instance().HasHeldKeys() || g_shiftDown || g_capsLockDown || g_insertDown || IsModifierComboActive()) {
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

static void CALLBACK ContextWinEventProc(HWINEVENTHOOK hWinEventHook, DWORD event, HWND hwnd,
                                         LONG idObject, LONG idChild, DWORD dwEventThread, DWORD dwmsEventTime) {
    if (event == EVENT_SYSTEM_FOREGROUND) {
        RefreshKeyboardHookIfIdle();
        ScreenReaderContext::Instance().NotifyFocusOrForegroundChanged(hwnd, true);
    } else if (event == EVENT_OBJECT_FOCUS && hwnd != NULL) {
        ScreenReaderContext::Instance().NotifyFocusOrForegroundChanged(hwnd, false);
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

    const bool isBrowse = ScreenReaderContext::Instance().IsBrowseModeActiveFast();
    const ActiveScreenReader activeSr = ScreenReaderContext::Instance().GetActiveScreenReaderFast();
    std::wstring srLabel = (activeSr == ActiveScreenReader::Narrator) ? L"朗讀程式"
                         : (activeSr == ActiveScreenReader::NVDA) ? L"NVDA"
                         : L"未偵測報讀";
    std::wstring ctxStr = (isBrowse ? L"目前焦點：瀏覽模式 (" : L"目前焦點：編輯模式 (") + srLabel + L") [點1,2+空白切換]";
    AppendMenuW(hMenu, MF_STRING, ID_MENU_TOGGLE_BROWSE_MODE, ctxStr.c_str());

    int browseAction = Settings::Instance().GetBrowseModeAction();
    AppendMenuW(hMenu, MF_STRING | (browseAction == 2 ? MF_CHECKED : MF_UNCHECKED),
                ID_MENU_BROWSE_NAV, L"瀏覽模式行為：點字單鍵導航");
    AppendMenuW(hMenu, MF_STRING | (browseAction == 1 ? MF_CHECKED : MF_UNCHECKED),
                ID_MENU_BROWSE_RELEASE, L"瀏覽模式行為：自動釋放點字");
    AppendMenuW(hMenu, MF_STRING | (browseAction == 0 ? MF_CHECKED : MF_UNCHECKED),
                ID_MENU_BROWSE_KEEP, L"瀏覽模式行為：維持點字輸入");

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
    AppendMenuW(hMenu, MF_STRING, ID_MENU_CHECK_UPDATE, L"檢查更新 (&U)...");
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

static void TriggerUpdateCheck(bool isManual) {
    bool started = AutoUpdater::Instance().CheckForUpdateAsync(
        g_hWnd,
        WM_APP_UPDATE_AVAILABLE,
        WM_APP_UPDATE_UPTODATE,
        WM_APP_UPDATE_ERROR,
        isManual);
    if (!started && isManual) {
        MessageBoxW(g_hWnd, L"目前正在檢查或下載更新，請稍等一下。", L"WinBraille 更新",
                    MB_OK | MB_ICONINFORMATION | MB_TOPMOST | MB_SETFOREGROUND);
    }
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

        case WM_APP_CONTEXT_UPDATED:
            UpdateTrayTooltip();
            break;

        case WM_APP_CHECK_UPDATE_MANUAL:
            TriggerUpdateCheck(true);
            break;

        case WM_APP_UPDATE_AVAILABLE: {
            static bool s_promptOpen = false;
            if (s_promptOpen) break;
            s_promptOpen = true;
            ReleaseInfo info = AutoUpdater::Instance().GetLatestReleaseInfo();
            std::wstring prompt = AutoUpdater::BuildUpdatePromptMessage(info, WINBRAILLE_VERSION_STR);
            int choice = MessageBoxW(hWnd, prompt.c_str(), L"WinBraille 發現新版本",
                                     MB_YESNO | MB_ICONINFORMATION | MB_TOPMOST | MB_SETFOREGROUND);
            s_promptOpen = false;
            if (choice == IDYES) {
                Logger::Instance().LogFormat("UPDATE", "User accepted update to %ls", info.tagName.c_str());
                if (Settings::Instance().IsSpeechEnabled()) {
                    SpeechAnnouncer::Instance().Speak(L"開始下載新版本，完成後會自動重新啟動。");
                }
                if (!AutoUpdater::Instance().DownloadAndApplyUpdateAsync(
                        hWnd, WM_APP_UPDATE_READY_EXIT, WM_APP_UPDATE_ERROR)) {
                    MessageBoxW(hWnd, L"無法開始下載更新，請稍後再試一次。", L"WinBraille 更新",
                                MB_OK | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
                }
            } else {
                AutoUpdater::Instance().DismissTag(info.tagName);
                Logger::Instance().LogFormat("UPDATE", "User dismissed update %ls for this session", info.tagName.c_str());
            }
            break;
        }

        case WM_APP_UPDATE_UPTODATE:
            if (wParam == 1) {
                std::wstring upMsg = std::wstring(L"目前已是最新版本 (v") + WINBRAILLE_VERSION_STR + L")。";
                MessageBoxW(hWnd, upMsg.c_str(), L"WinBraille 更新",
                            MB_OK | MB_ICONINFORMATION | MB_TOPMOST | MB_SETFOREGROUND);
            }
            break;

        case WM_APP_UPDATE_ERROR:
            if (wParam == 1) {
                std::wstring errMsg = AutoUpdater::Instance().GetLastErrorMessage();
                if (errMsg.empty()) errMsg = L"檢查更新失敗，請稍後再試一次。";
                MessageBoxW(hWnd, errMsg.c_str(), L"WinBraille 更新",
                            MB_OK | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
            }
            break;

        case WM_APP_UPDATE_READY_EXIT:
            Logger::Instance().Log("UPDATE", "Exiting so updater script can replace executable and relaunch");
            if (Settings::Instance().IsSpeechEnabled()) {
                SpeechAnnouncer::Instance().Speak(L"更新完成，正在重新啟動。");
            } else if (Settings::Instance().IsSoundEnabled()) {
                SoundPlayer::Instance().Play(SoundType::Success);
            }
            DestroyWindow(hWnd);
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
                ScreenReaderContext::Instance().RequestAsyncProcessRefresh();
            } else if (wParam == ID_TIMER_STARTUP_UPDATE) {
                KillTimer(hWnd, ID_TIMER_STARTUP_UPDATE);
                if (Settings::Instance().IsAutoUpdateCheckEnabled()) {
                    TriggerUpdateCheck(false);
                }
            } else if (wParam == ID_TIMER_PERIODIC_UPDATE) {
                if (Settings::Instance().IsAutoUpdateCheckEnabled()) {
                    TriggerUpdateCheck(false);
                }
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
                case ID_MENU_TOGGLE_BROWSE_MODE: {
                    InteractionMode nextMode = ScreenReaderContext::Instance().ToggleManualModeOverride();
                    if (Settings::Instance().IsSpeechEnabled()) {
                        SpeechAnnouncer::Instance().Speak(nextMode == InteractionMode::Browse ? L"瀏覽模式" : L"編輯模式");
                    }
                    UpdateTrayTooltip();
                    break;
                }
                case ID_MENU_BROWSE_KEEP:
                case ID_MENU_BROWSE_RELEASE:
                case ID_MENU_BROWSE_NAV: {
                    int nextAction = (wmId == ID_MENU_BROWSE_KEEP) ? 0 : (wmId == ID_MENU_BROWSE_RELEASE ? 1 : 2);
                    Settings::Instance().SetBrowseModeAction(nextAction);
                    BrailleEngine::Instance().ResetState();
                    BrailleDisplayBridge::Instance().Reset();
                    ScreenReaderContext::Instance().OnSettingsChanged();
                    UpdateTrayTooltip();
                    break;
                }
                case ID_MENU_SETTINGS:
                    SettingsDialog::Show(NULL);
                    UpdateTrayTooltip();
                    break;
                case ID_MENU_CALIBRATE:
                    BrailleCalibrationDialog::Show(NULL);
                    UpdateTrayTooltip();
                    break;
                case ID_MENU_CHECK_UPDATE:
                    TriggerUpdateCheck(true);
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
                                        L"11. Backspace / 點 7：刪除未完成的點字拼音。\n" +
                                        L"12. 點 1, 2 (F, D) + 空白鍵 或 CapsLock / Insert + 空白鍵：手動切換瀏覽模式 / 編輯模式。\n" +
                                        L"13. 瀏覽模式單鍵導航：自動區分 NVDA 與 Windows 朗讀程式鍵位；加點 7 或先按點 6 為 Shift 往回跳；下位點或數符(#)跳標題層級。";
                    MessageBoxW(hWnd, info.c_str(), L"點字鍵位說明", MB_OK | MB_ICONINFORMATION);
                    break;
                }
                case ID_MENU_ABOUT: {
                    std::wstring about = std::wstring(L"WinBraille 點字輸入法 v") + WINBRAILLE_VERSION_STR + L" (BKey Standalone 現代獨立版)\n\n" +
                                         L"適用於視障者雙手 6 點 / 8 點鍵盤並擊輸入。\n" +
                                         L"全新 64 位元原生架構，無需依賴特定螢幕報讀軟體。\n" +
                                         L"支援單按 Shift 或 J+K+L+Space 雙向同步中英文模式。\n\n" +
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
            KillTimer(hWnd, ID_TIMER_STARTUP_UPDATE);
            KillTimer(hWnd, ID_TIMER_PERIODIC_UPDATE);
            ScreenReaderContext::Instance().StopAsyncWorker();
            BrailleDeviceDetector::Instance().StopAsyncWorker();
            if (g_hWinEventForegroundHook) {
                UnhookWinEvent(g_hWinEventForegroundHook);
                g_hWinEventForegroundHook = NULL;
            }
            if (g_hWinEventFocusHook) {
                UnhookWinEvent(g_hWinEventFocusHook);
                g_hWinEventFocusHook = NULL;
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
    ScreenReaderContext::Instance().StartAsyncWorker(g_hWnd, WM_APP_CONTEXT_UPDATED);

    // Install Low-Level Keyboard Hook and keep it at the top of the hook chain
    g_hHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, GetModuleHandleW(NULL), 0);
    Logger::Instance().LogFormat("SYS", "Keyboard hook installed: hHook=%p", (void*)g_hHook);

    Logger::Instance().Log("SYS", "Setting WinEventHooks...");
    g_hWinEventForegroundHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL,
                                                ContextWinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT);
    g_hWinEventFocusHook = SetWinEventHook(EVENT_OBJECT_FOCUS, EVENT_OBJECT_FOCUS, NULL,
                                           ContextWinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT);
    Logger::Instance().Log("SYS", "Setting timer...");
    SetTimer(g_hWnd, ID_TIMER_HOOK_REFRESH, 2000, NULL);
    if (Settings::Instance().IsAutoUpdateCheckEnabled()) {
        SetTimer(g_hWnd, ID_TIMER_STARTUP_UPDATE, 15000, NULL);
        SetTimer(g_hWnd, ID_TIMER_PERIODIC_UPDATE, 6 * 60 * 60 * 1000, NULL);
    }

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

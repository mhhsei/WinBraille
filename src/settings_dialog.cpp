#include "settings_dialog.h"
#include "settings.h"
#include "sound_player.h"
#include "logger.h"
#include "speech_announcer.h"
#include "braille_calibration_dialog.h"
#include "braille_display_bridge.h"
#include "braille_device_detector.h"
#include "screen_reader_context.h"
#include <shellapi.h>
#include <commdlg.h>

#define IDC_CHK_SOUND        101
#define IDC_CHK_SPEECH       102
#define IDC_CHK_AUTOSTART    103
#define IDC_CHK_LOGGING      104
#define IDC_CMB_EVENT        105
#define IDC_EDT_PATH         106
#define IDC_BTN_BROWSE       107
#define IDC_BTN_TEST         108
#define IDC_BTN_RESET        109
#define IDC_BTN_OPENLOG      110
#define IDC_CMB_DEFAULTMODE    111
#define IDC_CHK_READTYPING     112
#define IDC_LBL_BRAILLE_STATUS 113
#define IDC_BTN_CALIBRATE      114
#define IDC_CMB_BROWSE_ACTION  115
#define IDC_CMB_SR_PROFILE     116
#define IDC_CHK_AUTOUPDATE     117
#define IDC_BTN_CHECK_UPDATE   118
#define IDC_CMB_SWITCH_MODE    119

#define WM_APP_CHECK_UPDATE_MANUAL (WM_APP + 9)

static HWND g_hDlg = NULL;
static HWND g_hChkSound = NULL;
static HWND g_hChkSpeech = NULL;
static HWND g_hChkReadTyping = NULL;
static HWND g_hChkAutoStart = NULL;
static HWND g_hChkLogging = NULL;
static HWND g_hChkAutoUpdate = NULL;
static HWND g_hLblBrailleStatus = NULL;
static HWND g_hBtnCalibrate = NULL;
static HWND g_hBtnCheckUpdate = NULL;
static HWND g_hCmbDefaultMode = NULL;
static HWND g_hCmbBrowseAction = NULL;
static HWND g_hCmbSwitchMode = NULL;
static HWND g_hCmbSrProfile = NULL;
static HWND g_hCmbEvent = NULL;
static HWND g_hEdtPath = NULL;
static HWND g_hBtnBrowse = NULL;
static HWND g_hBtnTest = NULL;
static HWND g_hBtnReset = NULL;
static HWND g_hBtnOpenLog = NULL;
static HWND g_hBtnOk = NULL;
static HWND g_hBtnCancel = NULL;

static bool g_dlgRunning = false;
static std::wstring s_soundPaths[(int)SoundType::Count];
static int s_currentEventIndex = 0;

static void SaveCurrentSoundEdit() {
    if (g_hEdtPath && s_currentEventIndex >= 0 && s_currentEventIndex < (int)SoundType::Count) {
        wchar_t buf[MAX_PATH] = { 0 };
        GetWindowTextW(g_hEdtPath, buf, MAX_PATH);
        s_soundPaths[s_currentEventIndex] = buf;
    }
}

static void UpdateBrailleStatusLabel() {
    if (!g_hLblBrailleStatus) return;
    bool detected = BrailleDeviceDetector::Instance().IsDetectedFast();
    std::wstring name = BrailleDeviceDetector::Instance().GetDetectedDeviceName();
    std::wstring txt = detected
        ? (L"點字顯示器自動偵測：已偵測到 (" + (name.empty() ? L"點字顯示器" : name) + L")")
        : L"點字顯示器自動偵測：未偵測到（插上並開 Ctrl+Alt+6 即自動支援）";
    SetWindowTextW(g_hLblBrailleStatus, txt.c_str());
    BrailleDeviceDetector::Instance().RequestAsyncRefresh();
}

static LRESULT CALLBACK SettingsDlgProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    HFONT hFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);

    switch (msg) {
        case WM_CREATE: {
            s_currentEventIndex = 0;
            for (int i = 0; i < (int)SoundType::Count; ++i) {
                s_soundPaths[i] = Settings::Instance().GetSoundPath(i);
                if (s_soundPaths[i].empty()) {
                    s_soundPaths[i] = SoundPlayer::Instance().GetDefaultFilename((SoundType)i);
                }
            }

            g_hChkSound = CreateWindowExW(0, L"BUTTON", L"啟用提示音效 (&S)",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                30, 14, 420, 22, hWnd, (HMENU)IDC_CHK_SOUND,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hChkSpeech = CreateWindowExW(0, L"BUTTON", L"啟用選單語音朗讀 (TTS)(&V) (避免與 NVDA 衝突可關閉)",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                30, 36, 420, 22, hWnd, (HMENU)IDC_CHK_SPEECH,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hChkReadTyping = CreateWindowExW(0, L"BUTTON", L"啟用邊打邊念 (打字語音反饋)(&T) (快速鍵: 點字1345+Space)",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                30, 58, 420, 22, hWnd, (HMENU)IDC_CHK_READTYPING,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hChkAutoStart = CreateWindowExW(0, L"BUTTON", L"開機時自動啟動 WinBraille 點字輸入法 (&A)",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                30, 80, 420, 22, hWnd, (HMENU)IDC_CHK_AUTOSTART,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hChkLogging = CreateWindowExW(0, L"BUTTON", L"啟用運作紀錄日誌 (&L)",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                30, 102, 420, 22, hWnd, (HMENU)IDC_CHK_LOGGING,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hChkAutoUpdate = CreateWindowExW(0, L"BUTTON", L"啟動時自動檢查 GitHub 新版本 (&U)",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                30, 124, 420, 22, hWnd, (HMENU)IDC_CHK_AUTOUPDATE,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hLblBrailleStatus = CreateWindowExW(0, L"STATIC", L"",
                WS_CHILD | WS_VISIBLE,
                30, 150, 440, 20, hWnd, (HMENU)IDC_LBL_BRAILLE_STATUS,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hBtnCalibrate = CreateWindowExW(0, L"BUTTON", L"點字顯示器校準精靈 (&W)...",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                30, 174, 215, 26, hWnd, (HMENU)IDC_BTN_CALIBRATE,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hBtnCheckUpdate = CreateWindowExW(0, L"BUTTON", L"立即檢查更新...",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                255, 174, 190, 26, hWnd, (HMENU)IDC_BTN_CHECK_UPDATE,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            // Default Mode Row
            HWND hLblMode = CreateWindowExW(0, L"STATIC", L"預設輸入模式 (&M)：",
                WS_CHILD | WS_VISIBLE,
                30, 212, 140, 20, hWnd, (HMENU)0,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hCmbDefaultMode = CreateWindowExW(0, L"COMBOBOX", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                175, 208, 270, 100, hWnd, (HMENU)IDC_CMB_DEFAULTMODE,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            HWND hLblBrowseAction = CreateWindowExW(0, L"STATIC", L"瀏覽模式行為 (&N)：",
                WS_CHILD | WS_VISIBLE,
                30, 246, 140, 20, hWnd, (HMENU)0,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hCmbBrowseAction = CreateWindowExW(0, L"COMBOBOX", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                175, 242, 270, 120, hWnd, (HMENU)IDC_CMB_BROWSE_ACTION,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            HWND hLblSwitchMode = CreateWindowExW(0, L"STATIC", L"模式切換方式 (&C)：",
                WS_CHILD | WS_VISIBLE,
                30, 280, 140, 20, hWnd, (HMENU)0,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hCmbSwitchMode = CreateWindowExW(0, L"COMBOBOX", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                175, 276, 270, 120, hWnd, (HMENU)IDC_CMB_SWITCH_MODE,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            HWND hLblSrProfile = CreateWindowExW(0, L"STATIC", L"報讀軟體設定 (&R)：",
                WS_CHILD | WS_VISIBLE,
                30, 314, 140, 20, hWnd, (HMENU)0,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hCmbSrProfile = CreateWindowExW(0, L"COMBOBOX", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                175, 310, 270, 120, hWnd, (HMENU)IDC_CMB_SR_PROFILE,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            // GroupBox for Sound Customization
            HWND hGroup = CreateWindowExW(0, L"BUTTON", L"音效事件自訂",
                WS_CHILD | WS_VISIBLE | BS_GROUPBOX,
                20, 344, 445, 205, hWnd, (HMENU)0,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            HWND hLblEvent = CreateWindowExW(0, L"STATIC", L"選擇事件 (&E)：",
                WS_CHILD | WS_VISIBLE,
                35, 374, 95, 20, hWnd, (HMENU)0,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hCmbEvent = CreateWindowExW(0, L"COMBOBOX", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                135, 370, 310, 200, hWnd, (HMENU)IDC_CMB_EVENT,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            HWND hLblPath = CreateWindowExW(0, L"STATIC", L"音檔路徑 (&P)：",
                WS_CHILD | WS_VISIBLE,
                35, 412, 95, 20, hWnd, (HMENU)0,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hEdtPath = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                135, 410, 310, 24, hWnd, (HMENU)IDC_EDT_PATH,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hBtnBrowse = CreateWindowExW(0, L"BUTTON", L"瀏覽 (&B)...",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                135, 444, 95, 28, hWnd, (HMENU)IDC_BTN_BROWSE,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hBtnTest = CreateWindowExW(0, L"BUTTON", L"試聽 (&T)",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                240, 444, 95, 28, hWnd, (HMENU)IDC_BTN_TEST,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hBtnReset = CreateWindowExW(0, L"BUTTON", L"恢復預設 (&R)",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                345, 444, 100, 28, hWnd, (HMENU)IDC_BTN_RESET,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            HWND hLblHint = CreateWindowExW(0, L"STATIC",
                L"提示：支援任何 .wav 或 .mp3 音效檔。可按瀏覽選取喜愛的聲音。",
                WS_CHILD | WS_VISIBLE,
                35, 486, 410, 48, hWnd, (HMENU)0,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hBtnOpenLog = CreateWindowExW(0, L"BUTTON", L"開啟紀錄檔 (&O)...",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                25, 562, 130, 32, hWnd, (HMENU)IDC_BTN_OPENLOG,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hBtnOk = CreateWindowExW(0, L"BUTTON", L"確定儲存 (&D)",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                260, 562, 95, 32, hWnd, (HMENU)IDOK,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hBtnCancel = CreateWindowExW(0, L"BUTTON", L"取消",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                365, 562, 95, 32, hWnd, (HMENU)IDCANCEL,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            // Apply fonts
            HWND controls[] = {
                g_hChkSound, g_hChkSpeech, g_hChkReadTyping, g_hChkAutoStart, g_hChkLogging,
                g_hChkAutoUpdate,
                g_hLblBrailleStatus, g_hBtnCalibrate, g_hBtnCheckUpdate,
                hLblMode, g_hCmbDefaultMode,
                hLblBrowseAction, g_hCmbBrowseAction,
                hLblSwitchMode, g_hCmbSwitchMode,
                hLblSrProfile, g_hCmbSrProfile,
                hGroup, hLblEvent, g_hCmbEvent, hLblPath, g_hEdtPath,
                g_hBtnBrowse, g_hBtnTest, g_hBtnReset, hLblHint,
                g_hBtnOpenLog, g_hBtnOk, g_hBtnCancel
            };
            for (HWND hCtrl : controls) {
                if (hCtrl) SendMessageW(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);
            }

            // Populate Default Mode combobox
            SendMessageW(g_hCmbDefaultMode, CB_ADDSTRING, 0, (LPARAM)L"中文點字模式 (預設)");
            SendMessageW(g_hCmbDefaultMode, CB_ADDSTRING, 0, (LPARAM)L"英文點字模式");
            bool defEng = Settings::Instance().IsDefaultEnglishMode();
            SendMessageW(g_hCmbDefaultMode, CB_SETCURSEL, defEng ? 1 : 0, 0);

            // Populate Browse Mode Behavior combobox
            SendMessageW(g_hCmbBrowseAction, CB_ADDSTRING, 0, (LPARAM)L"維持點字輸入（不自動切換）");
            SendMessageW(g_hCmbBrowseAction, CB_ADDSTRING, 0, (LPARAM)L"自動釋放點字（切回一般鍵盤）");
            SendMessageW(g_hCmbBrowseAction, CB_ADDSTRING, 0, (LPARAM)L"點字單鍵導航（NVDA / 朗讀程式）");
            SendMessageW(g_hCmbBrowseAction, CB_SETCURSEL, Settings::Instance().GetBrowseModeAction(), 0);

            // Populate Browse/Edit Switch Mode combobox
            SendMessageW(g_hCmbSwitchMode, CB_ADDSTRING, 0, (LPARAM)L"自動偵測＋手動切換（預設）");
            SendMessageW(g_hCmbSwitchMode, CB_ADDSTRING, 0, (LPARAM)L"到編輯區按 Enter 或切換鍵才進編輯");
            SendMessageW(g_hCmbSwitchMode, CB_ADDSTRING, 0, (LPARAM)L"純手動切換（不自動偵測）");
            SendMessageW(g_hCmbSwitchMode, CB_SETCURSEL, Settings::Instance().GetBrowseSwitchMode(), 0);

            // Populate Screen Reader Profile combobox
            SendMessageW(g_hCmbSrProfile, CB_ADDSTRING, 0, (LPARAM)L"自動偵測 (NVDA / 朗讀程式)");
            SendMessageW(g_hCmbSrProfile, CB_ADDSTRING, 0, (LPARAM)L"強制 NVDA 導航鍵位");
            SendMessageW(g_hCmbSrProfile, CB_ADDSTRING, 0, (LPARAM)L"強制 Windows 朗讀程式 (Narrator)");
            SendMessageW(g_hCmbSrProfile, CB_SETCURSEL, Settings::Instance().GetScreenReaderProfile(), 0);

            // Populate Sound Event combobox
            for (int i = 0; i < (int)SoundType::Count; ++i) {
                std::wstring name = SoundPlayer::Instance().GetEventName((SoundType)i);
                SendMessageW(g_hCmbEvent, CB_ADDSTRING, 0, (LPARAM)name.c_str());
            }
            SendMessageW(g_hCmbEvent, CB_SETCURSEL, 0, 0);
            SetWindowTextW(g_hEdtPath, s_soundPaths[0].c_str());

            // Load initial states
            bool soundOn = Settings::Instance().IsSoundEnabled();
            SendMessageW(g_hChkSound, BM_SETCHECK, soundOn ? BST_CHECKED : BST_UNCHECKED, 0);

            bool speechOn = Settings::Instance().IsSpeechEnabled();
            SendMessageW(g_hChkSpeech, BM_SETCHECK, speechOn ? BST_CHECKED : BST_UNCHECKED, 0);

            bool readTypingOn = Settings::Instance().IsReadTypingEnabled();
            SendMessageW(g_hChkReadTyping, BM_SETCHECK, readTypingOn ? BST_CHECKED : BST_UNCHECKED, 0);

            bool autoStart = Settings::Instance().IsAutoStartEnabled();
            SendMessageW(g_hChkAutoStart, BM_SETCHECK, autoStart ? BST_CHECKED : BST_UNCHECKED, 0);

            bool logging = Settings::Instance().IsLogEnabled();
            SendMessageW(g_hChkLogging, BM_SETCHECK, logging ? BST_CHECKED : BST_UNCHECKED, 0);

            bool autoUpdate = Settings::Instance().IsAutoUpdateCheckEnabled();
            SendMessageW(g_hChkAutoUpdate, BM_SETCHECK, autoUpdate ? BST_CHECKED : BST_UNCHECKED, 0);

            UpdateBrailleStatusLabel();

            SetFocus(g_hChkSound);
            return 0;
        }

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);

            if (id == IDC_CMB_EVENT && code == CBN_SELCHANGE) {
                SaveCurrentSoundEdit();
                int idx = (int)SendMessageW(g_hCmbEvent, CB_GETCURSEL, 0, 0);
                if (idx >= 0 && idx < (int)SoundType::Count) {
                    s_currentEventIndex = idx;
                    SetWindowTextW(g_hEdtPath, s_soundPaths[idx].c_str());
                }
                return 0;
            }

            if (id == IDC_BTN_BROWSE) {
                wchar_t fileBuf[MAX_PATH] = { 0 };
                OPENFILENAMEW ofn = { sizeof(OPENFILENAMEW) };
                ofn.hwndOwner = hWnd;
                ofn.lpstrFilter = L"音訊檔案 (*.wav;*.mp3;*.wma)\0*.wav;*.mp3;*.wma\0所有檔案 (*.*)\0*.*\0";
                ofn.lpstrFile = fileBuf;
                ofn.nMaxFile = MAX_PATH;
                ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
                if (GetOpenFileNameW(&ofn)) {
                    s_soundPaths[s_currentEventIndex] = fileBuf;
                    SetWindowTextW(g_hEdtPath, fileBuf);
                }
                return 0;
            }

            if (id == IDC_BTN_TEST) {
                SaveCurrentSoundEdit();
                std::wstring testPath = s_soundPaths[s_currentEventIndex];
                if (testPath.empty()) {
                    testPath = SoundPlayer::Instance().GetDefaultFilename((SoundType)s_currentEventIndex);
                }
                // Try resolving path
                std::wstring resolved = testPath;
                if (GetFileAttributesW(resolved.c_str()) == INVALID_FILE_ATTRIBUTES) {
                    std::wstring p1 = Settings::Instance().GetExeDir() + L"\\sounds\\" + testPath;
                    if (GetFileAttributesW(p1.c_str()) != INVALID_FILE_ATTRIBUTES) {
                        resolved = p1;
                    } else {
                        std::wstring p2 = Settings::Instance().GetExeDir() + L"\\" + testPath;
                        if (GetFileAttributesW(p2.c_str()) != INVALID_FILE_ATTRIBUTES) {
                            resolved = p2;
                        }
                    }
                }
                SoundPlayer::Instance().PlayFile(resolved);
                return 0;
            }

            if (id == IDC_BTN_RESET) {
                std::wstring defName = SoundPlayer::Instance().GetDefaultFilename((SoundType)s_currentEventIndex);
                s_soundPaths[s_currentEventIndex] = defName;
                SetWindowTextW(g_hEdtPath, defName.c_str());
                return 0;
            }

            if (id == IDC_BTN_OPENLOG) {
                std::wstring logPath = Logger::Instance().GetLogFilePath();
                ShellExecuteW(hWnd, L"open", logPath.c_str(), NULL, NULL, SW_SHOW);
                return 0;
            }

            if (id == IDC_BTN_CALIBRATE) {
                BrailleCalibrationDialog::Show(hWnd);
                UpdateBrailleStatusLabel();
                SetFocus(g_hBtnCalibrate);
                return 0;
            }

            if (id == IDC_BTN_CHECK_UPDATE) {
                HWND hMain = FindWindowW(L"BKeyStandaloneWindowClass", NULL);
                if (hMain) {
                    PostMessageW(hMain, WM_APP_CHECK_UPDATE_MANUAL, 0, 0);
                }
                return 0;
            }

            if (id == IDOK) {
                SaveCurrentSoundEdit();

                bool newSound = (SendMessageW(g_hChkSound, BM_GETCHECK, 0, 0) == BST_CHECKED);
                bool newSpeech = (SendMessageW(g_hChkSpeech, BM_GETCHECK, 0, 0) == BST_CHECKED);
                bool newReadTyping = (SendMessageW(g_hChkReadTyping, BM_GETCHECK, 0, 0) == BST_CHECKED);
                bool newAutoStart = (SendMessageW(g_hChkAutoStart, BM_GETCHECK, 0, 0) == BST_CHECKED);
                bool newLogging = (SendMessageW(g_hChkLogging, BM_GETCHECK, 0, 0) == BST_CHECKED);
                bool newAutoUpdate = (SendMessageW(g_hChkAutoUpdate, BM_GETCHECK, 0, 0) == BST_CHECKED);
                bool newDefEng = (SendMessageW(g_hCmbDefaultMode, CB_GETCURSEL, 0, 0) == 1);
                int newBrowseAction = (int)SendMessageW(g_hCmbBrowseAction, CB_GETCURSEL, 0, 0);
                int newSwitchMode = (int)SendMessageW(g_hCmbSwitchMode, CB_GETCURSEL, 0, 0);
                int newSrProfile = (int)SendMessageW(g_hCmbSrProfile, CB_GETCURSEL, 0, 0);
                if (newBrowseAction < 0 || newBrowseAction > 2) newBrowseAction = 2;
                if (newSwitchMode < 0 || newSwitchMode > 2) newSwitchMode = 0;
                if (newSrProfile < 0 || newSrProfile > 2) newSrProfile = 0;

                Settings::Instance().SetSoundEnabled(newSound);
                Settings::Instance().SetSpeechEnabled(newSpeech);
                Settings::Instance().SetReadTypingEnabled(newReadTyping);
                bool autoStartOk = Settings::Instance().SetAutoStart(newAutoStart);
                Settings::Instance().SetLogEnabled(newLogging);
                Settings::Instance().SetAutoUpdateCheckEnabled(newAutoUpdate);
                if (!autoStartOk) {
                    MessageBoxW(hWnd, L"無法更新開機自動啟動排程，請確認 WinBraille 是以系統管理員身分執行。", L"提示", MB_OK | MB_ICONWARNING);
                }
                BrailleDeviceDetector::Instance().RequestAsyncRefresh();
                BrailleDisplayBridge::Instance().Reset();
                Settings::Instance().SetDefaultEnglishMode(newDefEng);
                Settings::Instance().SetBrowseModeAction(newBrowseAction);
                Settings::Instance().SetBrowseSwitchMode(newSwitchMode);
                Settings::Instance().SetScreenReaderProfile(newSrProfile);
                ScreenReaderContext::Instance().OnSettingsChanged();
                Logger::Instance().SetEnabled(newLogging);

                for (int i = 0; i < (int)SoundType::Count; ++i) {
                    Settings::Instance().SetSoundPath(i, s_soundPaths[i]);
                }

                Logger::Instance().LogFormat("CONFIG", "Settings updated: Sound=%d, Speech=%d, AutoStart=%d, Logging=%d, DefaultEng=%d, BrowseAction=%d, SwitchMode=%d, SRProfile=%d",
                                             newSound, newSpeech, newAutoStart, newLogging, newDefEng, newBrowseAction, newSwitchMode, newSrProfile);

                if (newSpeech) {
                    SpeechAnnouncer::Instance().Speak(L"設定已儲存");
                } else if (newSound) {
                    SoundPlayer::Instance().Play(SoundType::Success);
                }

                DestroyWindow(hWnd);
                return 0;
            }

            if (id == IDCANCEL) {
                DestroyWindow(hWnd);
                return 0;
            }
            break;
        }

        case WM_CLOSE:
            DestroyWindow(hWnd);
            return 0;

        case WM_DESTROY:
            g_dlgRunning = false;
            g_hDlg = NULL;
            return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

void SettingsDialog::Show(HWND hParent) {
    if (g_hDlg && IsWindow(g_hDlg)) {
        SetForegroundWindow(g_hDlg);
        return;
    }

    HINSTANCE hInst = GetModuleHandleW(NULL);
    const wchar_t* CLASS_NAME = L"BKeySettingsWindowClass";

    static bool classRegistered = false;
    if (!classRegistered) {
        WNDCLASSEXW wc = { sizeof(WNDCLASSEXW) };
        wc.lpfnWndProc = SettingsDlgProc;
        wc.hInstance = hInst;
        wc.lpszClassName = CLASS_NAME;
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        RegisterClassExW(&wc);
        classRegistered = true;
    }

    if (Settings::Instance().IsSpeechEnabled()) {
        SpeechAnnouncer::Instance().Speak(L"開啟設定視窗");
    } else if (Settings::Instance().IsSoundEnabled()) {
        SoundPlayer::Instance().Play(SoundType::TurnOn);
    }

    int width = 500;
    int height = 654;
    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);
    int x = (screenW - width) / 2;
    int y = (screenH - height) / 2;

    g_hDlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
        CLASS_NAME,
        L"WinBraille - 系統設定",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        x, y, width, height,
        hParent, NULL, hInst, NULL
    );

    if (!g_hDlg) return;

    ShowWindow(g_hDlg, SW_SHOW);
    UpdateWindow(g_hDlg);
    SetForegroundWindow(g_hDlg);

    g_dlgRunning = true;
    MSG msg;
    while (g_dlgRunning && GetMessageW(&msg, NULL, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            PostMessageW(g_hDlg, WM_COMMAND, IDCANCEL, 0);
            continue;
        }
        if (g_hDlg && IsDialogMessageW(g_hDlg, &msg)) {
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

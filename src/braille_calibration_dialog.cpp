#include "braille_calibration_dialog.h"
#include "braille_display_bridge.h"
#include "braille_device_detector.h"
#include "settings.h"
#include "sound_player.h"
#include "speech_announcer.h"
#include "logger.h"
#include <string>
#include <vector>
#include <unordered_map>
#include <mutex>
#include <fstream>
#include <cstdio>

#define IDC_LBL_ADMIN     301
#define IDC_EDT_STATUS    302
#define IDC_BTN_RESTART   303
#define IDC_BTN_SKIP      304
#define IDC_BTN_EXPORT    305
#define IDC_BTN_FINISH    306

#define WM_APP_CALIB_UPDATE (WM_APP + 10)

struct DiagEventRecord {
    ULONGLONG tickMs;
    WPARAM wParam;
    DWORD vkCode;
    DWORD scanCode;
    DWORD flags;
    wchar_t decodedChar;
    bool hasDotMask;
    unsigned char dotMask;
    int stepAtEvent;
};

static HWND g_hCalibDlg = NULL;
static HWND g_hLblAdmin = NULL;
static HWND g_hEdtStatus = NULL;
static bool g_calibRunning = false;

static std::mutex g_calibMutex;
static int g_calibStep = 0; // 0: Dot1, 1: Dot1+2, 2: Backspace/Dot7, 3: Enter/Dot8, 4: Done
static std::wstring g_transportMode = L"尚未偵測";
static std::wstring g_lastFeedback = L"等待點顯器輸入...";
static DWORD g_detectedBackspaceVk = VK_BACK;
static DWORD g_detectedEnterVk = VK_RETURN;
static bool g_calibShiftDown = false;
static std::unordered_map<wchar_t, int> g_calibEatenPackets;
static std::unordered_map<DWORD, int> g_calibEatenVks;
static std::vector<DiagEventRecord> g_diagEvents;
static bool g_isAdminProcess = false;

static bool CheckIsProcessElevated() {
    HANDLE hToken = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        return false;
    }
    TOKEN_ELEVATION elevation = {};
    DWORD dwSize = 0;
    bool elevated = false;
    if (GetTokenInformation(hToken, TokenElevation, &elevation, sizeof(elevation), &dwSize)) {
        elevated = (elevation.TokenIsElevated != 0);
    }
    CloseHandle(hToken);
    return elevated;
}

static std::wstring FormatStepText() {
    std::lock_guard<std::mutex> lock(g_calibMutex);
    std::wstring text;
    text += L"【點字顯示器跨報讀軟體校準精靈（JAWS / NVDA / 講述人）】\r\n";
    text += L"前置需求：請先在您的報讀軟體中，將「點字輸入表」切為「英文（美國）8 點電腦點字」。\r\n";
    text += L"提示：精靈視窗開啟期間，您可以用一般鍵盤 Tab / Enter / Esc 操作按鈕。\r\n\r\n";

    switch (g_calibStep) {
        case 0:
            text += L"▶ 目前步驟 1 / 4：請在點字顯示器按「點 1」\r\n";
            text += L"   （預期收到電腦點字 'a' 或 Unicode U+2801）\r\n";
            break;
        case 1:
            text += L"▶ 目前步驟 2 / 4：請在點字顯示器同時按「點 1 + 點 2」\r\n";
            text += L"   （預期收到電腦點字 'b' 或 Unicode U+2803）\r\n";
            break;
        case 2:
            text += L"▶ 目前步驟 3 / 4：請在點字顯示器按「退格鍵 / 點 7」\r\n";
            text += L"   （預期收到 Backspace 或 U+2840 / 0x08）\r\n";
            break;
        case 3:
            text += L"▶ 目前步驟 4 / 4：請在點字顯示器按「Enter 鍵 / 點 8」\r\n";
            text += L"   （預期收到 Enter 或 U+2880 / 0x0D）\r\n";
            break;
        default:
            text += L"✔ 校準完成 (4 / 4)！\r\n";
            text += L"   請按「儲存校準結果並完成」，並確保按 Ctrl+Alt+6 已啟用點字輸入；\r\n";
            text += L"   在點顯器上快速連按兩下「點 4+5+7 (^ )」或按實體 Shift 可切換中英文。\r\n";
            break;
    }

    text += L"\r\n偵測傳輸路徑：" + g_transportMode + L"\r\n";

    wchar_t vkBuf[128] = { 0 };
    swprintf_s(vkBuf, L"已校準控制鍵：退格 VK=0x%02lX，Enter VK=0x%02lX\r\n",
               g_detectedBackspaceVk, g_detectedEnterVk);
    text += vkBuf;

    text += L"最近一次偵測：" + g_lastFeedback;
    return text;
}

static void RefreshCalibrationUI(bool playStepCue, bool successCue) {
    if (!g_hEdtStatus) return;
    std::wstring txt = FormatStepText();
    SetWindowTextW(g_hEdtStatus, txt.c_str());

    if (playStepCue) {
        if (Settings::Instance().IsSoundEnabled()) {
            SoundPlayer::Instance().Play(successCue ? SoundType::Success : SoundType::Error);
        }
        if (Settings::Instance().IsSpeechEnabled()) {
            std::lock_guard<std::mutex> lock(g_calibMutex);
            if (g_calibStep == 1) SpeechAnnouncer::Instance().Speak(L"步驟 1 通過，請按點 1 加點 2");
            else if (g_calibStep == 2) SpeechAnnouncer::Instance().Speak(L"步驟 2 通過，請按退格鍵或點 7");
            else if (g_calibStep == 3) SpeechAnnouncer::Instance().Speak(L"步驟 3 通過，請按 Enter 或點 8");
            else if (g_calibStep >= 4) SpeechAnnouncer::Instance().Speak(L"點字顯示器校準完成");
        }
    }
}

static void ResetCalibrationState() {
    std::lock_guard<std::mutex> lock(g_calibMutex);
    g_calibStep = 0;
    g_transportMode = L"尚未偵測";
    g_lastFeedback = L"等待點顯器按「點 1」...";
    g_detectedBackspaceVk = Settings::Instance().GetCalibratedBackspaceVk();
    g_detectedEnterVk = Settings::Instance().GetCalibratedEnterVk();
    g_calibShiftDown = false;
    g_calibEatenPackets.clear();
    g_calibEatenVks.clear();
}

static std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int needed = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string out(needed, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &out[0], needed, NULL, NULL);
    return out;
}

static bool ExportDiagLog(std::wstring& outPath) {
    outPath = Settings::Instance().GetExeDir() + L"\\braille_diag.log";
    std::vector<DiagEventRecord> snapshot;
    bool isAdmin = false;
    std::wstring transport;
    DWORD bsVk = VK_BACK;
    DWORD entVk = VK_RETURN;
    {
        std::lock_guard<std::mutex> lock(g_calibMutex);
        snapshot = g_diagEvents;
        isAdmin = g_isAdminProcess;
        transport = g_transportMode;
        bsVk = g_detectedBackspaceVk;
        entVk = g_detectedEnterVk;
    }

    std::ofstream f(outPath.c_str(), std::ios::binary | std::ios::trunc);
    if (!f.is_open()) return false;

    // UTF-8 BOM for Notepad / NVDA friendliness
    const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };
    f.write((const char*)bom, 3);

    char header[512] = {};
    snprintf(header, sizeof(header),
             "=== WinBraille Braille Display Diagnostic Log ===\r\n"
             "AdminElevated=%d\r\n"
             "Transport=%s\r\n"
             "CalibratedBackspaceVk=0x%02lX\r\n"
             "CalibratedEnterVk=0x%02lX\r\n"
             "EventCount=%zu\r\n\r\n",
             isAdmin ? 1 : 0,
             WideToUtf8(transport).c_str(),
             bsVk,
             entVk,
             snapshot.size());
    f << header;

    for (size_t i = 0; i < snapshot.size(); ++i) {
        const auto& e = snapshot[i];
        char line[512] = {};
        snprintf(line, sizeof(line),
                 "[%zu] tick=%llu wParam=0x%llX vk=0x%02lX scan=0x%04lX flags=0x%02lX step=%d char=U+%04X hasMask=%d dotMask=0x%02X\r\n",
                 i + 1,
                 (unsigned long long)e.tickMs,
                 (unsigned long long)e.wParam,
                 e.vkCode,
                 e.scanCode,
                 e.flags,
                 e.stepAtEvent,
                 (unsigned int)e.decodedChar,
                 e.hasDotMask ? 1 : 0,
                 (unsigned int)e.dotMask);
        f << line;
    }
    f.close();
    return true;
}

bool BrailleCalibrationDialog::IsActive() {
    return g_calibRunning && g_hCalibDlg && IsWindow(g_hCalibDlg);
}

bool BrailleCalibrationDialog::OnHookKeyEvent(WPARAM wParam, const KBDLLHOOKSTRUCT* pKbd) {
    if (!IsActive() || !pKbd) return false;

    const bool isKeyDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
    const bool isKeyUp   = (wParam == WM_KEYUP   || wParam == WM_SYSKEYUP);
    if (!isKeyDown && !isKeyUp) return false;

    const DWORD vk = pKbd->vkCode;
    bool shouldEat = false;
    bool stepMatched = false;

    {
        std::lock_guard<std::mutex> lock(g_calibMutex);

        if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT) {
            g_calibShiftDown = isKeyDown;
            return false;
        }

        if (vk == VK_PACKET) {
            wchar_t ch = static_cast<wchar_t>(pKbd->scanCode);
            if (isKeyUp) {
                auto it = g_calibEatenPackets.find(ch);
                if (it != g_calibEatenPackets.end() && it->second > 0) {
                    if (--(it->second) <= 0) g_calibEatenPackets.erase(it);
                    return true;
                }
                return false;
            }

            unsigned char dotMask = 0;
            bool hasMask = BrailleDisplayBridge::DecodeCharToDotMask(ch, dotMask);
            g_diagEvents.push_back({
                GetTickCount64(), wParam, vk, pKbd->scanCode, pKbd->flags,
                ch, hasMask, dotMask, g_calibStep
            });
            g_transportMode = L"VK_PACKET (Unicode 注入，常見於 NVDA / 現代報讀軟體)";

            if (g_calibStep == 0) {
                if (hasMask && dotMask == 0x01) {
                    g_calibStep = 1;
                    g_lastFeedback = L"步驟 1 通過！收到點 1 (dotMask=0x01)。請接著同時按「點 1 + 點 2」。";
                    stepMatched = true;
                } else {
                    wchar_t msg[256] = {};
                    swprintf_s(msg, L"收到非預期字元 (U+%04X, dotMask=0x%02X)。請確認報讀軟體點字輸入表已切換為「英文美國 8 點電腦點字」。",
                               (unsigned int)ch, (unsigned int)dotMask);
                    g_lastFeedback = msg;
                }
            } else if (g_calibStep == 1) {
                if (hasMask && dotMask == 0x03) {
                    g_calibStep = 2;
                    g_lastFeedback = L"步驟 2 通過！收到點 1+2 (dotMask=0x03)。請接著按「退格鍵 / 點 7」。";
                    stepMatched = true;
                } else {
                    wchar_t msg[256] = {};
                    swprintf_s(msg, L"步驟 2 收到 U+%04X (dotMask=0x%02X)，非預期的點 1+2 ('b')。請再試一次。",
                               (unsigned int)ch, (unsigned int)dotMask);
                    g_lastFeedback = msg;
                }
            } else if (g_calibStep == 2) {
                if (ch == 0x08 || ch == 0x2840 || (hasMask && dotMask == 0x40)) {
                    g_calibStep = 3;
                    g_lastFeedback = L"步驟 3 通過！收到退格鍵 / 點 7。請接著按「Enter 鍵 / 點 8」。";
                    stepMatched = true;
                } else {
                    wchar_t msg[256] = {};
                    swprintf_s(msg, L"步驟 3 收到 U+%04X，未偵測到退格/點 7。若該機型無獨立點 7，可按「略過目前步驟」。",
                               (unsigned int)ch);
                    g_lastFeedback = msg;
                }
            } else if (g_calibStep == 3) {
                if (ch == 0x0D || ch == 0x2880 || (hasMask && dotMask == 0x80)) {
                    g_calibStep = 4;
                    g_lastFeedback = L"步驟 4 通過！全部校準完成，請按「儲存校準結果並完成」。";
                    stepMatched = true;
                } else {
                    wchar_t msg[256] = {};
                    swprintf_s(msg, L"步驟 4 收到 U+%04X，未偵測到 Enter/點 8。", (unsigned int)ch);
                    g_lastFeedback = msg;
                }
            }

            g_calibEatenPackets[ch]++;
            shouldEat = true;
        } else {
            if (isKeyUp) {
                auto it = g_calibEatenVks.find(vk);
                if (it != g_calibEatenVks.end() && it->second > 0) {
                    if (--(it->second) <= 0) g_calibEatenVks.erase(it);
                    return true;
                }
                return false;
            }

            wchar_t ch = BrailleDisplayBridge::UsVirtualKeyToAscii(vk, g_calibShiftDown);
            unsigned char dotMask = 0;
            bool hasMask = (ch != 0) && BrailleDisplayBridge::DecodeCharToDotMask(ch, dotMask);
            g_diagEvents.push_back({
                GetTickCount64(), wParam, vk, pKbd->scanCode, pKbd->flags,
                ch, hasMask, dotMask, g_calibStep
            });
            g_transportMode = L"標準虛擬鍵 (VirtualKey 注入，常見於 JAWS / 講述人)";

            if (g_calibStep == 0) {
                if (hasMask && dotMask == 0x01) {
                    g_calibStep = 1;
                    g_lastFeedback = L"步驟 1 通過！收到虛擬鍵 'a' (點 1)。請接著同時按「點 1 + 點 2」。";
                    stepMatched = true;
                } else {
                    wchar_t msg[256] = {};
                    swprintf_s(msg, L"收到非預期虛擬鍵 VK=0x%02lX ('%lc')。請確認報讀軟體點字輸入表為「英文美國 8 點電腦點字」。",
                               vk, ch ? ch : L'?');
                    g_lastFeedback = msg;
                }
            } else if (g_calibStep == 1) {
                if (hasMask && dotMask == 0x03) {
                    g_calibStep = 2;
                    g_lastFeedback = L"步驟 2 通過！收到點 1+2 ('b')。請接著按「退格鍵 / 點 7」。";
                    stepMatched = true;
                } else {
                    wchar_t msg[256] = {};
                    swprintf_s(msg, L"步驟 2 收到 VK=0x%02lX (dotMask=0x%02X)，請同時按點 1+2。",
                               vk, (unsigned int)dotMask);
                    g_lastFeedback = msg;
                }
            } else if (g_calibStep == 2) {
                // Accept VK_BACK or any non-alphanumeric hardware control VK as calibrated Backspace
                if (vk == VK_BACK || (vk != VK_SHIFT && vk != VK_CONTROL && vk != VK_MENU && vk != VK_SPACE && vk != VK_RETURN && !hasMask)) {
                    g_detectedBackspaceVk = vk;
                    g_calibStep = 3;
                    wchar_t msg[256] = {};
                    swprintf_s(msg, L"步驟 3 通過！已記錄退格鍵 VK=0x%02lX。請接著按「Enter 鍵 / 點 8」。", vk);
                    g_lastFeedback = msg;
                    stepMatched = true;
                } else {
                    wchar_t msg[256] = {};
                    swprintf_s(msg, L"步驟 3 收到 VK=0x%02lX ('%lc')，請按退格鍵或點 7。", vk, ch ? ch : L'?');
                    g_lastFeedback = msg;
                }
            } else if (g_calibStep == 3) {
                if (vk == VK_RETURN || (vk != VK_SHIFT && vk != VK_CONTROL && vk != VK_MENU && vk != VK_SPACE && vk != g_detectedBackspaceVk && !hasMask)) {
                    g_detectedEnterVk = vk;
                    g_calibStep = 4;
                    wchar_t msg[256] = {};
                    swprintf_s(msg, L"步驟 4 通過！已記錄 Enter 鍵 VK=0x%02lX。校準完成！", vk);
                    g_lastFeedback = msg;
                    stepMatched = true;
                } else {
                    wchar_t msg[256] = {};
                    swprintf_s(msg, L"步驟 4 收到 VK=0x%02lX ('%lc')，請按 Enter 鍵或點 8。", vk, ch ? ch : L'?');
                    g_lastFeedback = msg;
                }
            }

            g_calibEatenVks[vk]++;
            shouldEat = true;
        }
    }

    if (g_hCalibDlg) {
        PostMessageW(g_hCalibDlg, WM_APP_CALIB_UPDATE, stepMatched ? 1 : 0, 0);
    }
    return shouldEat;
}

static LRESULT CALLBACK CalibDlgProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    HFONT hFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);

    switch (msg) {
        case WM_CREATE: {
            g_isAdminProcess = CheckIsProcessElevated();
            ResetCalibrationState();
            {
                std::lock_guard<std::mutex> lock(g_calibMutex);
                g_diagEvents.clear();
            }

            std::wstring adminText = g_isAdminProcess
                ? L"目前權限：系統管理員 (可跨權限攔截 JAWS / NVDA / 講述人按鍵)"
                : L"目前權限：一般使用者 (若報讀軟體無反應，請改以「系統管理員身分」執行 WinBraille)";

            g_hLblAdmin = CreateWindowExW(0, L"STATIC", adminText.c_str(),
                WS_CHILD | WS_VISIBLE,
                20, 14, 520, 34, hWnd, (HMENU)IDC_LBL_ADMIN,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            g_hEdtStatus = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                20, 56, 520, 220, hWnd, (HMENU)IDC_EDT_STATUS,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            HWND hBtnRestart = CreateWindowExW(0, L"BUTTON", L"重新開始 (&R)",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                20, 290, 110, 32, hWnd, (HMENU)IDC_BTN_RESTART,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            HWND hBtnSkip = CreateWindowExW(0, L"BUTTON", L"略過目前步驟 (&S)",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                140, 290, 130, 32, hWnd, (HMENU)IDC_BTN_SKIP,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            HWND hBtnExport = CreateWindowExW(0, L"BUTTON", L"匯出診斷紀錄檔 (&E)...",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                280, 290, 150, 32, hWnd, (HMENU)IDC_BTN_EXPORT,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            HWND hBtnFinish = CreateWindowExW(0, L"BUTTON", L"儲存校準結果並完成 (&F)",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                20, 336, 220, 34, hWnd, (HMENU)IDC_BTN_FINISH,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            HWND hBtnClose = CreateWindowExW(0, L"BUTTON", L"關閉 (Esc)",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                440, 336, 100, 34, hWnd, (HMENU)IDCANCEL,
                ((LPCREATESTRUCT)lParam)->hInstance, NULL);

            HWND ctrls[] = { g_hLblAdmin, g_hEdtStatus, hBtnRestart, hBtnSkip, hBtnExport, hBtnFinish, hBtnClose };
            for (HWND c : ctrls) {
                if (c) SendMessageW(c, WM_SETFONT, (WPARAM)hFont, TRUE);
            }

            RefreshCalibrationUI(false, false);
            SetFocus(g_hEdtStatus);
            return 0;
        }

        case WM_APP_CALIB_UPDATE:
            RefreshCalibrationUI(true, wParam != 0);
            return 0;

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            if (id == IDC_BTN_RESTART) {
                ResetCalibrationState();
                RefreshCalibrationUI(false, false);
                SetFocus(g_hEdtStatus);
                return 0;
            }
            if (id == IDC_BTN_SKIP) {
                {
                    std::lock_guard<std::mutex> lock(g_calibMutex);
                    if (g_calibStep < 4) {
                        g_calibStep++;
                        g_lastFeedback = L"已略過上一個步驟。";
                    }
                }
                RefreshCalibrationUI(true, true);
                return 0;
            }
            if (id == IDC_BTN_EXPORT) {
                std::wstring outPath;
                if (ExportDiagLog(outPath)) {
                    std::wstring msg = L"已匯出點顯器診斷紀錄至：\n" + outPath;
                    MessageBoxW(hWnd, msg.c_str(), L"匯出成功", MB_OK | MB_ICONINFORMATION);
                } else {
                    MessageBoxW(hWnd, L"無法寫入診斷紀錄檔，請確認程式目錄是否具備寫入權限。", L"匯出失敗", MB_OK | MB_ICONERROR);
                }
                return 0;
            }
            if (id == IDC_BTN_FINISH) {
                DWORD bsVk = VK_BACK;
                DWORD entVk = VK_RETURN;
                {
                    std::lock_guard<std::mutex> lock(g_calibMutex);
                    bsVk = g_detectedBackspaceVk;
                    entVk = g_detectedEnterVk;
                }
                Settings::Instance().SetCalibratedBackspaceVk(bsVk);
                Settings::Instance().SetCalibratedEnterVk(entVk);
                Settings::Instance().SetBrailleDisplayFallbackEnabled(false);
                bool autoFound = BrailleDeviceDetector::Instance().Refresh();
                if (!autoFound) {
                    Settings::Instance().SetBrailleDisplayFallbackEnabled(true);
                    BrailleDeviceDetector::Instance().Refresh();
                }
                BrailleDisplayBridge::Instance().Reset();
                Logger::Instance().LogFormat("CALIB", "Calibration finished: AutoFound=%d, Fallback=%d, BackspaceVk=0x%02lX, EnterVk=0x%02lX",
                                             autoFound ? 1 : 0, autoFound ? 0 : 1, bsVk, entVk);
                if (Settings::Instance().IsSpeechEnabled()) {
                    SpeechAnnouncer::Instance().Speak(L"點字顯示器校準完成");
                } else if (Settings::Instance().IsSoundEnabled()) {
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
            g_calibRunning = false;
            g_hCalibDlg = NULL;
            g_hEdtStatus = NULL;
            g_hLblAdmin = NULL;
            return 0;
    }

    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

void BrailleCalibrationDialog::Show(HWND hParent) {
    if (g_hCalibDlg && IsWindow(g_hCalibDlg)) {
        SetForegroundWindow(g_hCalibDlg);
        return;
    }

    HINSTANCE hInst = GetModuleHandleW(NULL);
    const wchar_t* CLASS_NAME = L"WinBrailleCalibrationClass";

    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc = { sizeof(WNDCLASSEXW) };
        wc.lpfnWndProc = CalibDlgProc;
        wc.hInstance = hInst;
        wc.lpszClassName = CLASS_NAME;
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        RegisterClassExW(&wc);
        registered = true;
    }

    int width = 575;
    int height = 425;
    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);
    int x = (screenW - width) / 2;
    int y = (screenH - height) / 2;

    g_hCalibDlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
        CLASS_NAME,
        L"WinBraille - 點字顯示器校準精靈",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        x, y, width, height,
        hParent, NULL, hInst, NULL
    );

    if (!g_hCalibDlg) return;

    ShowWindow(g_hCalibDlg, SW_SHOW);
    UpdateWindow(g_hCalibDlg);
    SetForegroundWindow(g_hCalibDlg);

    g_calibRunning = true;
    MSG msg;
    while (g_calibRunning && GetMessageW(&msg, NULL, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            PostMessageW(g_hCalibDlg, WM_COMMAND, IDCANCEL, 0);
            continue;
        }
        if (g_hCalibDlg && IsDialogMessageW(g_hCalibDlg, &msg)) {
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

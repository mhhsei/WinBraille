#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <unordered_set>

#include "braille_engine.h"
#include "braille_display_bridge.h"
#include "braille_device_detector.h"
#include "braille_tables.h"
#include "settings.h"
#include "input_injector.h"
#include "sound_player.h"
#include "speech_announcer.h"
#include "audio_controller.h"
#include "logger.h"

// ============================================================================
// Spies & Stubs (isolating unit + hook loop tests from real audio/IME side effects)
// ============================================================================
struct TestSpy {
    std::wstring unicodeOut;
    std::vector<std::string> zhuyinCalls;
    std::vector<WORD> vkCalls;
    int errorSoundCount = 0;
    int shiftTapCount = 0;
    bool chineseImeActive = true;

    void Clear() {
        unicodeOut.clear();
        zhuyinCalls.clear();
        vkCalls.clear();
        errorSoundCount = 0;
        shiftTapCount = 0;
    }
};

static TestSpy g_spy;

Logger& Logger::Instance() {
    static Logger inst;
    return inst;
}
Logger::Logger() : m_enabled(false), m_file(nullptr) {}
Logger::~Logger() {}
void Logger::Init(const std::wstring&) {}
void Logger::SetEnabled(bool) {}
bool Logger::IsEnabled() const { return false; }
void Logger::Log(const std::string&, const std::string&) {}
void Logger::LogFormat(const std::string&, const char*, ...) {}

SoundPlayer& SoundPlayer::Instance() {
    static SoundPlayer inst;
    return inst;
}
void SoundPlayer::Init(const std::wstring&) {}
void SoundPlayer::SetEnabled(bool) {}
bool SoundPlayer::IsEnabled() const { return true; }
void SoundPlayer::Play(SoundType type) {
    if (type == SoundType::Error) g_spy.errorSoundCount++;
}
void SoundPlayer::PlayFile(const std::wstring&) {}
std::wstring SoundPlayer::GetDefaultFilename(SoundType) const { return L""; }
std::wstring SoundPlayer::GetEventName(SoundType) const { return L""; }
std::wstring SoundPlayer::ResolveSoundPath(SoundType) const { return L""; }

SpeechAnnouncer& SpeechAnnouncer::Instance() {
    static SpeechAnnouncer inst;
    return inst;
}
SpeechAnnouncer::SpeechAnnouncer() : m_pVoice(nullptr) {}
SpeechAnnouncer::~SpeechAnnouncer() {}
void SpeechAnnouncer::Init() {}
void SpeechAnnouncer::Cleanup() {}
void SpeechAnnouncer::Speak(const std::wstring&) {}

AudioController& AudioController::Instance() {
    static AudioController inst;
    return inst;
}
int AudioController::AdjustMasterVolume(float) { return 50; }
bool AudioController::ToggleMasterMute(bool& out) { out = false; return true; }
int AudioController::GetMasterVolume() { return 50; }
bool AudioController::IsMasterMuted() { return false; }
void AudioController::PlayPause() {}
void AudioController::NextTrack() {}
void AudioController::PrevTrack() {}

void InputInjector::SetPreInjectHook(void (*)()) {}
void InputInjector::EnsureHookOnTop() {}
void InputInjector::SendUnicode(const std::wstring& text) { g_spy.unicodeOut += text; }
void InputInjector::SendUnicode(wchar_t ch) { g_spy.unicodeOut.push_back(ch); }
void InputInjector::SendZhuyinKeys(const std::string& keys) { g_spy.zhuyinCalls.push_back(keys); }
void InputInjector::SendVirtualKey(WORD vk, bool) {
    g_spy.vkCalls.push_back(vk);
    if (vk == VK_SPACE) {
        g_spy.unicodeOut.push_back(L' ');
    }
}
bool InputInjector::IsChineseImeActive() { return g_spy.chineseImeActive; }
void InputInjector::EnsureChineseImeMode() { g_spy.chineseImeActive = true; }
void InputInjector::EnsureEnglishImeMode() { g_spy.chineseImeActive = false; }
void InputInjector::SendShiftTap() {
    g_spy.shiftTapCount++;
    g_spy.chineseImeActive = !g_spy.chineseImeActive;
}

// ============================================================================
// Test Helpers
// ============================================================================
static int g_passCount = 0;
static int g_failCount = 0;

#define CHECK(cond, msg) do { \
    if (cond) { \
        g_passCount++; \
    } else { \
        g_failCount++; \
        printf("[FAIL] %s (line %d)\n", (msg), __LINE__); \
    } \
} while (0)

static bool SimulateInjectedPacketTap(wchar_t ch, bool& outDownEaten, bool& outUpEaten) {
    KBDLLHOOKSTRUCT kbdDown = {};
    kbdDown.vkCode = VK_PACKET;
    kbdDown.scanCode = static_cast<DWORD>(ch);
    kbdDown.flags = LLKHF_INJECTED;
    outDownEaten = BrailleDisplayBridge::Instance().OnInjectedKeyEvent(WM_KEYDOWN, &kbdDown, BrailleEngine::Instance());

    KBDLLHOOKSTRUCT kbdUp = kbdDown;
    kbdUp.flags = LLKHF_INJECTED | LLKHF_UP;
    outUpEaten = BrailleDisplayBridge::Instance().OnInjectedKeyEvent(WM_KEYUP, &kbdUp, BrailleEngine::Instance());
    return outDownEaten;
}

static bool SimulateInjectedVkTap(DWORD vk, bool withShift) {
    if (withShift) {
        KBDLLHOOKSTRUCT shDown = {};
        shDown.vkCode = VK_LSHIFT;
        shDown.flags = LLKHF_INJECTED;
        BrailleDisplayBridge::Instance().OnInjectedKeyEvent(WM_KEYDOWN, &shDown, BrailleEngine::Instance());
    }

    KBDLLHOOKSTRUCT kDown = {};
    kDown.vkCode = vk;
    kDown.flags = LLKHF_INJECTED;
    bool downEaten = BrailleDisplayBridge::Instance().OnInjectedKeyEvent(WM_KEYDOWN, &kDown, BrailleEngine::Instance());

    KBDLLHOOKSTRUCT kUp = kDown;
    kUp.flags = LLKHF_INJECTED | LLKHF_UP;
    bool upEaten = BrailleDisplayBridge::Instance().OnInjectedKeyEvent(WM_KEYUP, &kUp, BrailleEngine::Instance());

    if (withShift) {
        KBDLLHOOKSTRUCT shUp = {};
        shUp.vkCode = VK_LSHIFT;
        shUp.flags = LLKHF_INJECTED | LLKHF_UP;
        BrailleDisplayBridge::Instance().OnInjectedKeyEvent(WM_KEYUP, &shUp, BrailleEngine::Instance());
    }
    return downEaten && upEaten;
}

// ============================================================================
// Suite 1: Bijective Reverse Lookup Verification
// ============================================================================
static void TestReverseLookup() {
    printf("=== Test 1: Bijective Reverse Lookup (95 ASCII + 256 Unicode Braille) ===\n");

    std::unordered_set<unsigned char> seenMasks;
    int asciiCount = 0;
    for (int mask = 0; mask < 128; ++mask) {
        unsigned char asciiVal = BRAILLE_ASCII_TABLE[mask];
        if (asciiVal >= 0x20 && asciiVal <= 0x7E) {
            asciiCount++;
            unsigned char decoded = 0xFF;
            bool ok = BrailleDisplayBridge::DecodeCharToDotMask(static_cast<wchar_t>(asciiVal), decoded);
            CHECK(ok, "DecodeCharToDotMask should succeed for printable ASCII in BRAILLE_ASCII_TABLE");
            CHECK(decoded == static_cast<unsigned char>(mask), "Decoded dotMask must match original mask");
            seenMasks.insert(decoded);
        }
    }
    CHECK(asciiCount == 95, "BRAILLE_ASCII_TABLE[0..127] should cover all 95 printable ASCII chars");
    CHECK(seenMasks.size() == 95, "All 95 decoded dotMasks must be collision-free");

    for (int mask = 0; mask < 256; ++mask) {
        wchar_t ub = static_cast<wchar_t>(0x2800 + mask);
        unsigned char decoded = 0;
        bool ok = BrailleDisplayBridge::DecodeCharToDotMask(ub, decoded);
        CHECK(ok && decoded == static_cast<unsigned char>(mask), "Unicode Braille U+2800..U+28FF must decode 1:1");
    }

    unsigned char dummy = 0;
    CHECK(!BrailleDisplayBridge::DecodeCharToDotMask(L'\x4E2D', dummy), "CJK char must not decode as braille");
    CHECK(!BrailleDisplayBridge::DecodeCharToDotMask(0x0007, dummy), "Control char must not decode as braille");
}

// ============================================================================
// Suite 2: VK_PACKET (NVDA / Modern Screen Readers)
// ============================================================================
static void TestVkPacketPath() {
    printf("=== Test 2: VK_PACKET Path (Chinese Zhuyin, Punctuation, English, Unicode Braille) ===\n");
    g_spy.Clear();
    BrailleDisplayBridge::Instance().Reset();
    BrailleEngine::Instance().SetEnabled(true);
    BrailleEngine::Instance().SetInputModeDirect(InputMode::Chinese);

    bool dE = false, uE = false;

    // Chinese syllable: '.' (ㄧㄤ) + '1' (二聲 ˊ) -> "u;6"
    CHECK(SimulateInjectedPacketTap(L'.', dE, uE) && dE && uE, "Packet '.' eaten");
    CHECK(SimulateInjectedPacketTap(L'1', dE, uE) && dE && uE, "Packet '1' eaten");
    CHECK(g_spy.zhuyinCalls.size() == 1 && g_spy.zhuyinCalls[0] == "u;6", "Chinese '.' + '1' -> 'u;6'");

    // Chinese 1st tone via Space: "o>" (ㄅㄚ) + Space -> "18 "
    g_spy.Clear();
    CHECK(SimulateInjectedPacketTap(L'o', dE, uE) && dE && uE, "Packet 'o' eaten");
    CHECK(SimulateInjectedPacketTap(L'>', dE, uE) && dE && uE, "Packet '>' eaten");
    CHECK(SimulateInjectedPacketTap(L' ', dE, uE) && dE && uE, "Packet Space eaten");
    CHECK(g_spy.zhuyinCalls.size() == 1 && g_spy.zhuyinCalls[0] == "18 ", "Chinese 'o>' + Space -> '18 '");

    // Chinese punctuation: '2' + Space -> "，"
    g_spy.Clear();
    CHECK(SimulateInjectedPacketTap(L'2', dE, uE) && dE && uE, "Packet '2' eaten");
    CHECK(SimulateInjectedPacketTap(L' ', dE, uE) && dE && uE, "Packet Space for punctuation eaten");
    CHECK(g_spy.unicodeOut == L"，", "Chinese '2' + Space -> fullwidth comma");

    // Empty buffer Space -> pass normal space via engine
    g_spy.Clear();
    CHECK(SimulateInjectedPacketTap(L' ', dE, uE) && dE && uE, "Empty buffer Space eaten & re-emitted");
    CHECK(!g_spy.vkCalls.empty() && g_spy.vkCalls.back() == VK_SPACE, "Empty buffer Space emits VK_SPACE");

    // Unicode Braille U+2828 (dots 4,6 = '.') + U+2802 (dot 2 = '1') -> "u;6"
    g_spy.Clear();
    CHECK(SimulateInjectedPacketTap(0x2828, dE, uE) && dE && uE, "Unicode Braille U+2828 eaten");
    CHECK(SimulateInjectedPacketTap(0x2802, dE, uE) && dE && uE, "Unicode Braille U+2802 eaten");
    CHECK(g_spy.zhuyinCalls.size() == 1 && g_spy.zhuyinCalls[0] == "u;6", "Unicode Braille -> 'u;6'");

    // English mode via VK_PACKET: lowercase, uppercase (with Dot 7), punctuation
    g_spy.Clear();
    BrailleEngine::Instance().SetInputModeDirect(InputMode::English);
    const wchar_t* engSamples = L"azAZ!@,#";
    for (int i = 0; engSamples[i] != L'\0'; ++i) {
        CHECK(SimulateInjectedPacketTap(engSamples[i], dE, uE) && dE && uE, "English packet eaten");
    }
    CHECK(g_spy.unicodeOut == L"azAZ!@,#", "English 8-dot roundtrip matches exact characters");

    // Non-braille Unicode packet (e.g., CJK) must pass through untouched
    g_spy.Clear();
    CHECK(!SimulateInjectedPacketTap(L'測', dE, uE) && !dE && !uE, "Non-braille CJK packet must not be eaten");
}

// ============================================================================
// Suite 3: Standard Virtual Key + Injected Shift Path (JAWS / Narrator)
// ============================================================================
static void TestVirtualKeyAndShiftPath() {
    printf("=== Test 3: Standard Virtual Key + Injected Shift Path ===\n");
    g_spy.Clear();
    BrailleDisplayBridge::Instance().Reset();
    BrailleEngine::Instance().SetEnabled(true);
    BrailleEngine::Instance().SetInputModeDirect(InputMode::English);

    // JAWS/Narrator sending Shift + '1' -> '!'
    CHECK(SimulateInjectedVkTap('1', true), "Injected Shift + '1' ('!') should be eaten");
    CHECK(g_spy.unicodeOut == L"!", "Injected Shift + '1' outputs '!'");
    CHECK(g_spy.shiftTapCount == 0, "Injected Shift must NEVER trigger physical Shift mode switch");

    bool hasSentinelVk = false;
    for (WORD vk : g_spy.vkCalls) {
        if (vk == 0xE8) hasSentinelVk = true;
    }
    CHECK(hasSentinelVk, "Shift-up after eaten key must emit harmless 0xE8 to prevent IME Shift-tap toggle");

    // Backspace in Chinese mode: eaten when buffer non-empty, passed through when empty
    g_spy.Clear();
    BrailleEngine::Instance().SetInputModeDirect(InputMode::Chinese);
    CHECK(SimulateInjectedVkTap('B', false), "VK 'B' ('b' in US layout without shift) eaten");
    CHECK(BrailleEngine::Instance().GetSyllableBuffer() == "b", "Buffer contains 'b'");
    CHECK(SimulateInjectedVkTap(VK_BACK, false), "Injected VK_BACK eaten when Chinese buffer non-empty");
    CHECK(BrailleEngine::Instance().GetSyllableBuffer().empty(), "Buffer cleared by injected VK_BACK");
    CHECK(g_spy.errorSoundCount == 1, "Popping buffer plays error feedback sound");

    CHECK(!SimulateInjectedVkTap(VK_BACK, false), "Injected VK_BACK passes through when buffer is empty");

    // Enter clears leftover buffer and passes through
    SimulateInjectedVkTap('B', false);
    CHECK(!BrailleEngine::Instance().GetSyllableBuffer().empty(), "Buffer non-empty before Enter");
    CHECK(!SimulateInjectedVkTap(VK_RETURN, false), "Injected VK_RETURN must pass through to OS");
    CHECK(BrailleEngine::Instance().GetSyllableBuffer().empty(), "Injected VK_RETURN clears leftover buffer");

    // Navigation keys pass through untouched
    CHECK(!SimulateInjectedVkTap(VK_LEFT, false), "VK_LEFT must pass through");
    CHECK(!SimulateInjectedVkTap(VK_TAB, false), "VK_TAB must pass through");
    CHECK(!SimulateInjectedVkTap(VK_DELETE, false), "VK_DELETE must pass through");

    // Calibrated custom Backspace VK
    Settings::Instance().SetCalibratedBackspaceVk(VK_F12);
    SimulateInjectedVkTap('B', false);
    CHECK(SimulateInjectedVkTap(VK_F12, false), "Calibrated custom Backspace VK_F12 eaten when buffer non-empty");
    CHECK(BrailleEngine::Instance().GetSyllableBuffer().empty(), "Buffer popped via calibrated VK_F12");
    Settings::Instance().SetCalibratedBackspaceVk(VK_BACK);
}

// ============================================================================
// Suite 4: Braille Display Mode Toggle Gesture (Double-tap '^' Dot 4+5+7)
// ============================================================================
static void TestModeToggleGesture() {
    printf("=== Test 4: Braille Display Mode Toggle Gesture (Double-tap ^) ===\n");
    g_spy.Clear();
    BrailleDisplayBridge::Instance().Reset();
    BrailleEngine::Instance().SetEnabled(true);
    BrailleEngine::Instance().SetInputModeDirect(InputMode::Chinese);

    bool dE = false, uE = false;

    // Chinese -> English via double-tap '^' within 450 ms
    CHECK(SimulateInjectedPacketTap(L'^', dE, uE) && dE, "First '^' in Chinese mode eaten");
    CHECK(BrailleEngine::Instance().GetInputMode() == InputMode::Chinese, "First '^' alone does not toggle");
    CHECK(SimulateInjectedPacketTap(L'^', dE, uE) && dE, "Second '^' in Chinese mode eaten");
    CHECK(BrailleEngine::Instance().GetInputMode() == InputMode::English, "Double-tap '^' toggles Chinese -> English");
    CHECK(g_spy.unicodeOut.empty() && g_spy.vkCalls.empty(), "Chinese double-tap leaves no stray chars");

    // English single-tap '^' then wait > 450 ms -> emits '^' without toggling
    g_spy.Clear();
    CHECK(SimulateInjectedPacketTap(L'^', dE, uE) && dE, "Single '^' in English mode eaten");
    CHECK(g_spy.unicodeOut == L"^", "First '^' in English mode emits '^'");
    Sleep(500);
    CHECK(SimulateInjectedPacketTap(L'^', dE, uE) && dE, "Delayed '^' in English mode eaten");
    CHECK(BrailleEngine::Instance().GetInputMode() == InputMode::English, "Delayed second '^' must NOT toggle mode");
    CHECK(g_spy.unicodeOut == L"^^", "Delayed second '^' emits second '^'");

    // English double-tap '^' within 450 ms -> removes first '^' with VK_BACK and toggles back to Chinese
    g_spy.Clear();
    Sleep(500); // Ensure fresh window
    CHECK(SimulateInjectedPacketTap(L'^', dE, uE) && dE, "First '^' before toggle eaten");
    CHECK(SimulateInjectedPacketTap(L'^', dE, uE) && dE, "Second '^' for toggle eaten");
    CHECK(BrailleEngine::Instance().GetInputMode() == InputMode::Chinese, "Double-tap '^' toggles English -> Chinese");
    CHECK(!g_spy.vkCalls.empty() && g_spy.vkCalls[0] == VK_BACK, "English -> Chinese toggle deletes first '^' via VK_BACK");
}

// ============================================================================
// Suite 5: Real Win32 WH_KEYBOARD_LL + SendInput Loopback Test
// ============================================================================
static HHOOK g_testHook = NULL;
static int g_hookSawPacketCount = 0;
static int g_hookSawSpaceCount = 0;
static int g_hookEatenCount = 0;

static LRESULT CALLBACK TestLLHookProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION) {
        KBDLLHOOKSTRUCT* pKbd = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
        // Eat our own simulated outputs too so nothing leaks to foreground windows
        if (pKbd->dwExtraInfo == 0xBEEFCAFE) {
            return 1;
        }
        if ((pKbd->flags & LLKHF_INJECTED) != 0) {
            if (pKbd->vkCode == VK_PACKET) {
                g_hookSawPacketCount++;
            } else if (pKbd->vkCode == VK_SPACE) {
                g_hookSawSpaceCount++;
            }
            if (BrailleDisplayBridge::Instance().OnInjectedKeyEvent(wParam, pKbd, BrailleEngine::Instance())) {
                g_hookEatenCount++;
                return 1;
            }
        }
    }
    return CallNextHookEx(g_testHook, nCode, wParam, lParam);
}

static void PumpMessagesForMs(DWORD ms) {
    DWORD start = GetTickCount();
    MSG msg;
    while (GetTickCount() - start < ms) {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        MsgWaitForMultipleObjects(0, NULL, FALSE, 15, QS_ALLINPUT);
    }
}

static void TestRealWin32HookLoopback() {
    printf("=== Test 5: Real Win32 WH_KEYBOARD_LL + SendInput Loopback ===\n");
    g_spy.Clear();
    BrailleDisplayBridge::Instance().Reset();
    BrailleEngine::Instance().SetEnabled(true);
    BrailleEngine::Instance().SetInputModeDirect(InputMode::English);

    HDESK hOrigDesk = GetThreadDesktop(GetCurrentThreadId());
    HDESK hDefaultDesk = OpenDesktopW(L"Default", 0, FALSE, GENERIC_ALL);
    if (hDefaultDesk) {
        SetThreadDesktop(hDefaultDesk);
    }

    g_hookSawPacketCount = 0;
    g_hookSawSpaceCount = 0;
    g_hookEatenCount = 0;

    g_testHook = SetWindowsHookExW(WH_KEYBOARD_LL, TestLLHookProc, GetModuleHandleW(NULL), 0);
    CHECK(g_testHook != NULL, "WH_KEYBOARD_LL hook installed for loopback test");

    if (g_testHook) {
        INPUT inputs[6] = {};

        // 'a' via KEYEVENTF_UNICODE
        inputs[0].type = INPUT_KEYBOARD;
        inputs[0].ki.wScan = L'a';
        inputs[0].ki.dwFlags = KEYEVENTF_UNICODE;
        inputs[1] = inputs[0];
        inputs[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;

        // Space via VK_SPACE
        inputs[2].type = INPUT_KEYBOARD;
        inputs[2].ki.wVk = VK_SPACE;
        inputs[3] = inputs[2];
        inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;

        // 'b' via KEYEVENTF_UNICODE
        inputs[4].type = INPUT_KEYBOARD;
        inputs[4].ki.wScan = L'b';
        inputs[4].ki.dwFlags = KEYEVENTF_UNICODE;
        inputs[5] = inputs[4];
        inputs[5].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;

        SetLastError(0);
        UINT sent = SendInput(6, inputs, sizeof(INPUT));
        DWORD err = GetLastError();
        if (sent != 6) {
            printf("[INFO] SendInput returned %u/6 (GetLastError=%lu, hDefaultDesk=%p)\n", sent, err, (void*)hDefaultDesk);
        }
        CHECK(sent == 6, "SendInput dispatched all 6 loopback events");

        PumpMessagesForMs(250);

        UnhookWindowsHookEx(g_testHook);
        g_testHook = NULL;

        CHECK(g_hookSawPacketCount >= 4, "WH_KEYBOARD_LL received VK_PACKET events for 'a' and 'b'");
        CHECK(g_hookSawSpaceCount >= 2, "WH_KEYBOARD_LL received VK_SPACE events");
        CHECK(g_hookEatenCount >= 6, "BrailleDisplayBridge consumed all 6 injected key events");
        CHECK(g_spy.unicodeOut == L"a b", "Real Win32 hook loopback decoded 'a b' cleanly");
    }

    if (hOrigDesk) {
        SetThreadDesktop(hOrigDesk);
    }
    if (hDefaultDesk) {
        CloseDesktop(hDefaultDesk);
    }
}

// ============================================================================
// Suite 6: Protection When No Braille Display Is Connected
// ============================================================================
static void TestNoDisplayConnectedProtection() {
    printf("=== Test 6: Protection When No Braille Display Is Connected ===\n");
    g_spy.Clear();
    BrailleDisplayBridge::Instance().Reset();
    BrailleEngine::Instance().SetEnabled(true);
    BrailleEngine::Instance().SetInputModeDirect(InputMode::English);
    BrailleDeviceDetector::Instance().SetTestOverride(true, false, L"");

    bool dE = false, uE = false;
    CHECK(!SimulateInjectedPacketTap(L'a', dE, uE) && !dE && !uE, "VK_PACKET 'a' must pass through when no braille display detected");
    CHECK(!SimulateInjectedPacketTap(L' ', dE, uE) && !dE && !uE, "VK_PACKET Space must pass through when no braille display detected");
    CHECK(!SimulateInjectedVkTap('B', false), "Injected VK 'B' must pass through when no braille display detected");
    CHECK(!SimulateInjectedVkTap(VK_SPACE, false), "Injected VK_SPACE must pass through when no braille display detected");
    CHECK(g_spy.unicodeOut.empty(), "No braille characters should be emitted when detector is false");

    // Restore mock detected display for subsequent tests
    BrailleDeviceDetector::Instance().SetTestOverride(true, true, L"MockDisplay");
}

// ============================================================================
// Suite 7: Multi-Vendor Auto-Detection & False-Positive Guard
// ============================================================================
static void TestDeviceDetectionMatching() {
    printf("=== Test 7: Multi-Vendor Auto-Detection & False-Positive Guard ===\n");
    std::wstring label;

    CHECK(BrailleDeviceDetector::MatchPnpDeviceStrings(L"USB\\VID_0F4E&PID_0104", L"", L"Focus 40", L"", false, label), "Detect Focus VID_0F4E");
    CHECK(BrailleDeviceDetector::MatchPnpDeviceStrings(L"USB\\VID_1C71&PID_C005", L"", L"", L"", false, label), "Detect HumanWare VID_1C71");
    CHECK(BrailleDeviceDetector::MatchPnpDeviceStrings(L"USB\\VID_1FE4&PID_0054", L"", L"", L"", false, label), "Detect Handy Tech VID_1FE4");
    CHECK(BrailleDeviceDetector::MatchPnpDeviceStrings(L"USB\\VID_0904&PID_2001", L"", L"", L"", false, label), "Detect Baum VID_0904");

    CHECK(BrailleDeviceDetector::MatchPnpDeviceStrings(L"BTHENUM\\DEV_00112233", L"BrailleEDGE 40", L"", L"", false, label), "Detect BT BrailleEDGE 40");
    CHECK(BrailleDeviceDetector::MatchPnpDeviceStrings(L"BTHENUM\\DEV_00112234", L"Focus 40 BT", L"", L"", false, label), "Detect BT Focus 40 BT");
    CHECK(BrailleDeviceDetector::MatchPnpDeviceStrings(L"BTHENUM\\DEV_00112235", L"Orbit Reader 20", L"", L"", false, label), "Detect BT Orbit Reader 20");
    CHECK(BrailleDeviceDetector::MatchPnpDeviceStrings(L"BTHENUM\\DEV_00112236", L"Seika Mini", L"", L"", false, label), "Detect BT Seika Mini");
    CHECK(BrailleDeviceDetector::MatchPnpDeviceStrings(L"BTHENUM\\DEV_00112237", L"SuperBraille 3.2", L"", L"", false, label), "Detect BT SuperBraille");

    // CP2102 bridge (Seika / SuperBraille) only matches when a screen reader is running
    CHECK(BrailleDeviceDetector::MatchPnpDeviceStrings(L"USB\\VID_10C4&PID_EA60", L"Silicon Labs CP210x", L"", L"", true, label), "Detect CP2102 when screen reader running");
    CHECK(!BrailleDeviceDetector::MatchPnpDeviceStrings(L"USB\\VID_10C4&PID_EA60", L"Silicon Labs CP210x", L"", L"", false, label), "Ignore CP2102 when no screen reader running");

    // Microsoft standard keyboard/mouse VID_045E must never be falsely matched
    CHECK(!BrailleDeviceDetector::MatchPnpDeviceStrings(L"USB\\VID_045E&PID_07F8", L"Microsoft Wired Keyboard", L"HID Keyboard Device", L"Microsoft", true, label), "Reject Microsoft VID_045E keyboard");
}

// ============================================================================
// Suite 8: Concurrent Physical Keyboard + Braille Display Zero-Conflict
// ============================================================================
static void TestConcurrentPhysicalAndDisplayZeroConflict() {
    printf("=== Test 8: Concurrent Physical Keyboard + Braille Display Zero-Conflict ===\n");
    g_spy.Clear();
    BrailleDisplayBridge::Instance().Reset();
    BrailleDeviceDetector::Instance().SetTestOverride(true, true, L"MockDisplay");
    BrailleEngine::Instance().SetEnabled(true);
    BrailleEngine::Instance().SetInputModeDirect(InputMode::English);

    // 1. Physical keyboard holds 'F' (Dot 1) while braille display injects 'b' (Dots 1+2)
    CHECK(BrailleEngine::Instance().OnKeyDown('F'), "Physical 'F' keydown held");
    CHECK(BrailleEngine::Instance().HasHeldKeys(), "Physical engine tracks held 'F'");

    bool dE = false, uE = false;
    CHECK(SimulateInjectedPacketTap(L'b', dE, uE) && dE && uE, "Display injects 'b' mid-physical-hold");
    CHECK(g_spy.unicodeOut == L"b", "Display emitted 'b' immediately without waiting for physical release");
    CHECK(BrailleEngine::Instance().HasHeldKeys(), "Physical heldKeys must remain intact after external chord");

    // Physical 'F' releases and must still be eaten and emit 'a'
    CHECK(BrailleEngine::Instance().OnKeyUp('F'), "Physical 'F' keyup still eaten");
    CHECK(!BrailleEngine::Instance().HasHeldKeys(), "Physical heldKeys cleared on release");
    CHECK(g_spy.unicodeOut == L"ba", "Both display 'b' and physical 'a' emitted cleanly");

    // 2. Interleaved Chinese mode input: physical chord + display chord
    g_spy.Clear();
    BrailleEngine::Instance().SetInputModeDirect(InputMode::Chinese);
    // Physical 'o' (dots 1,3,5 = F,S,K) -> prefix in buffer
    BrailleEngine::Instance().OnKeyDown('F');
    BrailleEngine::Instance().OnKeyDown('S');
    BrailleEngine::Instance().OnKeyDown('K');
    BrailleEngine::Instance().OnKeyUp('F');
    BrailleEngine::Instance().OnKeyUp('S');
    BrailleEngine::Instance().OnKeyUp('K');
    CHECK(BrailleEngine::Instance().GetSyllableBuffer() == "o", "Physical chord wrote 'o' into syllable buffer");

    // Display completes syllable with '>' + Space -> "18 " (ㄅㄚˉ)
    CHECK(SimulateInjectedPacketTap(L'>', dE, uE) && dE, "Display completes syllable with '>'");
    CHECK(SimulateInjectedPacketTap(L' ', dE, uE) && dE, "Display confirms 1st tone with Space");
    CHECK(g_spy.zhuyinCalls.size() == 1 && g_spy.zhuyinCalls[0] == "18 ", "Interleaved physical + display produced '18 '");

    // 3. Ctrl+Alt+6 OFF (SetEnabled(false)) disables BOTH physical keyboard and braille display
    g_spy.Clear();
    BrailleEngine::Instance().SetEnabled(false);
    CHECK(!BrailleEngine::Instance().OnKeyDown('F'), "Physical 'F' passes through when Ctrl+Alt+6 OFF");
    CHECK(!SimulateInjectedPacketTap(L'a', dE, uE) && !dE && !uE, "Display 'a' passes through when Ctrl+Alt+6 OFF");
    BrailleEngine::Instance().SetEnabled(true);
}

// ============================================================================
// Suite 9: Async Background Detector Non-Blocking Verification
// ============================================================================
static void TestAsyncDetectorNonBlocking() {
    printf("=== Test 9: Async Background Detector Non-Blocking ===\n");
    BrailleDeviceDetector::Instance().SetTestOverride(false);
    BrailleDeviceDetector::Instance().StartAsyncWorker(NULL, 0);

    ULONGLONG t0 = GetTickCount64();
    BrailleDeviceDetector::Instance().RequestAsyncRefresh();
    BrailleDeviceDetector::Instance().RequestAsyncRefresh();
    ULONGLONG elapsed = GetTickCount64() - t0;

    CHECK(elapsed < 20, "RequestAsyncRefresh must return immediately without blocking main thread (<20ms)");

    // Allow worker thread to pass through debounce and cleanly stop without deadlock
    Sleep(250);
    ULONGLONG stopT0 = GetTickCount64();
    BrailleDeviceDetector::Instance().StopAsyncWorker();
    ULONGLONG stopElapsed = GetTickCount64() - stopT0;
    CHECK(stopElapsed < 1000, "StopAsyncWorker must exit cleanly without timeout");
}

int wmain() {
    SetConsoleOutputCP(CP_UTF8);

    // Isolate Settings INI in Windows %TEMP% so project BKey.ini is untouched
    wchar_t tempPath[MAX_PATH] = { 0 };
    GetTempPathW(MAX_PATH, tempPath);
    std::wstring testDir = std::wstring(tempPath) + L"winbraille_display_test";
    CreateDirectoryW(testDir.c_str(), NULL);

    Settings::Instance().Init(testDir);
    Settings::Instance().SetBrailleDisplayFallbackEnabled(false);
    Settings::Instance().SetCalibratedBackspaceVk(VK_BACK);
    Settings::Instance().SetCalibratedEnterVk(VK_RETURN);
    BrailleEngine::Instance().Init(testDir + L"\\BKey.ini", L".\\tables");
    BrailleDeviceDetector::Instance().SetTestOverride(true, true, L"MockDisplay");

    TestReverseLookup();
    TestVkPacketPath();
    TestVirtualKeyAndShiftPath();
    TestModeToggleGesture();
    TestRealWin32HookLoopback();
    TestNoDisplayConnectedProtection();
    TestDeviceDetectionMatching();
    TestConcurrentPhysicalAndDisplayZeroConflict();
    TestAsyncDetectorNonBlocking();

    BrailleDeviceDetector::Instance().SetTestOverride(false);

    // Clean up temporary test ini
    DeleteFileW((testDir + L"\\BKey.ini").c_str());
    RemoveDirectoryW(testDir.c_str());

    printf("\n============================================\n");
    printf("Braille Display Bridge Test Summary: %d PASSED, %d FAILED\n", g_passCount, g_failCount);
    printf("============================================\n");
    return (g_failCount == 0) ? 0 : 1;
}

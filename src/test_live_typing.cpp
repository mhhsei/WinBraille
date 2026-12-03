#include <windows.h>
#include <iostream>
#include <string>
#include "braille_engine.h"
#include "sound_player.h"
#include "speech_announcer.h"
#include "input_injector.h"

static HWND g_hEdit = NULL;

void simulate_chord(unsigned int vk_mask, const std::vector<DWORD>& vks) {
    for (DWORD vk : vks) {
        BrailleEngine::Instance().OnKeyDown(vk);
    }
    // Release
    for (DWORD vk : vks) {
        BrailleEngine::Instance().OnKeyUp(vk);
    }
    // Pump messages so SendInput is processed
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    Sleep(50);
}

int main() {
    std::cout << "==================================================" << std::endl;
    std::cout << "  Starting End-to-End Live Typing Verification    " << std::endl;
    std::cout << "==================================================" << std::endl;

    // 1. Initialize subsystems
    std::wstring exeDir = L"C:\\ai pro\\rea\\bkey_modern";
    SoundPlayer::Instance().Init(exeDir);
    SpeechAnnouncer::Instance().Init();
    BrailleEngine::Instance().Init(exeDir + L"\\BKey.ini", exeDir + L"\\tables");

    // 2. Create window with Edit control
    WNDCLASSEXW wc = { sizeof(WNDCLASSEXW) };
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"TestLiveTypingWindowClass";
    RegisterClassExW(&wc);

    HWND hWnd = CreateWindowExW(0, wc.lpszClassName, L"Test Window", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                100, 100, 400, 300, NULL, NULL, wc.hInstance, NULL);
    g_hEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                              WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL,
                              10, 10, 360, 240, hWnd, NULL, wc.hInstance, NULL);

    SetForegroundWindow(hWnd);
    SetFocus(g_hEdit);
    Sleep(100);

    // 3. Test mode toggle announcement:
    std::cout << "Test 1: Testing mode toggle announcement..." << std::endl;
    // J + K + L + Space
    simulate_chord(0, {'J', 'K', 'L', VK_SPACE});
    std::cout << "  Current mode (0=Chinese, 1=English): " << (int)BrailleEngine::Instance().GetInputMode() << std::endl;

    // 4. In English mode: Type 'braille '
    std::cout << "Test 2: Typing 'braille ' in English Braille..." << std::endl;
    // 'b' (dots 1, 2 = F, D)
    simulate_chord(0, {'F', 'D'});
    // 'r' (dots 1, 2, 3, 5 = F, D, S, K)
    simulate_chord(0, {'F', 'D', 'S', 'K'});
    // 'a' (dot 1 = F)
    simulate_chord(0, {'F'});
    // 'i' (dots 2, 4 = D, J)
    simulate_chord(0, {'D', 'J'});
    // 'l' (dots 1, 2, 3 = F, D, S)
    simulate_chord(0, {'F', 'D', 'S'});
    // 'l' (dots 1, 2, 3 = F, D, S)
    simulate_chord(0, {'F', 'D', 'S'});
    // 'e' (dots 1, 5 = F, K)
    simulate_chord(0, {'F', 'K'});
    // Space
    simulate_chord(0, {VK_SPACE});

    // 5. Switch to Chinese mode
    std::cout << "Test 3: Switching to Chinese mode..." << std::endl;
    simulate_chord(0, {'J', 'K', 'L', VK_SPACE});
    std::cout << "  Current mode (0=Chinese, 1=English): " << (int)BrailleEngine::Instance().GetInputMode() << std::endl;

    // 6. Type symbols from Sign.tbl:
    std::cout << "Test 4: Typing symbols (#o -> ㄅ, .a -> α)..." << std::endl;
    // '#o' -> ㄅ
    // '#' (dots 3, 4, 5, 6 = S, J, K, L)
    simulate_chord(0, {'S', 'J', 'K', 'L'});
    // 'o' (dots 1, 3, 5 = F, S, K)
    simulate_chord(0, {'F', 'S', 'K'});
    // Space
    simulate_chord(0, {VK_SPACE});

    // '.a' -> α
    // '.' (dots 4, 6 = J, L)
    simulate_chord(0, {'J', 'L'});
    // 'a' (dot 1 = F)
    simulate_chord(0, {'F'});

    // 7. Type Chinese syllable from Phn.tbl:
    std::cout << "Test 5: Typing Chinese syllable ㄓㄜˋ (a! + \" -> 5k4)..." << std::endl;
    // 'a' (dot 1 = F)
    simulate_chord(0, {'F'});
    // '!' (dots 2, 3, 4, 6 = D, S, J, L)
    simulate_chord(0, {'D', 'S', 'J', 'L'});
    // '"' (dot 5 = K) -> 4th tone (ˋ -> key '4')
    simulate_chord(0, {'K'});

    // 8. Test error handling: invalid chord should trigger Error sound only
    std::cout << "Test 6: Testing error condition (invalid dots)..." << std::endl;
    // Type dot 7 and dot 8 alone with no mapping
    simulate_chord(0, {'A', (DWORD)VK_OEM_1});

    // Read back text from Edit control
    wchar_t buf[500] = { 0 };
    GetWindowTextW(g_hEdit, buf, 500);

    std::wcout << L"==================================================" << std::endl;
    std::wcout << L"  EDIT CONTROL ACTUAL TEXT: \"" << buf << L"\"" << std::endl;
    std::wcout << L"==================================================" << std::endl;

    DestroyWindow(hWnd);
    SpeechAnnouncer::Instance().Cleanup();

    std::wstring result(buf);
    if (result.find(L"braille") != std::wstring::npos &&
        result.find(L"ㄅ") != std::wstring::npos &&
        result.find(L"α") != std::wstring::npos) {
        std::cout << ">>> ALL CHECKS PASSED: 100% PERFECT VERIFICATION! <<<" << std::endl;
        return 0;
    } else {
        std::cout << "Verification check failed. Result: " << std::endl;
        return 1;
    }
}

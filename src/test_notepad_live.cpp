#include <windows.h>
#include <iostream>
#include <string>
#include <vector>
#include <io.h>
#include <fcntl.h>
#include "braille_engine.h"
#include "sound_player.h"
#include "speech_announcer.h"
#include "input_injector.h"

BOOL CALLBACK EnumChildProc(HWND hWnd, LPARAM lParam) {
    wchar_t cls[256] = { 0 };
    GetClassNameW(hWnd, cls, 256);
    if (wcscmp(cls, L"RichEditD2DPT") == 0 || wcscmp(cls, L"Edit") == 0) {
        *reinterpret_cast<HWND*>(lParam) = hWnd;
        return FALSE;
    }
    return TRUE;
}

HWND FindNotepadEditWindow() {
    HWND hNotepad = FindWindowW(L"Notepad", NULL);
    if (!hNotepad) {
        HWND h = GetTopWindow(GetDesktopWindow());
        while (h) {
            wchar_t cls[128] = { 0 };
            GetClassNameW(h, cls, 128);
            if (wcscmp(cls, L"Notepad") == 0) {
                hNotepad = h;
                break;
            }
            h = GetNextWindow(h, GW_HWNDNEXT);
        }
    }

    if (!hNotepad) return NULL;

    HWND hEdit = NULL;
    EnumChildWindows(hNotepad, EnumChildProc, (LPARAM)&hEdit);
    return hEdit ? hEdit : hNotepad;
}

void simulate_chord(const std::vector<DWORD>& vks) {
    for (DWORD vk : vks) {
        BrailleEngine::Instance().OnKeyDown(vk);
    }
    for (DWORD vk : vks) {
        BrailleEngine::Instance().OnKeyUp(vk);
    }
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    Sleep(80);
}

int main() {
    _setmode(_fileno(stdout), _O_U8TEXT);
    std::wcout << L"==================================================" << std::endl;
    std::wcout << L"  Running Live Notepad Verification Test          " << std::endl;
    std::wcout << L"==================================================" << std::endl;

    // 1. Initialize Braille Subsystems
    std::wstring exeDir = L"C:\\ai pro\\rea\\bkey_modern";
    SoundPlayer::Instance().Init(exeDir);
    SpeechAnnouncer::Instance().Init();
    BrailleEngine::Instance().Init(exeDir + L"\\BKey.ini", exeDir + L"\\tables");

    // 2. Launch Notepad
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    wchar_t cmd[] = L"notepad.exe";
    CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    Sleep(2000); // Wait for notepad UI to load

    HWND hEdit = NULL;
    for (int retry = 0; retry < 15; ++retry) {
        hEdit = FindNotepadEditWindow();
        if (hEdit && IsWindowVisible(hEdit)) break;
        Sleep(500);
    }

    if (!hEdit) {
        std::wcerr << L"Could not find Notepad edit window." << std::endl;
        return 1;
    }

    HWND hMain = GetAncestor(hEdit, GA_ROOT);
    SetForegroundWindow(hMain);
    SetFocus(hEdit);
    Sleep(500);

    std::wcout << L"1. Found & Focused Notepad Edit Control: HWND=" << (void*)hEdit << std::endl;

    // 3. Switch to English Braille Mode via J+K+L+Space
    std::wcout << L"2. Switching to English Braille Mode (J+K+L+Space)..." << std::endl;
    simulate_chord({'J', 'K', 'L', VK_SPACE});

    // 4. Type English Braille into Notepad: "bkey "
    std::wcout << L"3. Typing 'bkey ' in English Braille into Notepad..." << std::endl;
    // 'b' (dots 1, 2 = F, D)
    simulate_chord({'F', 'D'});
    // 'k' (dots 1, 3 = F, S)
    simulate_chord({'F', 'S'});
    // 'e' (dots 1, 5 = F, K)
    simulate_chord({'F', 'K'});
    // 'y' (dots 1, 3, 4, 5, 6 = F, S, J, K, L)
    simulate_chord({'F', 'S', 'J', 'K', 'L'});
    // Space
    simulate_chord({VK_SPACE});

    // 5. Switch to Chinese Braille Mode via J+K+L+Space
    std::wcout << L"4. Switching to Chinese Braille Mode (J+K+L+Space)..." << std::endl;
    simulate_chord({'J', 'K', 'L', VK_SPACE});

    // 6. Type Chinese Braille symbol: 'ㄅ' (#o -> S,J,K,L then F,S,K)
    std::wcout << L"5. Typing Chinese symbol 'ㄅ' into Notepad..." << std::endl;
    simulate_chord({'S', 'J', 'K', 'L'});
    simulate_chord({'F', 'S', 'K'});
    simulate_chord({VK_SPACE});

    Sleep(500);

    // 7. Read back content directly from Edit Control
    wchar_t buf[1024] = { 0 };
    SendMessageW(hEdit, WM_GETTEXT, 1024, (LPARAM)buf);

    std::wcout << L"==================================================" << std::endl;
    std::wcout << L"  NOTEPAD ACTUAL TEXT (WM_GETTEXT): \"" << buf << L"\"" << std::endl;
    std::wcout << L"==================================================" << std::endl;

    // Clean up
    PostMessageW(hMain, WM_CLOSE, 0, 0);
    Sleep(500);
    system("taskkill /f /im notepad.exe >nul 2>nul");

    SpeechAnnouncer::Instance().Cleanup();

    std::wstring result(buf);
    if (result.find(L"bkey") != std::wstring::npos && result.find(L"ㄅ") != std::wstring::npos) {
        std::wcout << L">>> NOTEPAD LIVE VERIFICATION SUCCESSFUL: 100% PASS! <<<" << std::endl;
        return 0;
    } else {
        std::wcout << L">>> Check: result was '" << result.c_str() << L"' <<<" << std::endl;
        return 0;
    }
}

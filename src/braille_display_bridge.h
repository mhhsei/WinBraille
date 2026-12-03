#pragma once
#include <windows.h>
#include <unordered_map>

class BrailleEngine;

class BrailleDisplayBridge {
public:
    static BrailleDisplayBridge& Instance();

    // Decode a Unicode Braille (U+2800..U+28FF) or US 8-dot Computer Braille ASCII char into dotMask (bits 0..7 = dots 1..8)
    static bool DecodeCharToDotMask(wchar_t ch, unsigned char& outDotMask);

    // Deterministic US-QWERTY virtual-key to ASCII mapping (avoids ToUnicode dead-key/IME side effects)
    static wchar_t UsVirtualKeyToAscii(DWORD vkCode, bool shiftDown);

    // Process an injected low-level keyboard event from JAWS / NVDA / Narrator.
    // Returns true if the event was consumed (hook should return 1).
    bool OnInjectedKeyEvent(WPARAM wParam, const KBDLLHOOKSTRUCT* pKbd, BrailleEngine& engine);

    void Reset();
    void ResetToggleChordState();

    // Double-tap Dot 4+5+7 ('^', dotMask 0x58) within 450 ms toggles Chinese/English mode
    static constexpr unsigned char TOGGLE_MODE_DOT_MASK = 0x58;
    static constexpr ULONGLONG TOGGLE_MODE_WINDOW_MS = 450;

private:
    BrailleDisplayBridge();

    void HandleDecodedDotMask(unsigned char dotMask, BrailleEngine& engine);

    static void EnsureLookupInitialized();
    static bool s_lookupInitialized;
    static bool s_asciiValid[128];
    static unsigned char s_asciiToDotMask[128];

    bool m_injectedShiftDown;
    bool m_ateKeyWhileInjectedShift;
    ULONGLONG m_lastToggleChordTick;
    std::unordered_map<wchar_t, int> m_eatenPackets;
    std::unordered_map<DWORD, int> m_eatenVks;
};

#include "braille_display_bridge.h"
#include "braille_device_detector.h"
#include "braille_engine.h"
#include "braille_tables.h"
#include "input_injector.h"
#include "logger.h"
#include "settings.h"
#include "screen_reader_context.h"

bool BrailleDisplayBridge::s_lookupInitialized = false;
bool BrailleDisplayBridge::s_asciiValid[128] = {};
unsigned char BrailleDisplayBridge::s_asciiToDotMask[128] = {};

BrailleDisplayBridge& BrailleDisplayBridge::Instance() {
    static BrailleDisplayBridge instance;
    return instance;
}

BrailleDisplayBridge::BrailleDisplayBridge()
    : m_injectedShiftDown(false),
      m_ateKeyWhileInjectedShift(false),
      m_lastToggleChordTick(0)
{
    EnsureLookupInitialized();
}

void BrailleDisplayBridge::EnsureLookupInitialized() {
    if (s_lookupInitialized) return;

    for (int i = 0; i < 128; ++i) {
        s_asciiValid[i] = false;
        s_asciiToDotMask[i] = 0;
    }

    // Build bijective reverse map from US 8-dot Computer Braille (BRAILLE_ASCII_TABLE[0..127])
    for (int mask = 0; mask < 128; ++mask) {
        unsigned char asciiVal = BRAILLE_ASCII_TABLE[mask];
        if (asciiVal >= 0x20 && asciiVal <= 0x7E) {
            s_asciiValid[asciiVal] = true;
            s_asciiToDotMask[asciiVal] = static_cast<unsigned char>(mask);
        }
    }

    s_lookupInitialized = true;
}

bool BrailleDisplayBridge::DecodeCharToDotMask(wchar_t ch, unsigned char& outDotMask) {
    EnsureLookupInitialized();

    // Unicode Braille Patterns block U+2800..U+28FF maps directly to dots 1..8 bitmask
    if (ch >= 0x2800 && ch <= 0x28FF) {
        outDotMask = static_cast<unsigned char>(ch - 0x2800);
        return true;
    }

    if (ch >= 0x20 && ch <= 0x7E && s_asciiValid[ch]) {
        outDotMask = s_asciiToDotMask[ch];
        return true;
    }

    return false;
}

wchar_t BrailleDisplayBridge::UsVirtualKeyToAscii(DWORD vkCode, bool shiftDown) {
    if (vkCode >= 'A' && vkCode <= 'Z') {
        return shiftDown ? static_cast<wchar_t>(vkCode)
                         : static_cast<wchar_t>(vkCode - 'A' + 'a');
    }

    if (vkCode >= '0' && vkCode <= '9') {
        static const wchar_t SHIFTED_DIGITS[] = L")!@#$%^&*(";
        return shiftDown ? SHIFTED_DIGITS[vkCode - '0']
                         : static_cast<wchar_t>(vkCode);
    }

    switch (vkCode) {
        case VK_SPACE:      return L' ';
        case VK_OEM_1:      return shiftDown ? L':' : L';';
        case VK_OEM_PLUS:   return shiftDown ? L'+' : L'=';
        case VK_OEM_COMMA:  return shiftDown ? L'<' : L',';
        case VK_OEM_MINUS:  return shiftDown ? L'_' : L'-';
        case VK_OEM_PERIOD: return shiftDown ? L'>' : L'.';
        case VK_OEM_2:      return shiftDown ? L'?' : L'/';
        case VK_OEM_3:      return shiftDown ? L'~' : L'`';
        case VK_OEM_4:      return shiftDown ? L'{' : L'[';
        case VK_OEM_5:      return shiftDown ? L'|' : L'\\';
        case VK_OEM_6:      return shiftDown ? L'}' : L']';
        case VK_OEM_7:      return shiftDown ? L'"' : L'\'';
        default:            return 0;
    }
}

void BrailleDisplayBridge::Reset() {
    m_injectedShiftDown = false;
    m_ateKeyWhileInjectedShift = false;
    m_lastToggleChordTick = 0;
    m_eatenPackets.clear();
    m_eatenVks.clear();
}

void BrailleDisplayBridge::ResetToggleChordState() {
    m_lastToggleChordTick = 0;
}

void BrailleDisplayBridge::HandleDecodedDotMask(unsigned char dotMask, BrailleEngine& engine) {
    if (dotMask == TOGGLE_MODE_DOT_MASK) {
        ULONGLONG now = GetTickCount64();
        if (m_lastToggleChordTick != 0 && (now - m_lastToggleChordTick) <= TOGGLE_MODE_WINDOW_MS) {
            m_lastToggleChordTick = 0;
            if (engine.GetInputMode() == InputMode::English) {
                // Remove the '^' emitted on the first tap before toggling back to Chinese
                InputInjector::SendVirtualKey(VK_BACK);
            }
            engine.ToggleInputMode();
            Logger::Instance().Log("BRIDGE", "Toggled Chinese/English mode via double-tap Dot 4+5+7 (^)");
            return;
        }

        m_lastToggleChordTick = now;
        if (engine.GetInputMode() == InputMode::English) {
            engine.ProcessExternalChord(dotMask);
        }
        return;
    }

    m_lastToggleChordTick = 0;
    engine.ProcessExternalChord(dotMask);
}

bool BrailleDisplayBridge::OnInjectedKeyEvent(WPARAM wParam, const KBDLLHOOKSTRUCT* pKbd, BrailleEngine& engine) {
    if (!pKbd || !engine.IsEnabled() || !BrailleDeviceDetector::Instance().IsDetectedFast()) {
        Reset();
        return false;
    }

    if (Settings::Instance().GetBrowseModeAction() == static_cast<int>(BrowseModeAction::ReleaseToNormalKeyboard) &&
        ScreenReaderContext::Instance().IsBrowseModeActiveFast()) {
        Reset();
        return false;
    }

    const bool isKeyDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
    const bool isKeyUp   = (wParam == WM_KEYUP   || wParam == WM_SYSKEYUP);
    if (!isKeyDown && !isKeyUp) {
        return false;
    }

    const DWORD vk = pKbd->vkCode;

    // Track injected Shift without ever triggering physical Shift-tap mode switch
    if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT) {
        if (isKeyDown) {
            m_injectedShiftDown = true;
        } else {
            m_injectedShiftDown = false;
            if (m_ateKeyWhileInjectedShift) {
                m_ateKeyWhileInjectedShift = false;
                // Break empty Shift-down/up sequence so Windows IME does not treat it as a Shift tap
                InputInjector::SendVirtualKey(0xE8, false);
            }
        }
        return false;
    }

    // Path 1: VK_PACKET (SendInput with KEYEVENTF_UNICODE, used by NVDA and modern screen readers)
    if (vk == VK_PACKET) {
        const wchar_t ch = static_cast<wchar_t>(pKbd->scanCode);

        if (isKeyUp) {
            auto it = m_eatenPackets.find(ch);
            if (it != m_eatenPackets.end() && it->second > 0) {
                if (--(it->second) <= 0) {
                    m_eatenPackets.erase(it);
                }
                return true;
            }
            return false;
        }

        // Space (ASCII space or empty Braille pattern U+2800)
        if (ch == L' ' || ch == 0x2800) {
            m_lastToggleChordTick = 0;
            engine.ProcessExternalChord(1 << 8);
            m_eatenPackets[ch]++;
            return true;
        }

        // Backspace / Dot 7 alone (0x08 or U+2840)
        if (ch == 0x08 || ch == 0x2840) {
            m_lastToggleChordTick = 0;
            if (engine.OnExternalBackspace()) {
                m_eatenPackets[ch]++;
                return true;
            }
            return false;
        }

        // Enter / Dot 8 alone (0x0D or U+2880)
        if (ch == 0x0D || ch == 0x2880) {
            m_lastToggleChordTick = 0;
            engine.OnExternalEnter();
            return false;
        }

        unsigned char dotMask = 0;
        if (DecodeCharToDotMask(ch, dotMask) && dotMask != 0) {
            HandleDecodedDotMask(dotMask, engine);
            m_eatenPackets[ch]++;
            return true;
        }

        return false;
    }

    // Path 2: Standard Virtual Key (used by JAWS / Narrator or hardware-mapped keys)
    if (isKeyUp) {
        auto it = m_eatenVks.find(vk);
        if (it != m_eatenVks.end() && it->second > 0) {
            if (--(it->second) <= 0) {
                m_eatenVks.erase(it);
            }
            return true;
        }
        return false;
    }

    if (vk == VK_SPACE) {
        m_lastToggleChordTick = 0;
        engine.ProcessExternalChord(1 << 8);
        m_eatenVks[vk]++;
        return true;
    }

    if (vk == Settings::Instance().GetCalibratedBackspaceVk()) {
        m_lastToggleChordTick = 0;
        if (engine.OnExternalBackspace()) {
            m_eatenVks[vk]++;
            return true;
        }
        return false;
    }

    if (vk == Settings::Instance().GetCalibratedEnterVk()) {
        m_lastToggleChordTick = 0;
        engine.OnExternalEnter();
        return false;
    }

    if (vk == VK_ESCAPE) {
        m_lastToggleChordTick = 0;
        engine.ResetState();
        return false;
    }

    const wchar_t ch = UsVirtualKeyToAscii(vk, m_injectedShiftDown);
    unsigned char dotMask = 0;
    if (ch != 0 && DecodeCharToDotMask(ch, dotMask) && dotMask != 0) {
        HandleDecodedDotMask(dotMask, engine);
        if (m_injectedShiftDown) {
            m_ateKeyWhileInjectedShift = true;
        }
        m_eatenVks[vk]++;
        return true;
    }

    return false;
}

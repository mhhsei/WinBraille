#include "braille_engine.h"
#include "braille_tables.h"
#include "screen_reader_context.h"
#include "sound_player.h"
#include "audio_controller.h"
#include "settings.h"
#include "input_injector.h"
#include "speech_announcer.h"
#include "logger.h"
#include "zhuyin_dict.h"
#include <algorithm>

BrailleEngine& BrailleEngine::Instance() {
    static BrailleEngine instance;
    return instance;
}

BrailleEngine::BrailleEngine()
    : m_enabled(true),
      m_mode(InputMode::Chinese),
      m_vkDot1('F'),
      m_vkDot2('D'),
      m_vkDot3('S'),
      m_vkDot4('J'),
      m_vkDot5('K'),
      m_vkDot6('L'),
      m_vkDot7('A'),
      m_vkDot8(VK_OEM_1), // ';'
      m_vkSpace(VK_SPACE),
      m_activeChordMask(0),
      m_engCapitalNext(false),
      m_engNumberMode(false)
{
}

DWORD BrailleEngine::CharToVk(wchar_t ch) const {
    if (ch >= L'a' && ch <= L'z') ch = ch - L'a' + L'A';
    if ((ch >= L'A' && ch <= L'Z') || (ch >= L'0' && ch <= L'9')) {
        return (DWORD)ch;
    }
    if (ch == L';' || ch == L':') return VK_OEM_1;
    if (ch == L'/' || ch == L'?') return VK_OEM_2;
    if (ch == L'`' || ch == L'~') return VK_OEM_3;
    if (ch == L'[' || ch == L'{') return VK_OEM_4;
    if (ch == L'\\' || ch == L'|') return VK_OEM_5;
    if (ch == L']' || ch == L'}') return VK_OEM_6;
    if (ch == L'\'' || ch == L'\"') return VK_OEM_7;
    if (ch == L',' || ch == L'<') return VK_OEM_COMMA;
    if (ch == L'.' || ch == L'>') return VK_OEM_PERIOD;
    if (ch == L'-' || ch == L'_') return VK_OEM_MINUS;
    if (ch == L'=' || ch == L'+') return VK_OEM_PLUS;
    return 0;
}

void BrailleEngine::Init(const std::wstring& configPath, const std::wstring& tablesDir) {
    LoadConfig(configPath);
    LoadTables(tablesDir);
}

void BrailleEngine::LoadConfig(const std::wstring& configPath) {
    wchar_t buf[64];

    auto readKey = [&](const wchar_t* keyName, DWORD defaultVk) -> DWORD {
        GetPrivateProfileStringW(L"點字鍵", keyName, L"", buf, 64, configPath.c_str());
        if (buf[0] != L'\0') {
            DWORD vk = CharToVk(buf[0]);
            if (vk != 0) return vk;
        }
        return defaultVk;
    };

    m_vkDot1 = readKey(L"1", 'F');
    m_vkDot2 = readKey(L"2", 'D');
    m_vkDot3 = readKey(L"3", 'S');
    m_vkDot4 = readKey(L"4", 'J');
    m_vkDot5 = readKey(L"5", 'K');
    m_vkDot6 = readKey(L"6", 'L');
    m_vkDot7 = readKey(L"7", 'A');
    m_vkDot8 = readKey(L"8", VK_OEM_1);

    if (Settings::Instance().IsDefaultEnglishMode()) {
        m_mode = InputMode::English;
    } else {
        m_mode = InputMode::Chinese;
    }
}

void BrailleEngine::LoadTables(const std::wstring& tablesDir) {
    // Tables are embedded in braille_tables.h
}

std::wstring BrailleEngine::GetKeyMappingSummary() const {
    auto vkToStr = [](DWORD vk) -> std::wstring {
        if (vk >= 'A' && vk <= 'Z') return std::wstring(1, (wchar_t)vk);
        if (vk == VK_OEM_1) return L";";
        if (vk == VK_OEM_COMMA) return L",";
        if (vk == VK_OEM_PERIOD) return L".";
        return L"?";
    };

    std::wstring s = L"點1=" + vkToStr(m_vkDot1) +
                     L", 點2=" + vkToStr(m_vkDot2) +
                     L", 點3=" + vkToStr(m_vkDot3) +
                     L", 點4=" + vkToStr(m_vkDot4) +
                     L", 點5=" + vkToStr(m_vkDot5) +
                     L", 點6=" + vkToStr(m_vkDot6) +
                     L", 點7=" + vkToStr(m_vkDot7) +
                     L", 點8=" + vkToStr(m_vkDot8);
    return s;
}

void BrailleEngine::SetEnabled(bool enabled) {
    if (m_enabled != enabled) {
        m_enabled = enabled;
        ResetState();
        if (m_enabled) {
            if (Settings::Instance().IsSpeechEnabled()) {
                SpeechAnnouncer::Instance().Speak(L"點字輸入");
            }
            SoundPlayer::Instance().Play(SoundType::TurnOn);
            Logger::Instance().Log("STATE", "Engine ENABLED (Braille mode)");
        } else {
            if (Settings::Instance().IsSpeechEnabled()) {
                SpeechAnnouncer::Instance().Speak(L"一般輸入");
            }
            SoundPlayer::Instance().Play(SoundType::TurnOff);
            Logger::Instance().Log("STATE", "Engine DISABLED (Normal typing)");
        }
    }
}

bool BrailleEngine::IsEnabled() const {
    return m_enabled;
}

void BrailleEngine::ToggleEnabled() {
    SetEnabled(!m_enabled);
}

void BrailleEngine::SetInputModeDirect(InputMode mode) {
    m_mode = mode;
    ResetState();
}

void BrailleEngine::SetInputMode(InputMode mode) {
    if (m_mode != mode) {
        ToggleInputMode();
    }
}

InputMode BrailleEngine::GetInputMode() const {
    return m_mode;
}

void BrailleEngine::ToggleInputMode() {
    InputMode targetMode = (m_mode == InputMode::Chinese) ? InputMode::English : InputMode::Chinese;
    if (targetMode == InputMode::Chinese) {
        InputInjector::EnsureChineseImeMode();
    } else {
        InputInjector::EnsureEnglishImeMode();
    }

    m_mode = targetMode;
    ResetState();

    if (m_mode == InputMode::Chinese) {
        if (Settings::Instance().IsSpeechEnabled()) {
            SpeechAnnouncer::Instance().Speak(L"中文模式");
        }
        SoundPlayer::Instance().Play(SoundType::ChineseMode);
        Logger::Instance().Log("MODE", "Switched to Chinese mode via JKL+Space / UI (Synced)");
    } else {
        if (Settings::Instance().IsSpeechEnabled()) {
            SpeechAnnouncer::Instance().Speak(L"英文模式");
        }
        SoundPlayer::Instance().Play(SoundType::EnglishMode);
        Logger::Instance().Log("MODE", "Switched to English mode via JKL+Space / UI (Synced)");
    }
}

void BrailleEngine::OnPhysicalShiftTap() {
    if (!m_enabled) return;
    InputMode targetMode = (m_mode == InputMode::Chinese) ? InputMode::English : InputMode::Chinese;
    if (targetMode == InputMode::Chinese) {
        InputInjector::EnsureChineseImeMode();
    } else {
        InputInjector::EnsureEnglishImeMode();
    }
    m_mode = targetMode;
    ResetState();
    if (m_mode == InputMode::Chinese) {
        if (Settings::Instance().IsSpeechEnabled()) {
            SpeechAnnouncer::Instance().Speak(L"中文模式");
        }
        SoundPlayer::Instance().Play(SoundType::ChineseMode);
        Logger::Instance().Log("MODE", "Switched to Chinese mode via physical Shift tap");
    } else {
        if (Settings::Instance().IsSpeechEnabled()) {
            SpeechAnnouncer::Instance().Speak(L"英文模式");
        }
        SoundPlayer::Instance().Play(SoundType::EnglishMode);
        Logger::Instance().Log("MODE", "Switched to English mode via physical Shift tap");
    }
}

void BrailleEngine::ResetState() {
    m_activeChordMask = 0;
    m_heldKeys.clear();
    m_syllableBuffer.clear();
    m_engCapitalNext = false;
    m_engNumberMode = false;
    m_browseNav.Reset();
}

void BrailleEngine::ProcessExternalChord(unsigned int chordMask) {
    if (!m_enabled) return;
    // Keep m_activeChordMask and m_heldKeys dedicated solely to the physical keyboard
    const bool physicalShiftHeld = ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
    ProcessChord(chordMask, physicalShiftHeld);
}

bool BrailleEngine::OnExternalBackspace() {
    if (!m_enabled) return false;
    if (m_browseNav.HasPendingPrefix() &&
        Settings::Instance().GetBrowseModeAction() == static_cast<int>(BrowseModeAction::BrailleSingleLetterNav) &&
        ScreenReaderContext::Instance().IsBrowseModeActiveFast()) {
        m_browseNav.Reset();
        SoundPlayer::Instance().Play(SoundType::Error);
        Logger::Instance().Log("BRIDGE", "External Backspace: Cancelled pending browse prefix");
        return true;
    }
    if (m_mode == InputMode::Chinese && !m_syllableBuffer.empty()) {
        m_syllableBuffer.pop_back();
        SoundPlayer::Instance().Play(SoundType::Error);
        Logger::Instance().Log("BRIDGE", "External Backspace: Popped Chinese syllable buffer");
        return true;
    }
    return false;
}

void BrailleEngine::OnExternalEnter() {
    m_syllableBuffer.clear();
    m_engNumberMode = false;
    m_engCapitalNext = false;
    m_browseNav.Reset();
    ScreenReaderContext::Instance().OnEnterKeyPressed();
}

int BrailleEngine::VkToDotNumber(DWORD vkCode) const {
    if (vkCode == m_vkDot1) return 1;
    if (vkCode == m_vkDot2) return 2;
    if (vkCode == m_vkDot3) return 3;
    if (vkCode == m_vkDot4) return 4;
    if (vkCode == m_vkDot5) return 5;
    if (vkCode == m_vkDot6) return 6;
    if (vkCode == m_vkDot7) return 7;
    if (vkCode == m_vkDot8) return 8;
    if (vkCode == m_vkSpace) return 9; // 9 = Space
    return 0;
}

bool BrailleEngine::OnKeyDown(DWORD vkCode) {
    if (!m_enabled) return false;

    int dot = VkToDotNumber(vkCode);
    if (dot > 0) {
        // Collect into chord bitmask
        if (dot >= 1 && dot <= 8) {
            m_activeChordMask |= (1 << (dot - 1));
        } else if (dot == 9) {
            m_activeChordMask |= (1 << 8); // bit 8 for space
        }
        m_heldKeys.insert(vkCode);
        return true; // eat key
    }

    // Special keys handling when in Braille mode
    if (vkCode == VK_BACK) {
        if (m_browseNav.HasPendingPrefix() &&
            Settings::Instance().GetBrowseModeAction() == static_cast<int>(BrowseModeAction::BrailleSingleLetterNav) &&
            ScreenReaderContext::Instance().IsBrowseModeActiveFast()) {
            m_browseNav.Reset();
            SoundPlayer::Instance().Play(SoundType::Error);
            return true;
        }
        if (m_mode == InputMode::Chinese && !m_syllableBuffer.empty()) {
            m_syllableBuffer.pop_back();
            // User requested: Only play sound on error/mistake
            SoundPlayer::Instance().Play(SoundType::Error);
            return true; // eat backspace because we popped an incomplete cell
        }
        return false; // pass backspace to OS
    }

    if (vkCode == VK_ESCAPE || vkCode == VK_RETURN) {
        m_syllableBuffer.clear();
        m_engNumberMode = false;
        m_engCapitalNext = false;
        m_browseNav.Reset();
        return false; // pass to OS
    }

    return false;
}

bool BrailleEngine::OnKeyUp(DWORD vkCode, bool physicalShiftHeld) {
    if (!m_enabled) return false;

    if (m_heldKeys.find(vkCode) != m_heldKeys.end()) {
        m_heldKeys.erase(vkCode);

        // When all keys belonging to this chord are released
        if (m_heldKeys.empty() && m_activeChordMask != 0) {
            unsigned int chord = m_activeChordMask;
            m_activeChordMask = 0;
            ProcessChord(chord, physicalShiftHeld);
        }
        return true; // eat keyup
    }

    return false;
}

void BrailleEngine::ProcessChord(unsigned int chordMask, bool physicalShiftHeld) {
    // 1. Check Mode Switch: Dots 4, 5, 6 (J, K, L) + Space (0x138)
    const unsigned int MODE_SWITCH_MASK = (1 << 3) | (1 << 4) | (1 << 5) | (1 << 8);
    if (chordMask == MODE_SWITCH_MASK) {
        ToggleInputMode();
        return;
    }

    // 2. Open Settings: Dots 2, 3, 4 (D, S, J) + Space (0x10E)
    const unsigned int SETTINGS_CHORD_MASK = (1 << 1) | (1 << 2) | (1 << 3) | (1 << 8);
    if (chordMask == SETTINGS_CHORD_MASK) {
        Logger::Instance().Log("CHORD", "Triggered Open Settings via DSJ+Space");
        if (m_openSettingsCallback) {
            m_openSettingsCallback();
        }
        return;
    }

    // 3. Toggle Mute / Unmute: Dots 1, 3, 4 (F, S, J) + Space (0x10D)
    const unsigned int MUTE_CHORD_MASK = (1 << 0) | (1 << 2) | (1 << 3) | (1 << 8);
    if (chordMask == MUTE_CHORD_MASK) {
        bool isMuted = false;
        if (AudioController::Instance().ToggleMasterMute(isMuted)) {
            if (isMuted) {
                Logger::Instance().Log("AUDIO", "System master volume MUTED via FSJ+Space");
                if (Settings::Instance().IsSpeechEnabled()) {
                    SpeechAnnouncer::Instance().Speak(L"靜音");
                }
            } else {
                Logger::Instance().Log("AUDIO", "System master volume UNMUTED via FSJ+Space");
                if (Settings::Instance().IsSpeechEnabled()) {
                    SpeechAnnouncer::Instance().Speak(L"恢復聲音");
                } else if (Settings::Instance().IsSoundEnabled()) {
                    SoundPlayer::Instance().Play(SoundType::Success);
                }
            }
        }
        return;
    }

    // 4. Volume Up +5%: Dots 3, 4, 6 (S, J, L) + Space (0x12C)
    const unsigned int VOL_UP_CHORD_MASK = (1 << 2) | (1 << 3) | (1 << 5) | (1 << 8);
    if (chordMask == VOL_UP_CHORD_MASK) {
        int newVol = AudioController::Instance().AdjustMasterVolume(+0.05f);
        if (newVol >= 0) {
            Logger::Instance().LogFormat("AUDIO", "System master volume +5%% -> %d%% via SJL+Space", newVol);
            if (Settings::Instance().IsSpeechEnabled()) {
                SpeechAnnouncer::Instance().Speak(L"音量 " + std::to_wstring(newVol));
            } else if (Settings::Instance().IsSoundEnabled()) {
                SoundPlayer::Instance().Play(SoundType::Success);
            }
        }
        return;
    }

    // 5. Volume Down -5%: Dots 3, 6 (S, L) + Space (0x124)
    const unsigned int VOL_DOWN_CHORD_MASK = (1 << 2) | (1 << 5) | (1 << 8);
    if (chordMask == VOL_DOWN_CHORD_MASK) {
        int newVol = AudioController::Instance().AdjustMasterVolume(-0.05f);
        if (newVol >= 0) {
            Logger::Instance().LogFormat("AUDIO", "System master volume -5%% -> %d%% via SL+Space", newVol);
            if (Settings::Instance().IsSpeechEnabled()) {
                SpeechAnnouncer::Instance().Speak(L"音量 " + std::to_wstring(newVol));
            } else if (Settings::Instance().IsSoundEnabled()) {
                SoundPlayer::Instance().Play(SoundType::Error);
            }
        }
        return;
    }

    // 6. Media Play/Pause: Dots 3, 5, 6 (S, K, L) + Space (0x134)
    const unsigned int MEDIA_PLAY_PAUSE_MASK = (1 << 2) | (1 << 4) | (1 << 5) | (1 << 8);
    if (chordMask == MEDIA_PLAY_PAUSE_MASK) {
        m_syllableBuffer.clear();
        AudioController::Instance().PlayPause();
        Logger::Instance().Log("MEDIA", "Dispatched Play/Pause via SKL+Space");
        if (Settings::Instance().IsSpeechEnabled()) {
            SpeechAnnouncer::Instance().Speak(L"播放或暫停");
        } else if (Settings::Instance().IsSoundEnabled()) {
            SoundPlayer::Instance().Play(SoundType::KeyChord);
        }
        return;
    }

    // 7. Media Previous Track: Dots 2, 3 (D, S) + Space (0x106)
    const unsigned int MEDIA_PREV_TRACK_MASK = (1 << 1) | (1 << 2) | (1 << 8);
    if (chordMask == MEDIA_PREV_TRACK_MASK) {
        m_syllableBuffer.clear();
        AudioController::Instance().PrevTrack();
        Logger::Instance().Log("MEDIA", "Dispatched Previous Track via DS+Space");
        if (Settings::Instance().IsSpeechEnabled()) {
            SpeechAnnouncer::Instance().Speak(L"上一首");
        } else if (Settings::Instance().IsSoundEnabled()) {
            SoundPlayer::Instance().Play(SoundType::TurnOff);
        }
        return;
    }

    // 8. Media Next Track: Dot 2 (D) + Space (0x102)
    const unsigned int MEDIA_NEXT_TRACK_MASK = (1 << 1) | (1 << 8);
    if (chordMask == MEDIA_NEXT_TRACK_MASK) {
        m_syllableBuffer.clear();
        AudioController::Instance().NextTrack();
        Logger::Instance().Log("MEDIA", "Dispatched Next Track via D+Space");
        if (Settings::Instance().IsSpeechEnabled()) {
            SpeechAnnouncer::Instance().Speak(L"下一首");
        } else if (Settings::Instance().IsSoundEnabled()) {
            SoundPlayer::Instance().Play(SoundType::Success);
        }
        return;
    }

    // 9. Read Typing Toggle: Dots 1, 3, 4, 5 (F, S, J, K) + Space (0x11D)
    const unsigned int READ_TYPING_CHORD_MASK = (1 << 0) | (1 << 2) | (1 << 3) | (1 << 4) | (1 << 8);
    if (chordMask == READ_TYPING_CHORD_MASK) {
        m_syllableBuffer.clear();
        bool newState = !Settings::Instance().IsReadTypingEnabled();
        Settings::Instance().SetReadTypingEnabled(newState);
        if (Settings::Instance().IsSoundEnabled()) {
            SoundPlayer::Instance().Play(newState ? SoundType::ReadTypingOn : SoundType::ReadTypingOff);
        }
        if (Settings::Instance().IsSpeechEnabled()) {
            SpeechAnnouncer::Instance().Speak(newState ? L"開啟打字朗讀" : L"關閉打字朗讀");
        }
        Logger::Instance().LogFormat("CHORD", "ReadTyping toggled to %d via FSJK+Space", newState ? 1 : 0);
        return;
    }

    // 10. Manual Browse / Edit Mode Toggle: Dots 1, 2 (F, D) + Space (0x103)
    const unsigned int BROWSE_TOGGLE_CHORD_MASK = (1 << 0) | (1 << 1) | (1 << 8);
    if (chordMask == BROWSE_TOGGLE_CHORD_MASK) {
        ResetState();
        InteractionMode newMode = ScreenReaderContext::Instance().ToggleManualModeOverride();
        const bool isBrowse = (newMode == InteractionMode::Browse);
        if (Settings::Instance().IsSoundEnabled()) {
            SoundPlayer::Instance().Play(isBrowse ? SoundType::KeyChord : SoundType::Success);
        }
        if (Settings::Instance().IsSpeechEnabled()) {
            SpeechAnnouncer::Instance().Speak(isBrowse ? L"瀏覽模式" : L"編輯模式");
        }
        return;
    }

    bool hasSpace = (chordMask & (1 << 8)) != 0;
    unsigned char dotMask = (unsigned char)(chordMask & 0xFF);

    Logger::Instance().LogFormat("CHORD", "Chord: mask=0x%03X (dotMask=0x%02X, hasSpace=%d)", chordMask, dotMask, hasSpace);

    // 11. Browse Mode Single-Letter Navigation (active when BrowseModeAction == 2 and in Browse Mode)
    if (Settings::Instance().GetBrowseModeAction() == static_cast<int>(BrowseModeAction::BrailleSingleLetterNav) &&
        ScreenReaderContext::Instance().IsBrowseModeActiveFast()) {
        m_syllableBuffer.clear();
        ActiveScreenReader reader = ScreenReaderContext::Instance().GetActiveScreenReaderFast();
        NavCommand cmd = m_browseNav.TranslateChord(dotMask, hasSpace, physicalShiftHeld, reader);
        if (cmd.pendingPrefix) {
            Logger::Instance().LogFormat("NAV", "Pending browse prefix: dotMask=0x%02X", (unsigned int)dotMask);
            return;
        }
        if (cmd.valid && cmd.vk != 0) {
            InputInjector::SendNavigationKey(cmd.vk, cmd.shift, cmd.ctrl);
            if (cmd.vk == VK_RETURN) {
                ScreenReaderContext::Instance().OnEnterKeyPressed();
            }
            Logger::Instance().LogFormat("NAV", "Dispatched browse key vk=0x%02X shift=%d ctrl=%d reader=%d",
                                         (unsigned int)cmd.vk, cmd.shift ? 1 : 0, cmd.ctrl ? 1 : 0, (int)reader);
            if (Settings::Instance().IsReadTypingEnabled() && cmd.labelZh && cmd.labelZh[0] != L'\0') {
                SpeechAnnouncer::Instance().Speak(cmd.labelZh);
            }
        } else {
            Logger::Instance().LogFormat("NAV", "Unsupported browse chord: dotMask=0x%02X hasSpace=%d reader=%d",
                                         (unsigned int)dotMask, hasSpace ? 1 : 0, (int)reader);
            SoundPlayer::Instance().Play(SoundType::Error);
        }
        return;
    }

    // 2. 8-Dot Braille Control Keys:
    // Dot 7 alone (bit 6 = 0x40): Backspace
    if (dotMask == 0x40 && !hasSpace) {
        if (m_mode == InputMode::Chinese && !m_syllableBuffer.empty()) {
            m_syllableBuffer.pop_back();
            SoundPlayer::Instance().Play(SoundType::Error);
            Logger::Instance().Log("CHORD", "Dot 7 alone: Popped Chinese buffer");
        } else {
            InputInjector::SendVirtualKey(VK_BACK);
            Logger::Instance().Log("CHORD", "Dot 7 alone: Sent Backspace");
            if (Settings::Instance().IsReadTypingEnabled()) {
                SpeechAnnouncer::Instance().Speak(L"退格");
            }
        }
        return;
    }

    // Dot 8 alone (bit 7 = 0x80): Enter / Return
    if (dotMask == 0x80 && !hasSpace) {
        if (m_mode == InputMode::Chinese) {
            m_syllableBuffer.clear();
        }
        InputInjector::SendVirtualKey(VK_RETURN);
        Logger::Instance().Log("CHORD", "Dot 8 alone: Sent Enter");
        return;
    }

    // Dot 7 + Dot 8 together (0xC0): Escape
    if (dotMask == 0xC0 && !hasSpace) {
        ResetState();
        InputInjector::SendVirtualKey(VK_ESCAPE);
        ScreenReaderContext::Instance().ClearManualEditOverrideOnEscape();
        Logger::Instance().Log("CHORD", "Dot 7+8: Sent Escape");
        return;
    }

    if (m_mode == InputMode::English) {
        if (hasSpace && dotMask == 0) {
            // Space alone
            InputInjector::SendVirtualKey(VK_SPACE);
            m_engNumberMode = false;
            m_engCapitalNext = false;
            if (Settings::Instance().IsReadTypingEnabled()) {
                SpeechAnnouncer::Instance().Speak(L"空格");
            }
        } else {
            ProcessEnglishChord(dotMask);
        }
    } else {
        ProcessChineseChord(dotMask, hasSpace);
    }
}

void BrailleEngine::ProcessEnglishChord(unsigned char dotMask) {
    if (dotMask == 0) return;

    unsigned char bVal = BRAILLE_ASCII_TABLE[dotMask];
    if (bVal >= 33 && bVal <= 126) {
        wchar_t outChar = (wchar_t)bVal;
        InputInjector::EnsureEnglishImeMode();
        InputInjector::SendUnicode(outChar);
        Logger::Instance().LogFormat("ENGLISH", "Emitted char: '%lc' (dotMask=0x%02X)", outChar, (unsigned int)dotMask);
        if (Settings::Instance().IsReadTypingEnabled()) {
            const wchar_t* punc = LookupPunctuationSound(outChar);
            if (punc) {
                SpeechAnnouncer::Instance().Speak(punc);
            } else {
                wchar_t s[2] = { outChar, 0 };
                SpeechAnnouncer::Instance().Speak(s);
            }
        }
    } else {
        // Unrecognized chord: error sound
        Logger::Instance().LogFormat("ERROR", "Unrecognized English chord: dotMask=0x%02X (bVal=0x%02X)", dotMask, (unsigned int)bVal);
        SoundPlayer::Instance().Play(SoundType::Error);
    }
}

void BrailleEngine::ProcessChineseChord(unsigned char dotMask, bool isSpaceChord) {
    // Case 1: Space pressed alone
    if (isSpaceChord && dotMask == 0) {
        if (!m_syllableBuffer.empty()) {
            // Check A: Does buffer + " " match a punctuation in EMBEDDED_SIGN_TABLE?
            // (e.g. "2 " -> "，", "- " -> "。", ", " -> "、", "l " -> "！", "n " -> "？", "; " -> "；")
            std::string puncKey = m_syllableBuffer + " ";
            for (size_t i = 0; i < EMBEDDED_SIGN_COUNT; ++i) {
                if (puncKey == EMBEDDED_SIGN_TABLE[i].braille) {
                    InputInjector::SendUnicode(EMBEDDED_SIGN_TABLE[i].symbol);
                    Logger::Instance().LogFormat("SIGN", "Emitted single-cell punctuation: %ls", EMBEDDED_SIGN_TABLE[i].symbol);
                    if (Settings::Instance().IsReadTypingEnabled()) {
                        const wchar_t* punc = LookupPunctuationSound(EMBEDDED_SIGN_TABLE[i].symbol[0]);
                        if (punc) {
                            SpeechAnnouncer::Instance().Speak(punc);
                        } else {
                            SpeechAnnouncer::Instance().Speak(EMBEDDED_SIGN_TABLE[i].symbol);
                        }
                    }
                    m_syllableBuffer.clear();
                    return; // Normal typing: silent
                }
            }

            // Check B: Does buffer match a syllable with 1st tone (mask 0x01)?
            for (size_t i = 0; i < EMBEDDED_PHN_COUNT; ++i) {
                if (m_syllableBuffer == EMBEDDED_PHN_TABLE[i].braille) {
                    if (EMBEDDED_PHN_TABLE[i].tone_mask & 0x01) {
                        // Found 1st tone syllable! Send Zhuyin keys + Space to IME
                        std::string keys = std::string(EMBEDDED_PHN_TABLE[i].zhuyin) + " ";
                        InputInjector::SendZhuyinKeys(keys);
                        Logger::Instance().LogFormat("PHONETIC", "Emitted 1st tone syllable: '%s' -> '%s'", m_syllableBuffer.c_str(), keys.c_str());
                        if (Settings::Instance().IsReadTypingEnabled()) {
                            const wchar_t* snd = LookupZhuyinSound(keys.c_str());
                            if (snd) {
                                SpeechAnnouncer::Instance().Speak(snd);
                            }
                        }
                        m_syllableBuffer.clear();
                        return; // Normal typing: silent
                    }
                }
            }

            // If neither matched: error sound
            Logger::Instance().LogFormat("ERROR", "Unmatched Chinese buffer on space: '%s'", m_syllableBuffer.c_str());
            m_syllableBuffer.clear();
            SoundPlayer::Instance().Play(SoundType::Error);
            return;
        } else {
            // Buffer empty: just send a normal space
            InputInjector::SendVirtualKey(VK_SPACE);
            if (Settings::Instance().IsReadTypingEnabled()) {
                SpeechAnnouncer::Instance().Speak(L"空格");
            }
            return;
        }
    }

    if (dotMask == 0) return;

    char bChar = (char)BRAILLE_ASCII_TABLE[dotMask];
    m_syllableBuffer.push_back(bChar);

    // =========================================================================
    // STEP 1: Phonetic Syllable + Tone Check (Priority 1, matching BKey 0x402bf0)
    // =========================================================================
    // A syllable is complete when the last cell is a valid tone (Tones 1-5)
    // and the prefix matches an entry in Phn.tbl allowing that tone.
    if (m_syllableBuffer.size() >= 2) {
        char lastCell = m_syllableBuffer.back();
        for (int t = 0; t < 5; ++t) {
            if (lastCell == BRAILLE_TONES[t].braille_char) {
                std::string prefix = m_syllableBuffer.substr(0, m_syllableBuffer.size() - 1);
                for (size_t i = 0; i < EMBEDDED_PHN_COUNT; ++i) {
                    if (prefix == EMBEDDED_PHN_TABLE[i].braille) {
                        if (EMBEDDED_PHN_TABLE[i].tone_mask & BRAILLE_TONES[t].mask) {
                            // Exact syllable + tone match! (e.g. "." + "1" -> "u;6" -> 楊)
                            std::string keys = std::string(EMBEDDED_PHN_TABLE[i].zhuyin);
                            char toneK = BRAILLE_TONES[t].zhuyin_key;
                            if (toneK != ' ') {
                                keys.push_back(toneK);
                            } else {
                                keys.push_back(' ');
                            }
                            InputInjector::SendZhuyinKeys(keys);
                            Logger::Instance().LogFormat("PHONETIC", "Emitted syllable: '%s' -> '%s'", m_syllableBuffer.c_str(), keys.c_str());
                            if (Settings::Instance().IsReadTypingEnabled()) {
                                const wchar_t* snd = LookupZhuyinSound(keys.c_str());
                                if (snd) {
                                    SpeechAnnouncer::Instance().Speak(snd);
                                }
                            }
                            m_syllableBuffer.clear();
                            return; // Normal typing: silent
                        }
                    }
                }
            }
        }
    }

    // =========================================================================
    // STEP 2: Exact Symbol Match (Priority 2, matching BKey 0x402cf0)
    // =========================================================================
    for (size_t i = 0; i < EMBEDDED_SIGN_COUNT; ++i) {
        if (m_syllableBuffer == EMBEDDED_SIGN_TABLE[i].braille) {
            InputInjector::SendUnicode(EMBEDDED_SIGN_TABLE[i].symbol);
            Logger::Instance().LogFormat("SIGN", "Emitted multi-cell symbol: %ls", EMBEDDED_SIGN_TABLE[i].symbol);
            if (Settings::Instance().IsReadTypingEnabled()) {
                const wchar_t* punc = LookupPunctuationSound(EMBEDDED_SIGN_TABLE[i].symbol[0]);
                if (punc) {
                    SpeechAnnouncer::Instance().Speak(punc);
                } else {
                    SpeechAnnouncer::Instance().Speak(EMBEDDED_SIGN_TABLE[i].symbol);
                }
            }
            m_syllableBuffer.clear();
            return; // Normal typing: silent
        }
    }

    // =========================================================================
    // STEP 3: Valid Prefix Check (Priority 3, matching BKey 0x402d80)
    // =========================================================================
    // Check if buffer is a prefix of any syllable in Phn.tbl
    bool isPhnPrefix = false;
    for (size_t i = 0; i < EMBEDDED_PHN_COUNT; ++i) {
        const char* phnB = EMBEDDED_PHN_TABLE[i].braille;
        size_t phnLen = strlen(phnB);
        if (m_syllableBuffer.size() <= phnLen) {
            if (strncmp(phnB, m_syllableBuffer.c_str(), m_syllableBuffer.size()) == 0) {
                isPhnPrefix = true;
                break;
            }
        }
    }

    // Check if buffer is a prefix of any symbol in EMBEDDED_SIGN_TABLE
    bool isSignPrefix = false;
    for (size_t i = 0; i < EMBEDDED_SIGN_COUNT; ++i) {
        const char* signB = EMBEDDED_SIGN_TABLE[i].braille;
        size_t signLen = strlen(signB);
        if (m_syllableBuffer.size() < signLen) {
            if (strncmp(signB, m_syllableBuffer.c_str(), m_syllableBuffer.size()) == 0) {
                isSignPrefix = true;
                break;
            }
        }
    }

    if (isPhnPrefix || isSignPrefix) {
        // Valid syllable or symbol in progress: wait silently for next chord
        return;
    }

    // Neither valid prefix nor complete syllable/symbol: error!
    Logger::Instance().LogFormat("ERROR", "Invalid Chinese chord/prefix: '%s'", m_syllableBuffer.c_str());
    m_syllableBuffer.clear();
    SoundPlayer::Instance().Play(SoundType::Error);
}

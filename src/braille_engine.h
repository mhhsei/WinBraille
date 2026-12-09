#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <unordered_map>
#include <set>
#include <functional>
#include "browse_navigator.h"

enum class InputMode {
    Chinese,
    English
};

class BrailleEngine {
public:
    static BrailleEngine& Instance();

    void Init(const std::wstring& configPath, const std::wstring& tablesDir);

    // Toggle entire engine ON / OFF
    void SetEnabled(bool enabled);
    bool IsEnabled() const;
    void ToggleEnabled();

    const std::string& GetSyllableBuffer() const { return m_syllableBuffer; }
    bool HasHeldKeys() const { return !m_heldKeys.empty(); }

    // Mode: Chinese vs English
    void SetInputMode(InputMode mode);
    void SetInputModeDirect(InputMode mode);
    InputMode GetInputMode() const;
    void ToggleInputMode();
    void OnPhysicalShiftTap();

    // Callback when DSJ+Space chord triggers settings dialog
    void SetOpenSettingsCallback(std::function<void()> cb) { m_openSettingsCallback = cb; }

    // Keyboard Hook Handler: returns true if key was consumed
    bool OnKeyDown(DWORD vkCode);
    bool OnKeyUp(DWORD vkCode, bool physicalShiftHeld = false);

    // External braille display entry points (used by BrailleDisplayBridge)
    void ProcessExternalChord(unsigned int chordMask);
    bool OnExternalBackspace();
    void OnExternalEnter();

    // Reset current chord and buffers
    void ResetState();

    // Key mapping info for UI
    std::wstring GetKeyMappingSummary() const;

private:
    BrailleEngine();

    bool m_enabled;
    InputMode m_mode;

    // Configured Virtual Key Codes for 8 dots + space
    DWORD m_vkDot1;
    DWORD m_vkDot2;
    DWORD m_vkDot3;
    DWORD m_vkDot4;
    DWORD m_vkDot5;
    DWORD m_vkDot6;
    DWORD m_vkDot7;
    DWORD m_vkDot8;
    DWORD m_vkSpace;

    // Chord state machine
    unsigned int m_activeChordMask;
    std::set<DWORD> m_heldKeys;

    // English mode modifiers
    bool m_engCapitalNext;
    bool m_engNumberMode;

    // Chinese mode buffer
    std::string m_syllableBuffer;

    BrowseNavigator m_browseNav;

    std::function<void()> m_openSettingsCallback;

    // Lookups
    void LoadConfig(const std::wstring& configPath);
    void LoadTables(const std::wstring& tablesDir);

    void ProcessChord(unsigned int chordMask, bool physicalShiftHeld = false);
    void ProcessEnglishChord(unsigned char dotMask);
    void ProcessChineseChord(unsigned char dotMask, bool isSpaceChord);

    // Helpers
    int VkToDotNumber(DWORD vkCode) const;
    DWORD CharToVk(wchar_t ch) const;
};

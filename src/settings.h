#pragma once
#include <string>

class Settings {
public:
    static Settings& Instance();

    void Init(const std::wstring& exeDir);

    bool IsAutoStartEnabled() const;
    bool SetAutoStart(bool enable);
    bool MigrateLegacyAutoStartIfNeeded();

    bool IsLogEnabled() const;
    void SetLogEnabled(bool enable);

    // Sound and Speech toggles
    bool IsSoundEnabled() const;
    void SetSoundEnabled(bool enable);

    bool IsSpeechEnabled() const;
    void SetSpeechEnabled(bool enable);

    // Read Typing toggle (邊打邊念)
    bool IsReadTypingEnabled() const;
    void SetReadTypingEnabled(bool enable);

    // Default input mode: Chinese (false) vs English (true)
    bool IsDefaultEnglishMode() const;
    void SetDefaultEnglishMode(bool isEnglish);

    // Braille Display calibration fallback (only for unrecognized legacy serial adapters)
    bool IsBrailleDisplayFallbackEnabled() const;
    void SetBrailleDisplayFallbackEnabled(bool enable);

    unsigned long GetCalibratedBackspaceVk() const;
    void SetCalibratedBackspaceVk(unsigned long vk);

    unsigned long GetCalibratedEnterVk() const;
    void SetCalibratedEnterVk(unsigned long vk);

    // Custom sound file paths (index corresponds to SoundType: 0..8)
    std::wstring GetSoundPath(int soundTypeIndex) const;
    void SetSoundPath(int soundTypeIndex, const std::wstring& path);

    static std::wstring GetSoundKeyName(int soundTypeIndex);

    std::wstring GetIniPath() const { return m_iniPath; }
    std::wstring GetExePath() const { return m_exePath; }
    std::wstring GetExeDir() const { return m_exeDir; }

private:
    Settings();
    std::wstring m_exeDir;
    std::wstring m_exePath;
    std::wstring m_iniPath;
};

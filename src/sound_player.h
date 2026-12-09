#pragma once
#include <windows.h>
#include <string>

enum class SoundType {
    TurnOn = 0,
    TurnOff = 1,
    ChineseMode = 2,
    EnglishMode = 3,
    KeyChord = 4,
    Success = 5,
    Error = 6,
    ReadTypingOn = 7,
    ReadTypingOff = 8,
    Count = 9
};

class SoundPlayer {
public:
    static SoundPlayer& Instance();

    void Init(const std::wstring& baseDir);
    void SetEnabled(bool enabled);
    bool IsEnabled() const;

    void Play(SoundType type);
    void PlayFile(const std::wstring& path);

    std::wstring GetDefaultFilename(SoundType type) const;
    std::wstring GetEventName(SoundType type) const;
    std::wstring ResolvePathCandidate(const std::wstring& rawPath) const;
    std::wstring ResolveSoundPath(SoundType type) const;
    static std::wstring NormalizePathForIni(const std::wstring& rawPath, const std::wstring& baseDir);

private:
    SoundPlayer() : m_enabled(true) {}
    std::wstring m_baseDir;
    bool m_enabled;
};

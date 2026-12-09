#include "sound_player.h"
#include "settings.h"
#include <mmsystem.h>
#include <shlwapi.h>
#include <cwctype>

namespace {

bool FileExistsNoDir(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD attr = GetFileAttributesW(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

std::wstring NormalizeSlashes(const std::wstring& s) {
    std::wstring out = s;
    for (wchar_t& ch : out) {
        if (ch == L'/') ch = L'\\';
    }
    while (!out.empty() && out.back() == L'\\') {
        out.pop_back();
    }
    return out;
}

bool StartsWithInsensitive(const std::wstring& text, const std::wstring& prefix) {
    if (text.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (towlower(text[i]) != towlower(prefix[i])) return false;
    }
    return true;
}

} // namespace

SoundPlayer& SoundPlayer::Instance() {
    static SoundPlayer instance;
    return instance;
}

void SoundPlayer::Init(const std::wstring& baseDir) {
    m_baseDir = baseDir;
}

void SoundPlayer::SetEnabled(bool enabled) {
    m_enabled = enabled;
}

bool SoundPlayer::IsEnabled() const {
    return m_enabled;
}

std::wstring SoundPlayer::GetDefaultFilename(SoundType type) const {
    switch (type) {
        case SoundType::TurnOn:
            return L"turn_on.wav";
        case SoundType::TurnOff:
            return L"turn_off.wav";
        case SoundType::ChineseMode:
            return L"mode_chinese.wav";
        case SoundType::EnglishMode:
            return L"mode_english.wav";
        case SoundType::KeyChord:
            return L"key_chord.wav";
        case SoundType::Success:
            return L"success.wav";
        case SoundType::Error:
            return L"Beep.Wav";
        case SoundType::ReadTypingOn:
            return L"read_on.wav";
        case SoundType::ReadTypingOff:
            return L"read_off.wav";
        default:
            return L"";
    }
}

std::wstring SoundPlayer::GetEventName(SoundType type) const {
    switch (type) {
        case SoundType::TurnOn:
            return L"1. 啟用點字 (TurnOn)";
        case SoundType::TurnOff:
            return L"2. 停用點字 (TurnOff)";
        case SoundType::ChineseMode:
            return L"3. 中文模式 (ChineseMode)";
        case SoundType::EnglishMode:
            return L"4. 英文模式 (EnglishMode)";
        case SoundType::KeyChord:
            return L"5. 點字擊鍵 (KeyChord)";
        case SoundType::Success:
            return L"6. 輸入成功 (Success)";
        case SoundType::Error:
            return L"7. 輸入錯誤 (Error)";
        case SoundType::ReadTypingOn:
            return L"8. 開啟打字朗讀 (ReadTypingOn)";
        case SoundType::ReadTypingOff:
            return L"9. 關閉打字朗讀 (ReadTypingOff)";
        default:
            return L"未知事件";
    }
}

std::wstring SoundPlayer::NormalizePathForIni(const std::wstring& rawPath, const std::wstring& baseDir) {
    if (rawPath.empty() || baseDir.empty()) return rawPath;

    std::wstring normBase = NormalizeSlashes(baseDir);
    if (normBase.empty()) return rawPath;

    std::wstring normRaw = rawPath;
    for (wchar_t& ch : normRaw) {
        if (ch == L'/') ch = L'\\';
    }

    std::wstring soundsPrefix = normBase + L"\\sounds\\";
    if (StartsWithInsensitive(normRaw, soundsPrefix)) {
        return normRaw.substr(soundsPrefix.size());
    }

    std::wstring basePrefix = normBase + L"\\";
    if (StartsWithInsensitive(normRaw, basePrefix)) {
        return normRaw.substr(basePrefix.size());
    }

    return rawPath;
}

std::wstring SoundPlayer::ResolvePathCandidate(const std::wstring& rawPath) const {
    if (rawPath.empty()) return L"";

    if (FileExistsNoDir(rawPath)) {
        return rawPath;
    }

    if (!m_baseDir.empty()) {
        std::wstring p1 = m_baseDir + L"\\" + rawPath;
        if (FileExistsNoDir(p1)) return p1;

        std::wstring p2 = m_baseDir + L"\\sounds\\" + rawPath;
        if (FileExistsNoDir(p2)) return p2;

        // If INI holds a stale absolute path from another folder/PC, auto-fallback by filename beside the exe
        size_t pos = rawPath.find_last_of(L"\\/");
        if (pos != std::wstring::npos && pos + 1 < rawPath.size()) {
            std::wstring baseName = rawPath.substr(pos + 1);
            std::wstring p3 = m_baseDir + L"\\sounds\\" + baseName;
            if (FileExistsNoDir(p3)) return p3;

            std::wstring p4 = m_baseDir + L"\\" + baseName;
            if (FileExistsNoDir(p4)) return p4;
        }
    }

    return L"";
}

std::wstring SoundPlayer::ResolveSoundPath(SoundType type) const {
    std::wstring custom = Settings::Instance().GetSoundPath((int)type);
    std::wstring resolved = ResolvePathCandidate(custom);
    if (!resolved.empty()) {
        return resolved;
    }

    std::wstring defaultName = GetDefaultFilename(type);
    resolved = ResolvePathCandidate(defaultName);
    if (!resolved.empty()) {
        return resolved;
    }

    if (type == SoundType::Error) {
        resolved = ResolvePathCandidate(L"Beepdn.Wav");
        if (!resolved.empty()) return resolved;
    }

    return L"";
}

void SoundPlayer::PlayFile(const std::wstring& path) {
    if (path.empty()) return;

    std::wstring ext;
    size_t dotPos = path.find_last_of(L'.');
    if (dotPos != std::wstring::npos) {
        ext = path.substr(dotPos);
        for (auto& c : ext) c = towlower(c);
    }

    if (ext == L".wav") {
        PlaySoundW(path.c_str(), NULL, SND_ASYNC | SND_FILENAME | SND_NODEFAULT);
    } else {
        // Use Windows Media Control Interface (MCI) for mp3 / wma / etc.
        mciSendStringW(L"close BKeyPlaySound", NULL, 0, NULL);
        std::wstring openCmd = L"open \"" + path + L"\" type mpegvideo alias BKeyPlaySound";
        if (mciSendStringW(openCmd.c_str(), NULL, 0, NULL) == 0) {
            mciSendStringW(L"play BKeyPlaySound from 0", NULL, 0, NULL);
        } else {
            // Fallback to PlaySoundW
            PlaySoundW(path.c_str(), NULL, SND_ASYNC | SND_FILENAME | SND_NODEFAULT);
        }
    }
}

void SoundPlayer::Play(SoundType type) {
    if (!m_enabled || !Settings::Instance().IsSoundEnabled()) return;

    std::wstring path = ResolveSoundPath(type);
    if (!path.empty()) {
        PlayFile(path);
    } else {
        // Fallback standard beep
        switch (type) {
            case SoundType::TurnOn:
            case SoundType::Success:
            case SoundType::ReadTypingOn:
                MessageBeep(MB_OK);
                break;
            case SoundType::TurnOff:
            case SoundType::Error:
            case SoundType::ReadTypingOff:
                MessageBeep(MB_ICONHAND);
                break;
            default:
                MessageBeep(0xFFFFFFFF);
                break;
        }
    }
}

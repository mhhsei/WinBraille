#include "settings.h"
#include <windows.h>
#include <shlwapi.h>

Settings& Settings::Instance() {
    static Settings instance;
    return instance;
}

Settings::Settings() {}

void Settings::Init(const std::wstring& exeDir) {
    m_exeDir = exeDir;
    m_iniPath = exeDir + L"\\BKey.ini";

    wchar_t exePathBuf[MAX_PATH] = { 0 };
    GetModuleFileNameW(NULL, exePathBuf, MAX_PATH);
    m_exePath = exePathBuf;
}

bool Settings::IsAutoStartEnabled() const {
    HKEY hKey = NULL;
    LONG res = RegOpenKeyExW(HKEY_CURRENT_USER,
                             L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                             0, KEY_READ, &hKey);
    if (res != ERROR_SUCCESS) return false;

    wchar_t buf[MAX_PATH] = { 0 };
    DWORD dwType = REG_SZ;
    DWORD dwSize = sizeof(buf);
    res = RegQueryValueExW(hKey, L"WinBraille", NULL, &dwType, (LPBYTE)buf, &dwSize);
    if (res != ERROR_SUCCESS) {
        res = RegQueryValueExW(hKey, L"BKey_Standalone", NULL, &dwType, (LPBYTE)buf, &dwSize);
    }
    RegCloseKey(hKey);

    return (res == ERROR_SUCCESS);
}

bool Settings::SetAutoStart(bool enable) {
    HKEY hKey = NULL;
    LONG res = RegOpenKeyExW(HKEY_CURRENT_USER,
                             L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                             0, KEY_WRITE, &hKey);
    if (res != ERROR_SUCCESS) return false;

    // Clean up old BKey_Standalone entry if present
    RegDeleteValueW(hKey, L"BKey_Standalone");

    if (enable) {
        std::wstring quotedPath = L"\"" + m_exePath + L"\"";
        res = RegSetValueExW(hKey, L"WinBraille", 0, REG_SZ,
                             (const BYTE*)quotedPath.c_str(),
                             (DWORD)((quotedPath.length() + 1) * sizeof(wchar_t)));
    } else {
        res = RegDeleteValueW(hKey, L"WinBraille");
    }
    RegCloseKey(hKey);
    return (res == ERROR_SUCCESS);
}

bool Settings::IsLogEnabled() const {
    return GetPrivateProfileIntW(L"General", L"EnableLog", 0, m_iniPath.c_str()) != 0;
}

void Settings::SetLogEnabled(bool enable) {
    WritePrivateProfileStringW(L"General", L"EnableLog", enable ? L"1" : L"0", m_iniPath.c_str());
}

bool Settings::IsSoundEnabled() const {
    // Enabled by default (1)
    return GetPrivateProfileIntW(L"General", L"EnableSound", 1, m_iniPath.c_str()) != 0;
}

void Settings::SetSoundEnabled(bool enable) {
    WritePrivateProfileStringW(L"General", L"EnableSound", enable ? L"1" : L"0", m_iniPath.c_str());
}

bool Settings::IsSpeechEnabled() const {
    // Disabled by default (0) as requested by user to prevent conflict with NVDA
    return GetPrivateProfileIntW(L"General", L"EnableSpeech", 0, m_iniPath.c_str()) != 0;
}

void Settings::SetSpeechEnabled(bool enable) {
    WritePrivateProfileStringW(L"General", L"EnableSpeech", enable ? L"1" : L"0", m_iniPath.c_str());
}

bool Settings::IsReadTypingEnabled() const {
    // Disabled by default (0)
    return GetPrivateProfileIntW(L"General", L"ReadTyping", 0, m_iniPath.c_str()) != 0;
}

void Settings::SetReadTypingEnabled(bool enable) {
    WritePrivateProfileStringW(L"General", L"ReadTyping", enable ? L"1" : L"0", m_iniPath.c_str());
}

bool Settings::IsDefaultEnglishMode() const {
    wchar_t buf[64] = { 0 };
    // Check [設定] 預設模式 first
    GetPrivateProfileStringW(L"設定", L"預設模式", L"", buf, 64, m_iniPath.c_str());
    if (wcscmp(buf, L"英文") == 0) return true;
    if (wcscmp(buf, L"中文") == 0) return false;

    // Fallback [General] DefaultMode
    GetPrivateProfileStringW(L"General", L"DefaultMode", L"Chinese", buf, 64, m_iniPath.c_str());
    return (_wcsicmp(buf, L"English") == 0);
}

void Settings::SetDefaultEnglishMode(bool isEnglish) {
    WritePrivateProfileStringW(L"設定", L"預設模式", isEnglish ? L"英文" : L"中文", m_iniPath.c_str());
    WritePrivateProfileStringW(L"General", L"DefaultMode", isEnglish ? L"English" : L"Chinese", m_iniPath.c_str());
}

bool Settings::IsBrailleDisplayFallbackEnabled() const {
    return GetPrivateProfileIntW(L"BrailleDisplay", L"FallbackAlwaysListen", 0, m_iniPath.c_str()) != 0;
}

void Settings::SetBrailleDisplayFallbackEnabled(bool enable) {
    WritePrivateProfileStringW(L"BrailleDisplay", L"FallbackAlwaysListen", enable ? L"1" : L"0", m_iniPath.c_str());
}

unsigned long Settings::GetCalibratedBackspaceVk() const {
    return (unsigned long)GetPrivateProfileIntW(L"BrailleDisplay", L"BackspaceVk", VK_BACK, m_iniPath.c_str());
}

void Settings::SetCalibratedBackspaceVk(unsigned long vk) {
    wchar_t buf[32] = { 0 };
    swprintf_s(buf, L"%lu", vk);
    WritePrivateProfileStringW(L"BrailleDisplay", L"BackspaceVk", buf, m_iniPath.c_str());
}

unsigned long Settings::GetCalibratedEnterVk() const {
    return (unsigned long)GetPrivateProfileIntW(L"BrailleDisplay", L"EnterVk", VK_RETURN, m_iniPath.c_str());
}

void Settings::SetCalibratedEnterVk(unsigned long vk) {
    wchar_t buf[32] = { 0 };
    swprintf_s(buf, L"%lu", vk);
    WritePrivateProfileStringW(L"BrailleDisplay", L"EnterVk", buf, m_iniPath.c_str());
}

std::wstring Settings::GetSoundKeyName(int soundTypeIndex) {
    switch (soundTypeIndex) {
        case 0: return L"TurnOn";
        case 1: return L"TurnOff";
        case 2: return L"ChineseMode";
        case 3: return L"EnglishMode";
        case 4: return L"KeyChord";
        case 5: return L"Success";
        case 6: return L"Error";
        case 7: return L"ReadTypingOn";
        case 8: return L"ReadTypingOff";
        default: return L"Unknown";
    }
}

std::wstring Settings::GetSoundPath(int soundTypeIndex) const {
    std::wstring key = GetSoundKeyName(soundTypeIndex);
    wchar_t buf[MAX_PATH] = { 0 };
    GetPrivateProfileStringW(L"Sounds", key.c_str(), L"", buf, MAX_PATH, m_iniPath.c_str());
    return std::wstring(buf);
}

void Settings::SetSoundPath(int soundTypeIndex, const std::wstring& path) {
    std::wstring key = GetSoundKeyName(soundTypeIndex);
    WritePrivateProfileStringW(L"Sounds", key.c_str(), path.c_str(), m_iniPath.c_str());
}

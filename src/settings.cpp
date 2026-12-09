#include "settings.h"
#include "sound_player.h"
#include "logger.h"
#include <windows.h>
#include <shlwapi.h>
#include <sddl.h>
#include <vector>

namespace {

constexpr const wchar_t* kTaskName = L"WinBraille";
constexpr const wchar_t* kRunRegPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

std::wstring GetSchtasksPath() {
    wchar_t sysDir[MAX_PATH] = { 0 };
    UINT len = GetSystemDirectoryW(sysDir, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        return std::wstring(sysDir) + L"\\schtasks.exe";
    }
    return L"schtasks.exe";
}

bool RunSchtasks(const std::wstring& args, DWORD* outExitCode = nullptr) {
    std::wstring cmdLine = L"\"" + GetSchtasksPath() + L"\" " + args;
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(NULL, cmdBuf.data(), NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        if (outExitCode) *outExitCode = GetLastError();
        return false;
    }

    DWORD waitRes = WaitForSingleObject(pi.hProcess, 8000);
    DWORD exitCode = 1;
    if (waitRes == WAIT_OBJECT_0) {
        GetExitCodeProcess(pi.hProcess, &exitCode);
    } else {
        TerminateProcess(pi.hProcess, 1);
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (outExitCode) *outExitCode = exitCode;
    return (waitRes == WAIT_OBJECT_0 && exitCode == 0);
}

std::wstring GetCurrentUserSid() {
    HANDLE hToken = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        return L"";
    }

    DWORD size = 0;
    GetTokenInformation(hToken, TokenUser, NULL, 0, &size);
    if (size == 0) {
        CloseHandle(hToken);
        return L"";
    }

    std::vector<BYTE> buffer(size);
    if (!GetTokenInformation(hToken, TokenUser, buffer.data(), size, &size)) {
        CloseHandle(hToken);
        return L"";
    }

    TOKEN_USER* user = reinterpret_cast<TOKEN_USER*>(buffer.data());
    LPWSTR sidStr = NULL;
    std::wstring result;
    if (ConvertSidToStringSidW(user->User.Sid, &sidStr) && sidStr) {
        result = sidStr;
        LocalFree(sidStr);
    }
    CloseHandle(hToken);
    return result;
}

std::wstring XmlEscape(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + 16);
    for (wchar_t ch : s) {
        switch (ch) {
            case L'&':  out += L"&amp;"; break;
            case L'<':  out += L"&lt;"; break;
            case L'>':  out += L"&gt;"; break;
            case L'"':  out += L"&quot;"; break;
            case L'\'': out += L"&apos;"; break;
            default:    out.push_back(ch); break;
        }
    }
    return out;
}

bool HasLegacyRunRegistryEntry() {
    HKEY hKey = NULL;
    LONG res = RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_READ, &hKey);
    if (res != ERROR_SUCCESS) return false;

    DWORD type = 0;
    DWORD size = 0;
    bool found = (RegQueryValueExW(hKey, L"WinBraille", NULL, &type, NULL, &size) == ERROR_SUCCESS) ||
                 (RegQueryValueExW(hKey, L"BKey_Standalone", NULL, &type, NULL, &size) == ERROR_SUCCESS);
    RegCloseKey(hKey);
    return found;
}

void RemoveLegacyRunRegistryEntries() {
    HKEY hKey = NULL;
    LONG res = RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_WRITE, &hKey);
    if (res != ERROR_SUCCESS) return;

    RegDeleteValueW(hKey, L"WinBraille");
    RegDeleteValueW(hKey, L"BKey_Standalone");
    RegCloseKey(hKey);
}

bool WriteUtf16XmlTempFile(const std::wstring& xml, std::wstring& outPath) {
    wchar_t tempDir[MAX_PATH] = { 0 };
    DWORD dirLen = GetTempPathW(MAX_PATH, tempDir);
    if (dirLen == 0 || dirLen >= MAX_PATH) return false;

    wchar_t tempFile[MAX_PATH] = { 0 };
    if (GetTempFileNameW(tempDir, L"wbt", 0, tempFile) == 0) return false;

    HANDLE hFile = CreateFileW(tempFile, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        DeleteFileW(tempFile);
        return false;
    }

    const wchar_t bom = 0xFEFF;
    DWORD written = 0;
    BOOL ok = WriteFile(hFile, &bom, sizeof(bom), &written, NULL);
    if (ok && !xml.empty()) {
        ok = WriteFile(hFile, xml.data(), static_cast<DWORD>(xml.size() * sizeof(wchar_t)), &written, NULL);
    }
    CloseHandle(hFile);

    if (!ok) {
        DeleteFileW(tempFile);
        return false;
    }

    outPath = tempFile;
    return true;
}

} // namespace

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
    return RunSchtasks(std::wstring(L"/Query /TN \"") + kTaskName + L"\"");
}

bool Settings::SetAutoStart(bool enable) {
    if (!enable) {
        RemoveLegacyRunRegistryEntries();
        if (!IsAutoStartEnabled()) return true;

        DWORD exitCode = 0;
        bool ok = RunSchtasks(std::wstring(L"/Delete /TN \"") + kTaskName + L"\" /F", &exitCode);
        Logger::Instance().LogFormat("CONFIG", "AutoStart task delete: ok=%d exitCode=%lu", ok ? 1 : 0, exitCode);
        return ok;
    }

    std::wstring sid = GetCurrentUserSid();
    if (sid.empty()) {
        Logger::Instance().Log("CONFIG", "AutoStart task create failed: empty user SID");
        return false;
    }

    std::wstring escapedSid = XmlEscape(sid);
    std::wstring escapedExe = XmlEscape(m_exePath);
    std::wstring escapedDir = XmlEscape(m_exeDir);

    std::wstring xml =
        L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
        L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
        L"  <Triggers>\r\n"
        L"    <LogonTrigger>\r\n"
        L"      <Enabled>true</Enabled>\r\n"
        L"      <UserId>" + escapedSid + L"</UserId>\r\n"
        L"    </LogonTrigger>\r\n"
        L"  </Triggers>\r\n"
        L"  <Principals>\r\n"
        L"    <Principal id=\"Author\">\r\n"
        L"      <UserId>" + escapedSid + L"</UserId>\r\n"
        L"      <LogonType>InteractiveToken</LogonType>\r\n"
        L"      <RunLevel>HighestAvailable</RunLevel>\r\n"
        L"    </Principal>\r\n"
        L"  </Principals>\r\n"
        L"  <Settings>\r\n"
        L"    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>\r\n"
        L"    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>\r\n"
        L"    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>\r\n"
        L"    <AllowHardTerminate>false</AllowHardTerminate>\r\n"
        L"    <StartWhenAvailable>false</StartWhenAvailable>\r\n"
        L"    <RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>\r\n"
        L"    <IdleSettings>\r\n"
        L"      <StopOnIdleEnd>false</StopOnIdleEnd>\r\n"
        L"      <RestartOnIdle>false</RestartOnIdle>\r\n"
        L"    </IdleSettings>\r\n"
        L"    <AllowStartOnDemand>true</AllowStartOnDemand>\r\n"
        L"    <Enabled>true</Enabled>\r\n"
        L"    <Hidden>false</Hidden>\r\n"
        L"    <RunOnlyIfIdle>false</RunOnlyIfIdle>\r\n"
        L"    <WakeToRun>false</WakeToRun>\r\n"
        L"    <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>\r\n"
        L"    <Priority>5</Priority>\r\n"
        L"  </Settings>\r\n"
        L"  <Actions Context=\"Author\">\r\n"
        L"    <Exec>\r\n"
        L"      <Command>&quot;" + escapedExe + L"&quot;</Command>\r\n"
        L"      <WorkingDirectory>" + escapedDir + L"</WorkingDirectory>\r\n"
        L"    </Exec>\r\n"
        L"  </Actions>\r\n"
        L"</Task>\r\n";

    std::wstring tempXmlPath;
    if (!WriteUtf16XmlTempFile(xml, tempXmlPath)) {
        Logger::Instance().Log("CONFIG", "AutoStart task create failed: could not write temp XML");
        return false;
    }

    DWORD exitCode = 0;
    std::wstring args = std::wstring(L"/Create /TN \"") + kTaskName + L"\" /XML \"" + tempXmlPath + L"\" /F";
    bool ok = RunSchtasks(args, &exitCode);
    DeleteFileW(tempXmlPath.c_str());

    if (ok) {
        RemoveLegacyRunRegistryEntries();
    }
    Logger::Instance().LogFormat("CONFIG", "AutoStart task create: ok=%d exitCode=%lu", ok ? 1 : 0, exitCode);
    return ok;
}

bool Settings::MigrateLegacyAutoStartIfNeeded() {
    if (!HasLegacyRunRegistryEntry()) {
        return false;
    }
    if (IsAutoStartEnabled()) {
        RemoveLegacyRunRegistryEntries();
        Logger::Instance().Log("CONFIG", "Removed legacy Run registry entry (scheduled task already exists)");
        return true;
    }
    bool ok = SetAutoStart(true);
    Logger::Instance().LogFormat("CONFIG", "Migrated legacy Run registry entry to Task Scheduler: ok=%d", ok ? 1 : 0);
    return ok;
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

int Settings::GetBrowseModeAction() const {
    int val = GetPrivateProfileIntW(L"General", L"BrowseModeAction", 2, m_iniPath.c_str());
    if (val < 0 || val > 2) return 2;
    return val;
}

void Settings::SetBrowseModeAction(int action) {
    if (action < 0 || action > 2) action = 2;
    wchar_t buf[16] = { 0 };
    swprintf_s(buf, L"%d", action);
    WritePrivateProfileStringW(L"General", L"BrowseModeAction", buf, m_iniPath.c_str());
}

int Settings::GetBrowseSwitchMode() const {
    int val = GetPrivateProfileIntW(L"General", L"BrowseSwitchMode", 0, m_iniPath.c_str());
    if (val < 0 || val > 2) return 0;
    return val;
}

void Settings::SetBrowseSwitchMode(int mode) {
    if (mode < 0 || mode > 2) mode = 0;
    wchar_t buf[16] = { 0 };
    swprintf_s(buf, L"%d", mode);
    WritePrivateProfileStringW(L"General", L"BrowseSwitchMode", buf, m_iniPath.c_str());
}

int Settings::GetScreenReaderProfile() const {
    int val = GetPrivateProfileIntW(L"General", L"ScreenReaderProfile", 0, m_iniPath.c_str());
    if (val < 0 || val > 2) return 0;
    return val;
}

void Settings::SetScreenReaderProfile(int profile) {
    if (profile < 0 || profile > 2) profile = 0;
    wchar_t buf[16] = { 0 };
    swprintf_s(buf, L"%d", profile);
    WritePrivateProfileStringW(L"General", L"ScreenReaderProfile", buf, m_iniPath.c_str());
}

bool Settings::IsAutoUpdateCheckEnabled() const {
    return GetPrivateProfileIntW(L"General", L"AutoCheckUpdate", 1, m_iniPath.c_str()) != 0;
}

void Settings::SetAutoUpdateCheckEnabled(bool enable) {
    WritePrivateProfileStringW(L"General", L"AutoCheckUpdate", enable ? L"1" : L"0", m_iniPath.c_str());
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
    std::wstring normalized = SoundPlayer::NormalizePathForIni(path, m_exeDir);
    WritePrivateProfileStringW(L"Sounds", key.c_str(), normalized.c_str(), m_iniPath.c_str());
}

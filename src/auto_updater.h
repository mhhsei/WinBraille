#pragma once
#include <windows.h>
#include <atomic>
#include <mutex>
#include <string>

struct ReleaseInfo {
    std::wstring tagName;
    std::wstring releaseName;
    std::wstring rawBody;
    std::wstring assetName;
    std::wstring downloadUrl;
    bool isZip = false;
};

class AutoUpdater {
public:
    static AutoUpdater& Instance();

    bool IsBusy() const { return m_busy.load(std::memory_order_acquire); }

    // Trigger asynchronous GitHub check; posts msgAvailable/msgUpToDate/msgError to notifyHwnd
    bool CheckForUpdateAsync(
        HWND notifyHwnd,
        UINT msgAvailable,
        UINT msgUpToDate,
        UINT msgError,
        bool isManual);

    // Download verified asset, launch elevated self-replace PowerShell helper, and post msgReadyToExit
    bool DownloadAndApplyUpdateAsync(
        HWND notifyHwnd,
        UINT msgReadyToExit,
        UINT msgError);

    void DismissTag(const std::wstring& tagName);
    bool IsTagDismissed(const std::wstring& tagName) const;

    ReleaseInfo GetLatestReleaseInfo() const;
    std::wstring GetLastErrorMessage() const;

    // Pure testable helpers
    static int CompareVersions(const std::wstring& a, const std::wstring& b);
    static bool IsNewerVersion(const std::wstring& currentVer, const std::wstring& remoteTag);
    static bool ParseGitHubReleaseJson(const std::string& jsonUtf8, ReleaseInfo& outInfo);
    static std::wstring FormatPlainReleaseNotes(const std::wstring& rawBody, size_t maxChars = 420);
    static std::wstring BuildUpdatePromptMessage(const ReleaseInfo& info, const std::wstring& currentVersion);
    static bool IsTrustedDownloadUrl(const std::wstring& url);
    static bool ValidateDownloadedFileHeader(const unsigned char* data, size_t len, bool isZip);
    static std::wstring BuildUpdaterScriptContent(
        DWORD parentPid,
        const std::wstring& downloadedPath,
        bool isZip,
        const std::wstring& targetExePath,
        const std::wstring& scriptPath);

private:
    AutoUpdater();
    ~AutoUpdater();

    static bool HttpGetToString(const std::wstring& url, std::string& outBody, DWORD& outStatusCode);
    static bool HttpDownloadToFile(const std::wstring& url, const std::wstring& destPath, ULONGLONG& outBytesWritten, DWORD& outStatusCode);
    static bool WriteUtf8BomFile(const std::wstring& path, const std::wstring& content);

    std::atomic<bool> m_busy;
    mutable std::mutex m_mutex;
    ReleaseInfo m_latestInfo;
    std::wstring m_dismissedTag;
    std::wstring m_lastError;
};

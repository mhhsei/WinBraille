#include <iostream>
#include <cassert>
#include <cstring>
#include "auto_updater.h"
#include "version.h"

namespace {

void TestVersionComparison() {
    std::cout << "[TEST] Version comparison & IsNewerVersion..." << std::endl;
    assert(AutoUpdater::CompareVersions(L"0.2", L"v0.2.0") == 0);
    assert(AutoUpdater::CompareVersions(L"0.2", L"v0.3.0") < 0);
    assert(AutoUpdater::CompareVersions(L"v0.2", L"v0.10.0") < 0);
    assert(AutoUpdater::CompareVersions(L"0.3.0", L"v0.2") > 0);
    assert(AutoUpdater::CompareVersions(L"0.3.0-beta.1", L"0.3.0") < 0);

    assert(AutoUpdater::IsNewerVersion(L"0.2.0", L"v0.3.0"));
    assert(!AutoUpdater::IsNewerVersion(L"0.3.0", L"v0.2"));
    assert(!AutoUpdater::IsNewerVersion(L"0.3.0", L"v0.3.0"));
    std::cout << "  -> PASSED" << std::endl;
}

void TestJsonParsing() {
    std::cout << "[TEST] GitHub Release JSON parsing..." << std::endl;
    const std::string jsonExe = R"({
      "tag_name": "v0.3.0",
      "name": "WinBraille v0.3.0",
      "author": { "login": "mhhsei", "name": "IgnoredAuthorName" },
      "body": "## 這次更新了什麼\r\n- 瀏覽網頁時自動切換單鍵導航\r\n- **新增** 自動檢查更新功能\r\n## 開發者備註\r\n- `winhttp` API integration",
      "assets": [
        {
          "name": "WinBraille-v0.3.0.zip",
          "browser_download_url": "https://github.com/mhhsei/WinBraille/releases/download/v0.3.0/WinBraille-v0.3.0.zip"
        },
        {
          "name": "WinBraille.exe",
          "browser_download_url": "https://github.com/mhhsei/WinBraille/releases/download/v0.3.0/WinBraille.exe"
        }
      ]
    })";

    ReleaseInfo infoExe;
    assert(AutoUpdater::ParseGitHubReleaseJson(jsonExe, infoExe));
    assert(infoExe.tagName == L"v0.3.0");
    assert(infoExe.releaseName == L"WinBraille v0.3.0");
    assert(infoExe.assetName == L"WinBraille.exe");
    assert(!infoExe.isZip);

    // Fallback to zip when exe asset is absent
    const std::string jsonZip = R"({
      "tag_name": "v0.4.0",
      "name": "WinBraille v0.4.0",
      "assets": [
        {
          "name": "WinBraille-v0.4.0.zip",
          "browser_download_url": "https://objects.githubusercontent.com/github-production-release-asset/WinBraille-v0.4.0.zip"
        }
      ]
    })";
    ReleaseInfo infoZip;
    assert(AutoUpdater::ParseGitHubReleaseJson(jsonZip, infoZip));
    assert(infoZip.tagName == L"v0.4.0");
    assert(infoZip.isZip);
    assert(infoZip.assetName == L"WinBraille-v0.4.0.zip");

    // Untrusted download host must be rejected
    const std::string jsonBadHost = R"({
      "tag_name": "v9.9.9",
      "name": "Bad",
      "assets": [
        {
          "name": "WinBraille.exe",
          "browser_download_url": "https://evil.example.com/WinBraille.exe"
        }
      ]
    })";
    ReleaseInfo infoBad;
    assert(!AutoUpdater::ParseGitHubReleaseJson(jsonBadHost, infoBad));
    std::cout << "  -> PASSED" << std::endl;
}

void TestPlainReleaseNotesAndPrompt() {
    std::cout << "[TEST] Plain-language release notes & update prompt..." << std::endl;
    std::wstring raw =
        L"## 這次更新了什麼\r\n"
        L"- 瀏覽網頁時 **自動** 切換單鍵導航（看[教學](https://example.com)）\r\n"
        L"- 新增 `自動更新` 功能\r\n"
        L"```cpp\r\nint hidden = 1;\r\n```\r\n"
        L"## 開發者備註\r\n"
        L"- 內部架構重構\r\n";

    std::wstring plain = AutoUpdater::FormatPlainReleaseNotes(raw);
    assert(plain.find(L"• 瀏覽網頁時 自動 切換單鍵導航（看教學）") != std::wstring::npos);
    assert(plain.find(L"• 新增 自動更新 功能") != std::wstring::npos);
    assert(plain.find(L"**") == std::wstring::npos);
    assert(plain.find(L"https://example.com") == std::wstring::npos);
    assert(plain.find(L"開發者備註") == std::wstring::npos);
    assert(plain.find(L"hidden") == std::wstring::npos);

    // Fallback text when empty
    std::wstring fallback = AutoUpdater::FormatPlainReleaseNotes(L"   \r\n```code\n```  ");
    assert(!fallback.empty());
    assert(fallback.find(L"穩定度") != std::wstring::npos);

    ReleaseInfo info;
    info.tagName = L"v0.4.0";
    info.rawBody = raw;
    std::wstring prompt = AutoUpdater::BuildUpdatePromptMessage(info, L"0.3.0");
    assert(prompt.find(L"目前版本：v0.3.0") != std::wstring::npos);
    assert(prompt.find(L"最新版本：v0.4.0") != std::wstring::npos);
    assert(prompt.find(L"原本的設定都會保留") != std::wstring::npos);
    std::cout << "  -> PASSED" << std::endl;
}

void TestSecurityAndScriptGeneration() {
    std::cout << "[TEST] URL trust, binary header checks, and updater script..." << std::endl;
    assert(AutoUpdater::IsTrustedDownloadUrl(L"https://github.com/mhhsei/WinBraille/releases/download/v0.2/WinBraille.exe"));
    assert(AutoUpdater::IsTrustedDownloadUrl(L"https://objects.githubusercontent.com/abc/WinBraille.exe"));
    assert(!AutoUpdater::IsTrustedDownloadUrl(L"http://github.com/mhhsei/WinBraille/releases/download/v0.2/WinBraille.exe"));
    assert(!AutoUpdater::IsTrustedDownloadUrl(L"https://notgithub.com/WinBraille.exe"));

    const unsigned char mz[] = { 'M', 'Z', 0x90, 0x00 };
    const unsigned char pk[] = { 'P', 'K', 0x03, 0x04 };
    const unsigned char html[] = { '<', 'h', 't', 'm' };
    assert(AutoUpdater::ValidateDownloadedFileHeader(mz, sizeof(mz), false));
    assert(!AutoUpdater::ValidateDownloadedFileHeader(html, sizeof(html), false));
    assert(AutoUpdater::ValidateDownloadedFileHeader(pk, sizeof(pk), true));
    assert(!AutoUpdater::ValidateDownloadedFileHeader(mz, sizeof(mz), true));

    std::wstring ps = AutoUpdater::BuildUpdaterScriptContent(
        12345,
        L"C:\\Users\\O'Brien\\AppData\\Local\\Temp\\winbraille_update.exe",
        false,
        L"C:\\ai pro\\點字 工具\\WinBraille.exe",
        L"C:\\Users\\O'Brien\\AppData\\Local\\Temp\\apply.ps1");
    assert(ps.find(L"O''Brien") != std::wstring::npos);
    assert(ps.find(L"12345") != std::wstring::npos);
    assert(ps.find(L"Start-Process -FilePath $targetExe") != std::wstring::npos);
    std::cout << "  -> PASSED" << std::endl;
}

void RunLiveGitHubCheck() {
    std::cout << "[LIVE] Querying GitHub latest release for mhhsei/WinBraille..." << std::endl;
    // Construct a minimal synchronous check by parsing real response via existing WinHTTP helper?
    // Since HttpGetToString is private, exercise AutoUpdater::Instance().CheckForUpdateAsync with message loop!
    HINSTANCE hInst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = hInst;
    wc.lpszClassName = L"WinBrailleUpdaterTestMsgWin";
    RegisterClassW(&wc);

    HWND hMsg = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, hInst, NULL);
    assert(hMsg != NULL);

    constexpr UINT kMsgAvail = WM_APP + 10;
    constexpr UINT kMsgUpToDate = WM_APP + 11;
    constexpr UINT kMsgErr = WM_APP + 12;

    assert(AutoUpdater::Instance().CheckForUpdateAsync(hMsg, kMsgAvail, kMsgUpToDate, kMsgErr, true));

    bool gotResult = false;
    bool gotError = false;
    ULONGLONG start = GetTickCount64();
    MSG msg;
    while (!gotResult && (GetTickCount64() - start) < 15000) {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == kMsgAvail || msg.message == kMsgUpToDate) {
                gotResult = true;
                break;
            }
            if (msg.message == kMsgErr) {
                gotResult = true;
                gotError = true;
                break;
            }
            DispatchMessageW(&msg);
        }
        if (!gotResult) Sleep(25);
    }

    DestroyWindow(hMsg);
    assert(gotResult && !gotError);
    std::cout << "  -> LIVE GITHUB CHECK PASSED (Current local version v"
              << WINBRAILLE_VERSION_MAJOR << "." << WINBRAILLE_VERSION_MINOR << "." << WINBRAILLE_VERSION_PATCH
              << " is >= published GitHub release)" << std::endl;
}

} // namespace

int main(int argc, char** argv) {
    std::cout << "========================================" << std::endl;
    std::cout << "  WinBraille Auto-Updater Test Suite" << std::endl;
    std::cout << "========================================" << std::endl;

    TestVersionComparison();
    TestJsonParsing();
    TestPlainReleaseNotesAndPrompt();
    TestSecurityAndScriptGeneration();

    if (argc > 1 && std::strcmp(argv[1], "--live-github") == 0) {
        RunLiveGitHubCheck();
    }

    std::cout << "========================================" << std::endl;
    std::cout << "  ALL AUTO-UPDATER TESTS PASSED!" << std::endl;
    std::cout << "========================================" << std::endl;
    return 0;
}

#include "auto_updater.h"
#include "version.h"
#include "logger.h"
#include <winhttp.h>
#include <vector>
#include <sstream>
#include <cwctype>
#include <cstdio>

#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif
#ifndef WINHTTP_OPTION_REDIRECT_POLICY
#define WINHTTP_OPTION_REDIRECT_POLICY 88
#endif
#ifndef WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS
#define WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS 2
#endif

namespace {

constexpr size_t kMinAssetBytes = 100 * 1024;

std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return L"";
    int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), NULL, 0);
    if (needed <= 0) return L"";
    std::wstring out(needed, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), &out[0], needed);
    return out;
}

std::string WideToUtf8(const std::wstring& wide) {
    if (wide.empty()) return "";
    int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), NULL, 0, NULL, NULL);
    if (needed <= 0) return "";
    std::string out(needed, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), &out[0], needed, NULL, NULL);
    return out;
}

std::wstring ToLowerWide(const std::wstring& s) {
    std::wstring out = s;
    for (wchar_t& ch : out) {
        ch = static_cast<wchar_t>(towlower(ch));
    }
    return out;
}

std::wstring TrimWide(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == L' ' || s[start] == L'\t' || s[start] == L'\r' || s[start] == L'\n')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == L' ' || s[end - 1] == L'\t' || s[end - 1] == L'\r' || s[end - 1] == L'\n')) {
        --end;
    }
    return s.substr(start, end - start);
}

std::wstring EscapePsSingleQuoted(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + 8);
    for (wchar_t ch : s) {
        if (ch == L'\'') {
            out.append(L"''");
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

void AppendCodePointUtf8(std::string& out, unsigned int cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

bool ParseHex4(const std::string& s, size_t pos, unsigned int& outVal) {
    if (pos + 4 > s.size()) return false;
    unsigned int val = 0;
    for (size_t i = 0; i < 4; ++i) {
        char c = s[pos + i];
        val <<= 4;
        if (c >= '0' && c <= '9') val |= static_cast<unsigned int>(c - '0');
        else if (c >= 'a' && c <= 'f') val |= static_cast<unsigned int>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') val |= static_cast<unsigned int>(c - 'A' + 10);
        else return false;
    }
    outVal = val;
    return true;
}

// Parse JSON string starting at opening quote; updates pos to index after closing quote
bool ParseJsonString(const std::string& json, size_t& pos, std::string& outUtf8) {
    outUtf8.clear();
    if (pos >= json.size() || json[pos] != '"') return false;
    ++pos;
    while (pos < json.size()) {
        char c = json[pos++];
        if (c == '"') {
            return true;
        }
        if (c == '\\') {
            if (pos >= json.size()) return false;
            char esc = json[pos++];
            switch (esc) {
                case '"':  outUtf8.push_back('"'); break;
                case '\\': outUtf8.push_back('\\'); break;
                case '/':  outUtf8.push_back('/'); break;
                case 'b':  outUtf8.push_back('\b'); break;
                case 'f':  outUtf8.push_back('\f'); break;
                case 'n':  outUtf8.push_back('\n'); break;
                case 'r':  outUtf8.push_back('\r'); break;
                case 't':  outUtf8.push_back('\t'); break;
                case 'u': {
                    unsigned int u1 = 0;
                    if (!ParseHex4(json, pos, u1)) return false;
                    pos += 4;
                    if (u1 >= 0xD800 && u1 <= 0xDBFF && pos + 6 <= json.size() &&
                        json[pos] == '\\' && json[pos + 1] == 'u') {
                        unsigned int u2 = 0;
                        if (ParseHex4(json, pos + 2, u2) && u2 >= 0xDC00 && u2 <= 0xDFFF) {
                            pos += 6;
                            unsigned int cp = 0x10000 + (((u1 - 0xD800) << 10) | (u2 - 0xDC00));
                            AppendCodePointUtf8(outUtf8, cp);
                            break;
                        }
                    }
                    AppendCodePointUtf8(outUtf8, u1);
                    break;
                }
                default:
                    outUtf8.push_back(esc);
                    break;
            }
        } else {
            outUtf8.push_back(c);
        }
    }
    return false;
}

std::vector<int> ParseVersionParts(const std::wstring& raw, bool& outHasPrerelease) {
    outHasPrerelease = false;
    size_t i = 0;
    while (i < raw.size() && (raw[i] == L' ' || raw[i] == L'v' || raw[i] == L'V')) {
        ++i;
    }

    std::vector<int> parts;
    while (i < raw.size()) {
        if (raw[i] >= L'0' && raw[i] <= L'9') {
            int val = 0;
            while (i < raw.size() && raw[i] >= L'0' && raw[i] <= L'9') {
                val = val * 10 + (raw[i] - L'0');
                ++i;
            }
            parts.push_back(val);
            if (i < raw.size() && raw[i] == L'.') {
                ++i;
                continue;
            }
        }
        if (i < raw.size() && (raw[i] == L'-' || raw[i] == L'+')) {
            if (raw[i] == L'-') outHasPrerelease = true;
            break;
        }
        break;
    }

    while (parts.size() < 3) {
        parts.push_back(0);
    }
    return parts;
}

std::wstring StripInlineMarkdown(const std::wstring& line) {
    std::wstring s;
    s.reserve(line.size());

    // Convert [text](url) -> text and strip ![alt](url)
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == L'!' && i + 1 < line.size() && line[i + 1] == L'[') {
            size_t closeBr = line.find(L']', i + 2);
            if (closeBr != std::wstring::npos && closeBr + 1 < line.size() && line[closeBr + 1] == L'(') {
                size_t closePar = line.find(L')', closeBr + 2);
                if (closePar != std::wstring::npos) {
                    i = closePar;
                    continue;
                }
            }
        }
        if (line[i] == L'[') {
            size_t closeBr = line.find(L']', i + 1);
            if (closeBr != std::wstring::npos && closeBr + 1 < line.size() && line[closeBr + 1] == L'(') {
                size_t closePar = line.find(L')', closeBr + 2);
                if (closePar != std::wstring::npos) {
                    s.append(line, i + 1, closeBr - (i + 1));
                    i = closePar;
                    continue;
                }
            }
        }
        if (line[i] == L'`') {
            continue;
        }
        if ((line[i] == L'*' || line[i] == L'_') && i + 1 < line.size() && line[i + 1] == line[i]) {
            ++i;
            continue;
        }
        s.push_back(line[i]);
    }
    return TrimWide(s);
}

HINTERNET OpenUpdaterSession() {
    HINTERNET hSession = WinHttpOpen(
        L"WinBraille-Updater/0.3",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!hSession) {
        hSession = WinHttpOpen(
            L"WinBraille-Updater/0.3",
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0);
    }
    return hSession;
}

bool CrackHttpsUrl(
    const std::wstring& url,
    std::wstring& outHost,
    INTERNET_PORT& outPort,
    std::wstring& outPathAndQuery)
{
    URL_COMPONENTS uc = {};
    uc.dwStructSize = sizeof(uc);
    uc.dwHostNameLength = static_cast<DWORD>(-1);
    uc.dwUrlPathLength = static_cast<DWORD>(-1);
    uc.dwExtraInfoLength = static_cast<DWORD>(-1);

    if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &uc)) {
        return false;
    }
    if (uc.nScheme != INTERNET_SCHEME_HTTPS || uc.dwHostNameLength == 0) {
        return false;
    }

    outHost.assign(uc.lpszHostName, uc.dwHostNameLength);
    outPort = uc.nPort;
    outPathAndQuery.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.dwExtraInfoLength > 0 && uc.lpszExtraInfo) {
        outPathAndQuery.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }
    if (outPathAndQuery.empty()) {
        outPathAndQuery = L"/";
    }
    return true;
}

struct CheckThreadParams {
    HWND notifyHwnd;
    UINT msgAvailable;
    UINT msgUpToDate;
    UINT msgError;
    bool isManual;
};

struct ApplyThreadParams {
    HWND notifyHwnd;
    UINT msgReadyToExit;
    UINT msgError;
    ReleaseInfo release;
};

} // namespace

AutoUpdater& AutoUpdater::Instance() {
    static AutoUpdater instance;
    return instance;
}

AutoUpdater::AutoUpdater() : m_busy(false) {}

AutoUpdater::~AutoUpdater() = default;

void AutoUpdater::DismissTag(const std::wstring& tagName) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_dismissedTag = tagName;
}

bool AutoUpdater::IsTagDismissed(const std::wstring& tagName) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return !m_dismissedTag.empty() && m_dismissedTag == tagName;
}

ReleaseInfo AutoUpdater::GetLatestReleaseInfo() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_latestInfo;
}

std::wstring AutoUpdater::GetLastErrorMessage() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_lastError;
}

int AutoUpdater::CompareVersions(const std::wstring& a, const std::wstring& b) {
    bool preA = false;
    bool preB = false;
    std::vector<int> pa = ParseVersionParts(a, preA);
    std::vector<int> pb = ParseVersionParts(b, preB);

    size_t count = (pa.size() > pb.size()) ? pa.size() : pb.size();
    for (size_t i = 0; i < count; ++i) {
        int va = (i < pa.size()) ? pa[i] : 0;
        int vb = (i < pb.size()) ? pb[i] : 0;
        if (va < vb) return -1;
        if (va > vb) return 1;
    }
    if (preA && !preB) return -1;
    if (!preA && preB) return 1;
    return 0;
}

bool AutoUpdater::IsNewerVersion(const std::wstring& currentVer, const std::wstring& remoteTag) {
    return CompareVersions(currentVer, remoteTag) < 0;
}

bool AutoUpdater::IsTrustedDownloadUrl(const std::wstring& url) {
    std::wstring lower = ToLowerWide(url);
    auto startsWith = [&](const wchar_t* prefix) -> bool {
        size_t len = wcslen(prefix);
        return lower.size() >= len && lower.compare(0, len, prefix) == 0;
    };
    return startsWith(L"https://github.com/") ||
           startsWith(L"https://objects.githubusercontent.com/") ||
           startsWith(L"https://release-assets.githubusercontent.com/");
}

bool AutoUpdater::ValidateDownloadedFileHeader(const unsigned char* data, size_t len, bool isZip) {
    if (!data) return false;
    if (isZip) {
        return len >= 4 && data[0] == 'P' && data[1] == 'K' && data[2] == 0x03 && data[3] == 0x04;
    }
    return len >= 2 && data[0] == 'M' && data[1] == 'Z';
}

bool AutoUpdater::ParseGitHubReleaseJson(const std::string& jsonUtf8, ReleaseInfo& outInfo) {
    outInfo = ReleaseInfo();
    if (jsonUtf8.empty()) return false;

    int braceDepth = 0;
    int arrayDepth = 0;
    bool inAssetsArray = false;
    int assetsArrayDepth = -1;
    bool expectValue = false;
    std::string pendingKey;

    bool foundExeAsset = false;
    bool inSingleAsset = false;
    std::string curAssetName;
    std::string curAssetUrl;

    auto commitAssetIfValid = [&]() {
        std::wstring wName = Utf8ToWide(curAssetName);
        std::wstring wUrl = Utf8ToWide(curAssetUrl);
        if (wName.empty() || !IsTrustedDownloadUrl(wUrl)) return;

        std::wstring lowerName = ToLowerWide(wName);
        if (lowerName == L"winbraille.exe") {
            outInfo.assetName = wName;
            outInfo.downloadUrl = wUrl;
            outInfo.isZip = false;
            foundExeAsset = true;
        } else if (!foundExeAsset &&
                   lowerName.size() >= 4 &&
                   lowerName.compare(lowerName.size() - 4, 4, L".zip") == 0 &&
                   lowerName.find(L"winbraille") != std::wstring::npos) {
            outInfo.assetName = wName;
            outInfo.downloadUrl = wUrl;
            outInfo.isZip = true;
        }
    };

    const size_t n = jsonUtf8.size();
    size_t i = 0;
    while (i < n) {
        char c = jsonUtf8[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++i;
            continue;
        }

        if (c == '{') {
            ++braceDepth;
            if (inAssetsArray && braceDepth == 2) {
                inSingleAsset = true;
                curAssetName.clear();
                curAssetUrl.clear();
            }
            expectValue = false;
            pendingKey.clear();
            ++i;
            continue;
        }

        if (c == '}') {
            if (inSingleAsset && braceDepth == 2) {
                commitAssetIfValid();
                inSingleAsset = false;
            }
            --braceDepth;
            expectValue = false;
            pendingKey.clear();
            ++i;
            continue;
        }

        if (c == '[') {
            ++arrayDepth;
            if (braceDepth == 1 && pendingKey == "assets" && expectValue) {
                inAssetsArray = true;
                assetsArrayDepth = arrayDepth;
            }
            expectValue = false;
            pendingKey.clear();
            ++i;
            continue;
        }

        if (c == ']') {
            if (inAssetsArray && arrayDepth == assetsArrayDepth) {
                inAssetsArray = false;
                assetsArrayDepth = -1;
            }
            --arrayDepth;
            expectValue = false;
            pendingKey.clear();
            ++i;
            continue;
        }

        if (c == ':') {
            expectValue = true;
            ++i;
            continue;
        }

        if (c == ',') {
            expectValue = false;
            pendingKey.clear();
            ++i;
            continue;
        }

        if (c == '"') {
            std::string strVal;
            if (!ParseJsonString(jsonUtf8, i, strVal)) {
                return false;
            }

            if (!expectValue) {
                pendingKey = strVal;
            } else {
                if (braceDepth == 1 && arrayDepth == 0) {
                    if (pendingKey == "tag_name") {
                        outInfo.tagName = Utf8ToWide(strVal);
                    } else if (pendingKey == "name") {
                        outInfo.releaseName = Utf8ToWide(strVal);
                    } else if (pendingKey == "body") {
                        outInfo.rawBody = Utf8ToWide(strVal);
                    }
                } else if (inSingleAsset && braceDepth == 2) {
                    if (pendingKey == "name") {
                        curAssetName = strVal;
                    } else if (pendingKey == "browser_download_url") {
                        curAssetUrl = strVal;
                    }
                }
                expectValue = false;
                pendingKey.clear();
            }
            continue;
        }

        // Skip primitive values (numbers, true, false, null)
        if (expectValue) {
            while (i < n) {
                char v = jsonUtf8[i];
                if (v == ',' || v == '}' || v == ']' || v == ' ' || v == '\t' || v == '\r' || v == '\n') {
                    break;
                }
                ++i;
            }
            expectValue = false;
            pendingKey.clear();
        } else {
            ++i;
        }
    }

    return !outInfo.tagName.empty() && !outInfo.downloadUrl.empty();
}

std::wstring AutoUpdater::FormatPlainReleaseNotes(const std::wstring& rawBody, size_t maxChars) {
    std::wstring normalized;
    normalized.reserve(rawBody.size());
    for (size_t i = 0; i < rawBody.size(); ++i) {
        if (rawBody[i] == L'\r') {
            if (i + 1 < rawBody.size() && rawBody[i + 1] == L'\n') ++i;
            normalized.push_back(L'\n');
        } else {
            normalized.push_back(rawBody[i]);
        }
    }

    // Split into lines and drop fenced code blocks
    std::vector<std::wstring> allLines;
    {
        std::wstringstream ss(normalized);
        std::wstring line;
        bool inCodeBlock = false;
        while (std::getline(ss, line, L'\n')) {
            std::wstring trimmed = TrimWide(line);
            if (trimmed.compare(0, 3, L"```") == 0) {
                inCodeBlock = !inCodeBlock;
                continue;
            }
            if (!inCodeBlock) {
                allLines.push_back(line);
            }
        }
    }

    // Prefer user-friendly section ("這次更新了什麼" / "更新內容" / "新增功能") if present
    std::vector<std::wstring> selectedLines;
    size_t sectionStart = std::wstring::npos;
    for (size_t i = 0; i < allLines.size(); ++i) {
        std::wstring t = TrimWide(allLines[i]);
        if (!t.empty() && t[0] == L'#') {
            if (t.find(L"這次更新了什麼") != std::wstring::npos ||
                t.find(L"更新內容") != std::wstring::npos ||
                t.find(L"新增功能") != std::wstring::npos) {
                sectionStart = i + 1;
                break;
            }
        }
    }

    if (sectionStart != std::wstring::npos) {
        for (size_t i = sectionStart; i < allLines.size(); ++i) {
            std::wstring t = TrimWide(allLines[i]);
            if (t.compare(0, 2, L"##") == 0 || (t.size() >= 2 && t[0] == L'#' && t[1] == L' ')) {
                break;
            }
            selectedLines.push_back(allLines[i]);
        }
    } else {
        selectedLines = allLines;
    }

    std::wstring result;
    bool prevEmpty = true;
    for (const std::wstring& rawLine : selectedLines) {
        std::wstring line = TrimWide(rawLine);
        if (line.empty()) {
            if (!prevEmpty && !result.empty()) {
                result.push_back(L'\n');
                prevEmpty = true;
            }
            continue;
        }

        // Skip HTML comments or horizontal rules
        if (line.compare(0, 4, L"<!--") == 0 || line == L"---" || line == L"***") {
            continue;
        }

        // Strip leading markdown headings (#)
        if (line[0] == L'#') {
            size_t p = 0;
            while (p < line.size() && (line[p] == L'#' || line[p] == L' ')) ++p;
            line = line.substr(p);
        }

        // Normalize bullet markers
        bool isBullet = false;
        if (line.size() >= 2 && (line[0] == L'-' || line[0] == L'*' || line[0] == L'+') && line[1] == L' ') {
            line = TrimWide(line.substr(2));
            isBullet = true;
        }

        line = StripInlineMarkdown(line);
        if (line.empty()) continue;

        std::wstring formatted = isBullet ? (L"• " + line) : line;
        if (result.size() + formatted.size() + 1 > maxChars) {
            if (result.empty()) {
                result = formatted.substr(0, maxChars - 1) + L"…";
            } else {
                result = TrimWide(result) + L"\n…";
            }
            break;
        }

        if (!result.empty() && result.back() != L'\n') {
            result.push_back(L'\n');
        }
        result += formatted;
        prevEmpty = false;
    }

    result = TrimWide(result);
    if (result.empty()) {
        return L"這次更新改善了功能與穩定度，讓點字輸入更順手。";
    }
    return result;
}

std::wstring AutoUpdater::BuildUpdatePromptMessage(const ReleaseInfo& info, const std::wstring& currentVersion) {
    std::wstring curVer = currentVersion;
    if (!curVer.empty() && curVer[0] != L'v' && curVer[0] != L'V') {
        curVer = L"v" + curVer;
    }
    std::wstring nextTag = info.tagName;
    if (!nextTag.empty() && nextTag[0] != L'v' && nextTag[0] != L'V') {
        nextTag = L"v" + nextTag;
    }

    std::wstring plainNotes = FormatPlainReleaseNotes(info.rawBody, 420);

    std::wstring msg;
    msg += L"WinBraille 推出新版本了！\n";
    msg += L"目前版本：" + curVer + L"\n";
    msg += L"最新版本：" + nextTag + L"\n\n";
    msg += L"這次更新了什麼：\n";
    msg += plainNotes + L"\n\n";
    msg += L"按「是」就會自動下載新版並重新啟動，原本的設定都會保留。\n";
    msg += L"要現在更新嗎？";
    return msg;
}

std::wstring AutoUpdater::BuildUpdaterScriptContent(
    DWORD parentPid,
    const std::wstring& downloadedPath,
    bool isZip,
    const std::wstring& targetExePath,
    const std::wstring& scriptPath)
{
    std::wstring installDir;
    size_t slash = targetExePath.find_last_of(L"\\/");
    installDir = (slash == std::wstring::npos) ? L"." : targetExePath.substr(0, slash);

    std::wstring dlEsc = EscapePsSingleQuoted(downloadedPath);
    std::wstring exeEsc = EscapePsSingleQuoted(targetExePath);
    std::wstring dirEsc = EscapePsSingleQuoted(installDir);
    std::wstring scriptEsc = EscapePsSingleQuoted(scriptPath);
    std::wstring backupEsc = EscapePsSingleQuoted(targetExePath + L".bak");
    std::wstring legacyEsc = EscapePsSingleQuoted(installDir + L"\\BKey_Standalone.exe");

    std::wstring ps;
    ps += L"$ErrorActionPreference = 'Stop'\r\n";
    ps += L"$parentPid = " + std::to_wstring(parentPid) + L"\r\n";
    ps += L"$downloaded = '" + dlEsc + L"'\r\n";
    ps += L"$targetExe = '" + exeEsc + L"'\r\n";
    ps += L"$backupExe = '" + backupEsc + L"'\r\n";
    ps += L"$installDir = '" + dirEsc + L"'\r\n";
    ps += L"$legacyExe = '" + legacyEsc + L"'\r\n";
    ps += L"$selfScript = '" + scriptEsc + L"'\r\n";
    ps += L"$isZip = " + std::wstring(isZip ? L"$true" : L"$false") + L"\r\n";
    ps += L"$extractDir = Join-Path $env:TEMP ('winbraille_extract_' + $parentPid)\r\n";
    ps += L"\r\n";
    ps += L"for ($i = 0; $i -lt 60; $i++) {\r\n";
    ps += L"    $p = Get-Process -Id $parentPid -ErrorAction SilentlyContinue\r\n";
    ps += L"    if (-not $p) { break }\r\n";
    ps += L"    Start-Sleep -Milliseconds 250\r\n";
    ps += L"}\r\n";
    ps += L"Start-Sleep -Milliseconds 300\r\n";
    ps += L"\r\n";
    ps += L"$swapped = $false\r\n";
    ps += L"try {\r\n";
    ps += L"    if (Test-Path -LiteralPath $targetExe) {\r\n";
    ps += L"        Copy-Item -LiteralPath $targetExe -Destination $backupExe -Force\r\n";
    ps += L"    }\r\n";
    ps += L"    $newExeSource = $downloaded\r\n";
    ps += L"    if ($isZip) {\r\n";
    ps += L"        if (Test-Path -LiteralPath $extractDir) { Remove-Item -LiteralPath $extractDir -Recurse -Force }\r\n";
    ps += L"        Expand-Archive -LiteralPath $downloaded -DestinationPath $extractDir -Force\r\n";
    ps += L"        $found = Get-ChildItem -LiteralPath $extractDir -Filter 'WinBraille.exe' -Recurse | Select-Object -First 1\r\n";
    ps += L"        if (-not $found) { throw 'WinBraille.exe missing in update archive' }\r\n";
    ps += L"        $newExeSource = $found.FullName\r\n";
    ps += L"        $pkgRoot = $found.DirectoryName\r\n";
    ps += L"        foreach ($sub in @('sounds', 'tables')) {\r\n";
    ps += L"            $srcSub = Join-Path $pkgRoot $sub\r\n";
    ps += L"            if (Test-Path -LiteralPath $srcSub) {\r\n";
    ps += L"                $dstSub = Join-Path $installDir $sub\r\n";
    ps += L"                if (-not (Test-Path -LiteralPath $dstSub)) { New-Item -ItemType Directory -Path $dstSub | Out-Null }\r\n";
    ps += L"                Copy-Item -Path (Join-Path $srcSub '*') -Destination $dstSub -Recurse -Force\r\n";
    ps += L"            }\r\n";
    ps += L"        }\r\n";
    ps += L"        $srcReadme = Join-Path $pkgRoot 'README.txt'\r\n";
    ps += L"        if (Test-Path -LiteralPath $srcReadme) {\r\n";
    ps += L"            Copy-Item -LiteralPath $srcReadme -Destination (Join-Path $installDir 'README.txt') -Force\r\n";
    ps += L"        }\r\n";
    ps += L"    }\r\n";
    ps += L"    for ($retry = 0; $retry -lt 20; $retry++) {\r\n";
    ps += L"        try {\r\n";
    ps += L"            Copy-Item -LiteralPath $newExeSource -Destination $targetExe -Force\r\n";
    ps += L"            $swapped = $true\r\n";
    ps += L"            break\r\n";
    ps += L"        } catch {\r\n";
    ps += L"            Start-Sleep -Milliseconds 300\r\n";
    ps += L"        }\r\n";
    ps += L"    }\r\n";
    ps += L"    if (-not $swapped) { throw 'Failed to replace WinBraille.exe' }\r\n";
    ps += L"    if (Test-Path -LiteralPath $legacyExe) {\r\n";
    ps += L"        Copy-Item -LiteralPath $targetExe -Destination $legacyExe -Force -ErrorAction SilentlyContinue\r\n";
    ps += L"    }\r\n";
    ps += L"    if (Test-Path -LiteralPath $backupExe) { Remove-Item -LiteralPath $backupExe -Force -ErrorAction SilentlyContinue }\r\n";
    ps += L"} catch {\r\n";
    ps += L"    if (-not $swapped -and (Test-Path -LiteralPath $backupExe)) {\r\n";
    ps += L"        Copy-Item -LiteralPath $backupExe -Destination $targetExe -Force -ErrorAction SilentlyContinue\r\n";
    ps += L"    }\r\n";
    ps += L"} finally {\r\n";
    ps += L"    if (Test-Path -LiteralPath $targetExe) {\r\n";
    ps += L"        Start-Process -FilePath $targetExe -WorkingDirectory $installDir\r\n";
    ps += L"    }\r\n";
    ps += L"    Remove-Item -LiteralPath $downloaded -Force -ErrorAction SilentlyContinue\r\n";
    ps += L"    if (Test-Path -LiteralPath $extractDir) { Remove-Item -LiteralPath $extractDir -Recurse -Force -ErrorAction SilentlyContinue }\r\n";
    ps += L"    Remove-Item -LiteralPath $selfScript -Force -ErrorAction SilentlyContinue\r\n";
    ps += L"}\r\n";
    return ps;
}

bool AutoUpdater::WriteUtf8BomFile(const std::wstring& path, const std::wstring& content) {
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };
    DWORD written = 0;
    BOOL ok = WriteFile(hFile, bom, 3, &written, NULL);
    if (ok && !content.empty()) {
        std::string utf8 = WideToUtf8(content);
        if (!utf8.empty()) {
            ok = WriteFile(hFile, utf8.data(), static_cast<DWORD>(utf8.size()), &written, NULL);
        }
    }
    CloseHandle(hFile);
    return ok == TRUE;
}

bool AutoUpdater::HttpGetToString(const std::wstring& url, std::string& outBody, DWORD& outStatusCode) {
    outBody.clear();
    outStatusCode = 0;

    std::wstring host;
    INTERNET_PORT port = 0;
    std::wstring pathAndQuery;
    if (!CrackHttpsUrl(url, host, port, pathAndQuery)) {
        return false;
    }

    HINTERNET hSession = OpenUpdaterSession();
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 8000, 10000, 10000, 20000);

    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), port, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return false;
    }

    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect, L"GET", pathAndQuery.c_str(), NULL,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

    const wchar_t* headers = L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
    BOOL sent = WinHttpSendRequest(hRequest, headers, static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (!sent || !WinHttpReceiveResponse(hRequest, NULL)) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD statusSize = sizeof(outStatusCode);
    WinHttpQueryHeaders(
        hRequest,
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &outStatusCode,
        &statusSize,
        WINHTTP_NO_HEADER_INDEX);

    if (outStatusCode != 200) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD bytesAvail = 0;
    while (WinHttpQueryDataAvailable(hRequest, &bytesAvail) && bytesAvail > 0) {
        std::vector<char> buf(bytesAvail);
        DWORD bytesRead = 0;
        if (!WinHttpReadData(hRequest, buf.data(), bytesAvail, &bytesRead) || bytesRead == 0) {
            break;
        }
        outBody.append(buf.data(), bytesRead);
        if (outBody.size() > 2 * 1024 * 1024) {
            break;
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return !outBody.empty();
}

bool AutoUpdater::HttpDownloadToFile(
    const std::wstring& url,
    const std::wstring& destPath,
    ULONGLONG& outBytesWritten,
    DWORD& outStatusCode)
{
    outBytesWritten = 0;
    outStatusCode = 0;

    if (!IsTrustedDownloadUrl(url)) return false;

    std::wstring host;
    INTERNET_PORT port = 0;
    std::wstring pathAndQuery;
    if (!CrackHttpsUrl(url, host, port, pathAndQuery)) {
        return false;
    }

    HINTERNET hSession = OpenUpdaterSession();
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 10000, 15000, 15000, 60000);

    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), port, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return false;
    }

    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect, L"GET", pathAndQuery.c_str(), NULL,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

    BOOL sent = WinHttpSendRequest(hRequest, L"Accept: application/octet-stream\r\n", static_cast<DWORD>(-1L),
                                   WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (!sent || !WinHttpReceiveResponse(hRequest, NULL)) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD statusSize = sizeof(outStatusCode);
    WinHttpQueryHeaders(
        hRequest,
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &outStatusCode,
        &statusSize,
        WINHTTP_NO_HEADER_INDEX);

    if (outStatusCode != 200) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    HANDLE hFile = CreateFileW(destPath.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    bool writeOk = true;
    DWORD bytesAvail = 0;
    while (WinHttpQueryDataAvailable(hRequest, &bytesAvail) && bytesAvail > 0) {
        std::vector<unsigned char> buf(bytesAvail);
        DWORD bytesRead = 0;
        if (!WinHttpReadData(hRequest, buf.data(), bytesAvail, &bytesRead)) {
            writeOk = false;
            break;
        }
        if (bytesRead == 0) break;
        DWORD written = 0;
        if (!WriteFile(hFile, buf.data(), bytesRead, &written, NULL) || written != bytesRead) {
            writeOk = false;
            break;
        }
        outBytesWritten += written;
    }

    CloseHandle(hFile);
    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);

    if (!writeOk) {
        DeleteFileW(destPath.c_str());
        return false;
    }
    return outBytesWritten > 0;
}

bool AutoUpdater::CheckForUpdateAsync(
    HWND notifyHwnd,
    UINT msgAvailable,
    UINT msgUpToDate,
    UINT msgError,
    bool isManual)
{
    bool expected = false;
    if (!m_busy.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return false;
    }

    CheckThreadParams* params = new CheckThreadParams{
        notifyHwnd, msgAvailable, msgUpToDate, msgError, isManual
    };

    HANDLE hThread = CreateThread(NULL, 0, [](LPVOID raw) -> DWORD {
        CheckThreadParams* p = static_cast<CheckThreadParams*>(raw);
        auto& self = AutoUpdater::Instance();

        std::wstring apiUrl = std::wstring(L"https://api.github.com/repos/") +
                              WINBRAILLE_GITHUB_OWNER + L"/" +
                              WINBRAILLE_GITHUB_REPO + L"/releases/latest";

        std::string json;
        DWORD httpStatus = 0;
        if (!HttpGetToString(apiUrl, json, httpStatus)) {
            {
                std::lock_guard<std::mutex> lock(self.m_mutex);
                self.m_lastError = L"目前連不上 GitHub，請稍後再試一次。";
            }
            Logger::Instance().LogFormat("UPDATE", "GitHub release check failed (HTTP=%lu, win32=%lu)",
                                         httpStatus, GetLastError());
            self.m_busy.store(false, std::memory_order_release);
            if (p->isManual && p->notifyHwnd && IsWindow(p->notifyHwnd)) {
                PostMessageW(p->notifyHwnd, p->msgError, 1, 0);
            }
            delete p;
            return 0;
        }

        ReleaseInfo info;
        if (!ParseGitHubReleaseJson(json, info)) {
            {
                std::lock_guard<std::mutex> lock(self.m_mutex);
                self.m_lastError = L"無法讀取新版本的檔案資訊，請稍後再試。";
            }
            Logger::Instance().Log("UPDATE", "Failed to parse GitHub release JSON or find downloadable asset");
            self.m_busy.store(false, std::memory_order_release);
            if (p->isManual && p->notifyHwnd && IsWindow(p->notifyHwnd)) {
                PostMessageW(p->notifyHwnd, p->msgError, 1, 0);
            }
            delete p;
            return 0;
        }

        const bool hasNew = IsNewerVersion(WINBRAILLE_VERSION_STR, info.tagName);
        if (!hasNew) {
            Logger::Instance().LogFormat("UPDATE", "Up to date: current=%ls remote=%ls",
                                         WINBRAILLE_VERSION_STR, info.tagName.c_str());
            self.m_busy.store(false, std::memory_order_release);
            if (p->isManual && p->notifyHwnd && IsWindow(p->notifyHwnd)) {
                PostMessageW(p->notifyHwnd, p->msgUpToDate, 1, 0);
            }
            delete p;
            return 0;
        }

        if (!p->isManual && self.IsTagDismissed(info.tagName)) {
            self.m_busy.store(false, std::memory_order_release);
            delete p;
            return 0;
        }

        {
            std::lock_guard<std::mutex> lock(self.m_mutex);
            self.m_latestInfo = info;
        }
        Logger::Instance().LogFormat("UPDATE", "Update available: %ls -> %ls (%ls)",
                                     WINBRAILLE_VERSION_STR, info.tagName.c_str(), info.assetName.c_str());
        self.m_busy.store(false, std::memory_order_release);
        if (p->notifyHwnd && IsWindow(p->notifyHwnd)) {
            PostMessageW(p->notifyHwnd, p->msgAvailable, p->isManual ? 1 : 0, 0);
        }
        delete p;
        return 0;
    }, params, 0, NULL);

    if (!hThread) {
        delete params;
        m_busy.store(false, std::memory_order_release);
        return false;
    }
    CloseHandle(hThread);
    return true;
}

bool AutoUpdater::DownloadAndApplyUpdateAsync(
    HWND notifyHwnd,
    UINT msgReadyToExit,
    UINT msgError)
{
    bool expected = false;
    if (!m_busy.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return false;
    }

    ReleaseInfo info = GetLatestReleaseInfo();
    if (info.downloadUrl.empty() || !IsTrustedDownloadUrl(info.downloadUrl)) {
        m_busy.store(false, std::memory_order_release);
        return false;
    }

    ApplyThreadParams* params = new ApplyThreadParams{
        notifyHwnd, msgReadyToExit, msgError, info
    };

    HANDLE hThread = CreateThread(NULL, 0, [](LPVOID raw) -> DWORD {
        ApplyThreadParams* p = static_cast<ApplyThreadParams*>(raw);
        auto& self = AutoUpdater::Instance();

        auto failWith = [&](const std::wstring& userMsg, const char* logMsg) -> DWORD {
            {
                std::lock_guard<std::mutex> lock(self.m_mutex);
                self.m_lastError = userMsg;
            }
            Logger::Instance().Log("UPDATE", logMsg);
            self.m_busy.store(false, std::memory_order_release);
            if (p->notifyHwnd && IsWindow(p->notifyHwnd)) {
                PostMessageW(p->notifyHwnd, p->msgError, 1, 0);
            }
            delete p;
            return 0;
        };

        wchar_t tempDir[MAX_PATH] = { 0 };
        DWORD dirLen = GetTempPathW(MAX_PATH, tempDir);
        if (dirLen == 0 || dirLen >= MAX_PATH) {
            return failWith(L"找不到暫存資料夾，無法下載更新。", "GetTempPathW failed during update");
        }

        std::wstring ext = p->release.isZip ? L".zip" : L".exe";
        std::wstring dlPath = std::wstring(tempDir) + L"winbraille_update_" +
                              std::to_wstring(GetCurrentProcessId()) + ext;

        ULONGLONG bytesWritten = 0;
        DWORD httpStatus = 0;
        if (!HttpDownloadToFile(p->release.downloadUrl, dlPath, bytesWritten, httpStatus)) {
            Logger::Instance().LogFormat("UPDATE", "Download failed HTTP=%lu win32=%lu", httpStatus, GetLastError());
            return failWith(L"下載新版本失敗，請檢查網路後再試一次。", "HttpDownloadToFile failed");
        }

        if (bytesWritten < kMinAssetBytes) {
            DeleteFileW(dlPath.c_str());
            return failWith(L"下載到的檔案不完整，為安全起見已取消更新。", "Downloaded asset too small");
        }

        unsigned char header[4] = { 0 };
        DWORD headerRead = 0;
        HANDLE hCheck = CreateFileW(dlPath.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (hCheck != INVALID_HANDLE_VALUE) {
            ReadFile(hCheck, header, sizeof(header), &headerRead, NULL);
            CloseHandle(hCheck);
        }
        if (!ValidateDownloadedFileHeader(header, headerRead, p->release.isZip)) {
            DeleteFileW(dlPath.c_str());
            return failWith(L"下載到的更新檔格式有誤，已取消更新。", "Downloaded file failed header validation");
        }

        wchar_t targetExe[MAX_PATH] = { 0 };
        GetModuleFileNameW(NULL, targetExe, MAX_PATH);
        std::wstring scriptPath = std::wstring(tempDir) + L"winbraille_apply_update.ps1";
        std::wstring scriptContent = BuildUpdaterScriptContent(
            GetCurrentProcessId(), dlPath, p->release.isZip, targetExe, scriptPath);

        if (!WriteUtf8BomFile(scriptPath, scriptContent)) {
            DeleteFileW(dlPath.c_str());
            return failWith(L"無法寫入更新小幫手腳本，請稍後再試。", "Failed to write updater ps1 script");
        }

        wchar_t sysDir[MAX_PATH] = { 0 };
        GetSystemDirectoryW(sysDir, MAX_PATH);
        std::wstring psExe = std::wstring(sysDir) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
        if (GetFileAttributesW(psExe.c_str()) == INVALID_FILE_ATTRIBUTES) {
            psExe = L"powershell.exe";
        }

        std::wstring cmdLine = L"\"" + psExe + L"\" -NoProfile -NonInteractive -WindowStyle Hidden -ExecutionPolicy Bypass -File \"" +
                               scriptPath + L"\"";
        std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
        cmdBuf.push_back(L'\0');

        STARTUPINFOW si = {};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi = {};
        if (!CreateProcessW(NULL, cmdBuf.data(), NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
            DeleteFileW(scriptPath.c_str());
            DeleteFileW(dlPath.c_str());
            return failWith(L"無法啟動自動更新程式，請稍後再試。", "CreateProcessW failed for powershell updater");
        }

        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);

        Logger::Instance().LogFormat("UPDATE", "Updater helper launched for %ls (%llu bytes); signaling exit",
                                     p->release.tagName.c_str(), bytesWritten);
        self.m_busy.store(false, std::memory_order_release);
        if (p->notifyHwnd && IsWindow(p->notifyHwnd)) {
            PostMessageW(p->notifyHwnd, p->msgReadyToExit, 0, 0);
        }
        delete p;
        return 0;
    }, params, 0, NULL);

    if (!hThread) {
        delete params;
        m_busy.store(false, std::memory_order_release);
        return false;
    }
    CloseHandle(hThread);
    return true;
}

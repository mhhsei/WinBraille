#include "screen_reader_context.h"
#include "settings.h"
#include "logger.h"
#include <tlhelp32.h>
#include <objbase.h>
#include <uiautomation.h>
#include <cwctype>

namespace {

constexpr ULONGLONG kManualToggleCooldownMs = 450;

std::wstring ToLowerCopy(const std::wstring& s) {
    std::wstring out = s;
    for (wchar_t& ch : out) {
        ch = static_cast<wchar_t>(towlower(ch));
    }
    return out;
}

std::wstring ExtractExeBasenameLower(const std::wstring& fullPath) {
    if (fullPath.empty()) return L"";
    size_t pos = fullPath.find_last_of(L"\\/");
    std::wstring name = (pos == std::wstring::npos) ? fullPath : fullPath.substr(pos + 1);
    return ToLowerCopy(name);
}

bool EqualsAny(const std::wstring& value, const wchar_t* const* candidates, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (value == candidates[i]) return true;
    }
    return false;
}

bool StartsWith(const std::wstring& value, const wchar_t* prefix) {
    size_t len = wcslen(prefix);
    return value.size() >= len && value.compare(0, len, prefix) == 0;
}

} // namespace

ScreenReaderContext& ScreenReaderContext::Instance() {
    static ScreenReaderContext instance;
    return instance;
}

ScreenReaderContext::ScreenReaderContext()
    : m_effectiveMode(static_cast<int>(InteractionMode::Edit)),
      m_autoMode(static_cast<int>(InteractionMode::Edit)),
      m_activeReader(static_cast<int>(ActiveScreenReader::None)),
      m_manualOverride(static_cast<int>(ManualOverride::None)),
      m_isBrowseCapableApp(false),
      m_focusIsEditableControl(true),
      m_overrideRootHwnd(NULL),
      m_lastManualToggleTick(0),
      m_pAutomation(nullptr),
      m_notifyHwnd(NULL),
      m_notifyMsg(0),
      m_hWakeEvent(NULL),
      m_hStopEvent(NULL),
      m_hWorkerThread(NULL),
      m_pendingProbeFocus(false),
      m_pendingForegroundChange(false),
      m_lastEventHwnd(NULL),
      m_testOverrideEnabled(false),
      m_testReader(ActiveScreenReader::None),
      m_testAutoMode(InteractionMode::Edit)
{
}

ScreenReaderContext::~ScreenReaderContext() {
    StopAsyncWorker();
}

void ScreenReaderContext::StartAsyncWorker(HWND notifyHwnd, UINT notifyMsg) {
    m_notifyHwnd.store(notifyHwnd, std::memory_order_release);
    m_notifyMsg.store(notifyMsg, std::memory_order_release);

    if (m_hWorkerThread != NULL) {
        return;
    }

    m_hWakeEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    m_hStopEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!m_hWakeEvent || !m_hStopEvent) {
        if (m_hWakeEvent) { CloseHandle(m_hWakeEvent); m_hWakeEvent = NULL; }
        if (m_hStopEvent) { CloseHandle(m_hStopEvent); m_hStopEvent = NULL; }
        return;
    }

    m_hWorkerThread = CreateThread(NULL, 0, WorkerThreadProc, this, 0, NULL);
    if (!m_hWorkerThread) {
        CloseHandle(m_hWakeEvent); m_hWakeEvent = NULL;
        CloseHandle(m_hStopEvent); m_hStopEvent = NULL;
    } else {
        m_pendingProbeFocus.store(true, std::memory_order_release);
        SetEvent(m_hWakeEvent);
    }
}

void ScreenReaderContext::StopAsyncWorker() {
    if (m_hStopEvent) {
        SetEvent(m_hStopEvent);
    }
    if (m_hWorkerThread) {
        WaitForSingleObject(m_hWorkerThread, 3000);
        CloseHandle(m_hWorkerThread);
        m_hWorkerThread = NULL;
    }
    if (m_hWakeEvent) {
        CloseHandle(m_hWakeEvent);
        m_hWakeEvent = NULL;
    }
    if (m_hStopEvent) {
        CloseHandle(m_hStopEvent);
        m_hStopEvent = NULL;
    }
    m_notifyHwnd.store(NULL, std::memory_order_release);
}

void ScreenReaderContext::NotifyFocusOrForegroundChanged(HWND hwnd, bool isForegroundChange) {
    m_lastEventHwnd.store(hwnd, std::memory_order_release);
    if (isForegroundChange) {
        m_pendingForegroundChange.store(true, std::memory_order_release);
    }
    m_pendingProbeFocus.store(true, std::memory_order_release);
    if (m_hWakeEvent) {
        SetEvent(m_hWakeEvent);
    }
}

void ScreenReaderContext::RequestAsyncProcessRefresh() {
    if (m_hWakeEvent) {
        SetEvent(m_hWakeEvent);
    }
}

void ScreenReaderContext::OnSettingsChanged() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        RecomputeEffectiveModeLocked(true);
    }
    m_pendingProbeFocus.store(true, std::memory_order_release);
    if (m_hWakeEvent) {
        SetEvent(m_hWakeEvent);
    }
}

InteractionMode ScreenReaderContext::GetEffectiveModeFast() const {
    return static_cast<InteractionMode>(m_effectiveMode.load(std::memory_order_acquire));
}

InteractionMode ScreenReaderContext::GetAutoDetectedModeFast() const {
    return static_cast<InteractionMode>(m_autoMode.load(std::memory_order_acquire));
}

ActiveScreenReader ScreenReaderContext::GetActiveScreenReaderFast() const {
    return static_cast<ActiveScreenReader>(m_activeReader.load(std::memory_order_acquire));
}

bool ScreenReaderContext::IsBrowseModeActiveFast() const {
    return GetEffectiveModeFast() == InteractionMode::Browse;
}

bool ScreenReaderContext::HasManualOverrideToEditFast() const {
    return static_cast<ManualOverride>(m_manualOverride.load(std::memory_order_acquire)) == ManualOverride::ForceEdit;
}

bool ScreenReaderContext::IsBrowseCapableAppFast() const {
    return m_isBrowseCapableApp.load(std::memory_order_acquire);
}

bool ScreenReaderContext::IsFocusEditableFast() const {
    return m_focusIsEditableControl.load(std::memory_order_acquire);
}

HWND ScreenReaderContext::GetRootWindowSafe(HWND hwnd) {
    if (hwnd && IsWindow(hwnd)) {
        HWND root = GetAncestor(hwnd, GA_ROOT);
        if (root) return root;
    }
    return GetForegroundWindow();
}

void ScreenReaderContext::OnScreenReaderModeToggleKey() {
    std::lock_guard<std::mutex> lock(m_mutex);
    ActiveScreenReader reader = GetActiveScreenReaderFast();
    BrowseSwitchMode switchMode = static_cast<BrowseSwitchMode>(Settings::Instance().GetBrowseSwitchMode());
    const bool browseCapable = m_isBrowseCapableApp.load(std::memory_order_acquire);

    // Fix Bug 2: In NVDA/non-Narrator screen readers, ignore CapsLock+Space inside
    // terminals/editors that have no virtual browse cursor unless ManualOnly is chosen.
    if (!browseCapable && reader != ActiveScreenReader::Narrator && switchMode != BrowseSwitchMode::ManualOnly) {
        Logger::Instance().Log("CONTEXT", "Ignored SR toggle hotkey in non-browse app");
        return;
    }

    InteractionMode current = GetEffectiveModeFast();
    ManualOverride nextOverride = (current == InteractionMode::Browse)
        ? ManualOverride::ForceEdit
        : ManualOverride::ForceBrowse;

    m_overrideRootHwnd = GetForegroundWindow();
    m_lastManualToggleTick = GetTickCount64();
    m_manualOverride.store(static_cast<int>(nextOverride), std::memory_order_release);
    RecomputeEffectiveModeLocked(true);

    Logger::Instance().LogFormat("CONTEXT", "SR toggle hotkey observed -> manualOverride=%d effective=%d",
                                 static_cast<int>(nextOverride), m_effectiveMode.load(std::memory_order_relaxed));
}

InteractionMode ScreenReaderContext::ToggleManualModeOverride() {
    std::lock_guard<std::mutex> lock(m_mutex);
    InteractionMode current = GetEffectiveModeFast();
    ManualOverride nextOverride = (current == InteractionMode::Browse)
        ? ManualOverride::ForceEdit
        : ManualOverride::ForceBrowse;

    m_overrideRootHwnd = GetForegroundWindow();
    m_lastManualToggleTick = GetTickCount64();
    m_manualOverride.store(static_cast<int>(nextOverride), std::memory_order_release);
    RecomputeEffectiveModeLocked(true);

    InteractionMode result = GetEffectiveModeFast();
    Logger::Instance().LogFormat("CONTEXT", "Manual chord toggled mode -> effective=%s",
                                 result == InteractionMode::Browse ? "Browse" : "Edit");
    return result;
}

bool ScreenReaderContext::ClearManualEditOverrideOnEscape() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (static_cast<ManualOverride>(m_manualOverride.load(std::memory_order_acquire)) != ManualOverride::ForceEdit) {
        return false;
    }
    BrowseSwitchMode switchMode = static_cast<BrowseSwitchMode>(Settings::Instance().GetBrowseSwitchMode());
    bool canRevert = (GetAutoDetectedModeFast() == InteractionMode::Browse) ||
                     (switchMode == BrowseSwitchMode::EnterOrHotkeyForEdit &&
                      m_isBrowseCapableApp.load(std::memory_order_acquire));
    if (!canRevert) {
        return false;
    }
    m_manualOverride.store(static_cast<int>(ManualOverride::None), std::memory_order_release);
    m_overrideRootHwnd = NULL;
    RecomputeEffectiveModeLocked(true);
    Logger::Instance().Log("CONTEXT", "Escape cleared manual Edit override back to Browse");
    return true;
}

bool ScreenReaderContext::OnEnterKeyPressed() {
    std::lock_guard<std::mutex> lock(m_mutex);
    BrowseSwitchMode switchMode = static_cast<BrowseSwitchMode>(Settings::Instance().GetBrowseSwitchMode());
    if (switchMode != BrowseSwitchMode::EnterOrHotkeyForEdit) {
        return false;
    }
    if (!m_isBrowseCapableApp.load(std::memory_order_acquire) ||
        !m_focusIsEditableControl.load(std::memory_order_acquire)) {
        return false;
    }
    if (GetEffectiveModeFast() != InteractionMode::Browse) {
        return false;
    }

    m_overrideRootHwnd = GetForegroundWindow();
    m_lastManualToggleTick = GetTickCount64();
    m_manualOverride.store(static_cast<int>(ManualOverride::ForceEdit), std::memory_order_release);
    RecomputeEffectiveModeLocked(true);
    Logger::Instance().Log("CONTEXT", "Enter on edit control switched to Edit mode");
    return true;
}

void ScreenReaderContext::ResetManualOverride() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_manualOverride.store(static_cast<int>(ManualOverride::None), std::memory_order_release);
    m_overrideRootHwnd = NULL;
    RecomputeEffectiveModeLocked(true);
}

void ScreenReaderContext::RecomputeEffectiveModeLocked(bool notifyIfChanged) {
    ScreenReaderProfile profile = static_cast<ScreenReaderProfile>(Settings::Instance().GetScreenReaderProfile());
    ActiveScreenReader resolvedReader = ActiveScreenReader::None;

    if (m_testOverrideEnabled) {
        if (profile == ScreenReaderProfile::ForceNVDA) resolvedReader = ActiveScreenReader::NVDA;
        else if (profile == ScreenReaderProfile::ForceNarrator) resolvedReader = ActiveScreenReader::Narrator;
        else resolvedReader = m_testReader;
    } else {
        if (profile == ScreenReaderProfile::ForceNVDA) {
            resolvedReader = ActiveScreenReader::NVDA;
        } else if (profile == ScreenReaderProfile::ForceNarrator) {
            resolvedReader = ActiveScreenReader::Narrator;
        } else {
            resolvedReader = static_cast<ActiveScreenReader>(m_activeReader.load(std::memory_order_acquire));
        }
    }
    m_activeReader.store(static_cast<int>(resolvedReader), std::memory_order_release);

    ManualOverride ov = static_cast<ManualOverride>(m_manualOverride.load(std::memory_order_acquire));
    InteractionMode autoM = static_cast<InteractionMode>(m_autoMode.load(std::memory_order_acquire));
    BrowseSwitchMode switchMode = static_cast<BrowseSwitchMode>(Settings::Instance().GetBrowseSwitchMode());
    const bool browseCapable = m_isBrowseCapableApp.load(std::memory_order_acquire);

    InteractionMode nextEffective = InteractionMode::Edit;
    if (ov == ManualOverride::ForceEdit) {
        nextEffective = InteractionMode::Edit;
    } else if (ov == ManualOverride::ForceBrowse) {
        nextEffective = InteractionMode::Browse;
    } else if (profile == ScreenReaderProfile::Auto && resolvedReader == ActiveScreenReader::None) {
        // Without an active screen reader in Auto mode, keep normal braille typing active
        nextEffective = InteractionMode::Edit;
    } else if (switchMode == BrowseSwitchMode::ManualOnly) {
        nextEffective = InteractionMode::Edit;
    } else if (switchMode == BrowseSwitchMode::EnterOrHotkeyForEdit) {
        nextEffective = browseCapable ? InteractionMode::Browse : InteractionMode::Edit;
    } else {
        nextEffective = autoM;
    }

    int prev = m_effectiveMode.exchange(static_cast<int>(nextEffective), std::memory_order_acq_rel);
    if (notifyIfChanged && prev != static_cast<int>(nextEffective)) {
        HWND hNotify = m_notifyHwnd.load(std::memory_order_acquire);
        UINT msg = m_notifyMsg.load(std::memory_order_acquire);
        if (hNotify && IsWindow(hNotify)) {
            PostMessageW(hNotify, msg, static_cast<WPARAM>(nextEffective), 0);
        }
    }
}

void ScreenReaderContext::SetTestOverride(
    bool enableOverride,
    ActiveScreenReader reader,
    InteractionMode autoMode,
    bool browseCapable,
    bool focusEditable)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_testOverrideEnabled = enableOverride;
    m_testReader = reader;
    m_testAutoMode = autoMode;
    m_manualOverride.store(static_cast<int>(ManualOverride::None), std::memory_order_release);
    m_overrideRootHwnd = NULL;
    m_autoMode.store(static_cast<int>(autoMode), std::memory_order_release);
    m_activeReader.store(static_cast<int>(reader), std::memory_order_release);
    m_isBrowseCapableApp.store(browseCapable, std::memory_order_release);
    m_focusIsEditableControl.store(focusEditable, std::memory_order_release);
    RecomputeEffectiveModeLocked(false);
}

void ScreenReaderContext::ApplyProbedFocusForTest(const FocusProbeInfo& info, bool fgChanged, bool bypassCooldown) {
    std::lock_guard<std::mutex> lock(m_mutex);
    ApplyFocusProbeLocked(info, GetForegroundWindow(), fgChanged, bypassCooldown);
}

ActiveScreenReader ScreenReaderContext::DetectRunningScreenReaderProcess() {
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) {
        return ActiveScreenReader::None;
    }

    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);
    bool foundNarrator = false;
    if (Process32FirstW(hSnap, &pe)) {
        do {
            std::wstring exe = ToLowerCopy(pe.szExeFile);
            if (exe == L"nvda.exe") {
                CloseHandle(hSnap);
                return ActiveScreenReader::NVDA;
            }
            if (exe == L"narrator.exe") {
                foundNarrator = true;
            }
        } while (Process32NextW(hSnap, &pe));
    }

    CloseHandle(hSnap);
    return foundNarrator ? ActiveScreenReader::Narrator : ActiveScreenReader::None;
}

std::wstring ScreenReaderContext::QueryProcessNameLowerByPid(DWORD pid) {
    if (pid == 0) return L"";
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return L"";

    wchar_t path[MAX_PATH] = { 0 };
    DWORD len = MAX_PATH;
    std::wstring result;
    if (QueryFullProcessImageNameW(hProc, 0, path, &len) && len > 0) {
        result = ExtractExeBasenameLower(path);
    }
    CloseHandle(hProc);
    return result;
}

bool ScreenReaderContext::IsBrowseCapableFocus(const FocusProbeInfo& info) {
    static const wchar_t* kAlwaysEditProcesses[] = {
        L"cmd.exe", L"powershell.exe", L"pwsh.exe", L"windowsterminal.exe",
        L"conhost.exe", L"notepad.exe", L"notepad++.exe", L"code.exe",
        L"devenv.exe", L"mintty.exe", L"wezterm-gui.exe", L"alacritty.exe",
        L"winbraille.exe", L"bkey_standalone.exe"
    };
    if (EqualsAny(info.processNameLower, kAlwaysEditProcesses, _countof(kAlwaysEditProcesses))) {
        return false;
    }

    static const wchar_t* kBrowserAndReaderProcesses[] = {
        L"chrome.exe", L"msedge.exe", L"firefox.exe", L"brave.exe",
        L"opera.exe", L"vivaldi.exe", L"arc.exe", L"msedgewebview2.exe",
        L"acrobat.exe", L"acrord32.exe", L"foxitpdfreader.exe",
        L"sumatrapdf.exe", L"hh.exe", L"olk.exe", L"outlook.exe"
    };
    if (EqualsAny(info.processNameLower, kBrowserAndReaderProcesses, _countof(kBrowserAndReaderProcesses))) {
        return true;
    }

    static const wchar_t* kOfficeProcesses[] = {
        L"winword.exe", L"wordpad.exe", L"soffice.bin", L"wps.exe"
    };
    if (EqualsAny(info.processNameLower, kOfficeProcesses, _countof(kOfficeProcesses))) {
        return info.isReadOnly;
    }

    return false;
}

bool ScreenReaderContext::IsEditableControlFocus(const FocusProbeInfo& info) {
    if (info.isReadOnly) return false;

    if (info.classNameLower == L"edit" ||
        StartsWith(info.classNameLower, L"richedit") ||
        info.classNameLower == L"scintilla" ||
        info.classNameLower == L"consolewindowclass" ||
        info.classNameLower == L"cascadia_hosting_window_class") {
        return true;
    }

    if (info.controlTypeId == UIA_EditControlTypeId ||
        info.controlTypeId == UIA_SpinnerControlTypeId) {
        return true;
    }
    if (info.controlTypeId == UIA_ComboBoxControlTypeId && info.isValuePatternAvailable) {
        return true;
    }
    if (info.controlTypeId == UIA_DocumentControlTypeId && info.isValuePatternAvailable) {
        return true;
    }
    if (!info.ariaRoleLower.empty()) {
        if (info.ariaRoleLower == L"textbox" ||
            info.ariaRoleLower == L"searchbox" ||
            info.ariaRoleLower == L"spinbutton") {
            return true;
        }
        if (info.ariaRoleLower == L"combobox" && info.isValuePatternAvailable) {
            return true;
        }
    }
    return false;
}

InteractionMode ScreenReaderContext::ClassifyFocusInfo(const FocusProbeInfo& info) {
    static const wchar_t* kAlwaysEditProcesses[] = {
        L"cmd.exe", L"powershell.exe", L"pwsh.exe", L"windowsterminal.exe",
        L"conhost.exe", L"notepad.exe", L"notepad++.exe", L"code.exe",
        L"devenv.exe", L"mintty.exe", L"wezterm-gui.exe", L"alacritty.exe",
        L"winbraille.exe", L"bkey_standalone.exe"
    };
    if (EqualsAny(info.processNameLower, kAlwaysEditProcesses, _countof(kAlwaysEditProcesses))) {
        return InteractionMode::Edit;
    }

    if (!info.isReadOnly) {
        if (info.classNameLower == L"edit" ||
            StartsWith(info.classNameLower, L"richedit") ||
            info.classNameLower == L"scintilla" ||
            info.classNameLower == L"consolewindowclass" ||
            info.classNameLower == L"cascadia_hosting_window_class") {
            return InteractionMode::Edit;
        }
    }

    // Explicit editable UIA controls always enter Edit mode
    if (info.controlTypeId == UIA_EditControlTypeId && !info.isReadOnly) {
        return InteractionMode::Edit;
    }
    if (info.controlTypeId == UIA_SpinnerControlTypeId && !info.isReadOnly) {
        return InteractionMode::Edit;
    }
    if (info.controlTypeId == UIA_ComboBoxControlTypeId &&
        info.isValuePatternAvailable && !info.isReadOnly) {
        return InteractionMode::Edit;
    }
    if (!info.ariaRoleLower.empty() && !info.isReadOnly) {
        if (info.ariaRoleLower == L"textbox" ||
            info.ariaRoleLower == L"searchbox" ||
            info.ariaRoleLower == L"spinbutton") {
            return InteractionMode::Edit;
        }
        if (info.ariaRoleLower == L"combobox" && info.isValuePatternAvailable) {
            return InteractionMode::Edit;
        }
    }

    // Browser and document readers
    static const wchar_t* kBrowserAndReaderProcesses[] = {
        L"chrome.exe", L"msedge.exe", L"firefox.exe", L"brave.exe",
        L"opera.exe", L"vivaldi.exe", L"arc.exe", L"msedgewebview2.exe",
        L"acrobat.exe", L"acrord32.exe", L"foxitpdfreader.exe",
        L"sumatrapdf.exe", L"hh.exe", L"olk.exe", L"outlook.exe"
    };
    const bool isBrowserOrReader = EqualsAny(
        info.processNameLower, kBrowserAndReaderProcesses, _countof(kBrowserAndReaderProcesses));

    if (isBrowserOrReader) {
        if (info.isReadOnly) {
            return InteractionMode::Browse;
        }
        if (info.controlTypeId == UIA_DocumentControlTypeId) {
            if (info.isValuePatternAvailable && !info.isReadOnly) {
                return InteractionMode::Edit;
            }
            return InteractionMode::Browse;
        }

        // Standard focusable/navigable document elements default to Browse Mode
        switch (info.controlTypeId) {
            case UIA_HyperlinkControlTypeId:
            case UIA_TextControlTypeId:
            case UIA_ButtonControlTypeId:
            case UIA_ComboBoxControlTypeId:
            case UIA_ImageControlTypeId:
            case UIA_ListControlTypeId:
            case UIA_ListItemControlTypeId:
            case UIA_TableControlTypeId:
            case UIA_DataGridControlTypeId:
            case UIA_DataItemControlTypeId:
            case UIA_HeaderControlTypeId:
            case UIA_HeaderItemControlTypeId:
            case UIA_GroupControlTypeId:
            case UIA_PaneControlTypeId:
            case UIA_CheckBoxControlTypeId:
            case UIA_RadioButtonControlTypeId:
            case UIA_TabItemControlTypeId:
            case UIA_CustomControlTypeId:
            case UIA_SemanticZoomControlTypeId:
            case UIA_SeparatorControlTypeId:
            case UIA_TreeItemControlTypeId:
                return InteractionMode::Browse;
            default:
                break;
        }
    }

    // Word processors / document suites
    static const wchar_t* kOfficeProcesses[] = {
        L"winword.exe", L"wordpad.exe", L"soffice.bin", L"wps.exe"
    };
    if (EqualsAny(info.processNameLower, kOfficeProcesses, _countof(kOfficeProcesses))) {
        return info.isReadOnly ? InteractionMode::Browse : InteractionMode::Edit;
    }

    // Default fallback for Explorer, desktop dialogs, Settings, etc.
    return InteractionMode::Edit;
}

bool ScreenReaderContext::ProbeFocusedElementInfo(FocusProbeInfo& outInfo, HWND& outRootHwnd) {
    IUIAutomation* pAuto = reinterpret_cast<IUIAutomation*>(m_pAutomation);
    if (!pAuto) return false;

    outRootHwnd = GetForegroundWindow();
    if (outRootHwnd) {
        DWORD fgPid = 0;
        GetWindowThreadProcessId(outRootHwnd, &fgPid);
        outInfo.processNameLower = QueryProcessNameLowerByPid(fgPid);
    }

    IUIAutomationElement* pFocused = nullptr;
    HRESULT hr = pAuto->GetFocusedElement(&pFocused);
    if (FAILED(hr) || !pFocused) {
        return !outInfo.processNameLower.empty();
    }

    CONTROLTYPEID ctrlType = 0;
    if (SUCCEEDED(pFocused->get_CurrentControlType(&ctrlType))) {
        outInfo.controlTypeId = static_cast<int>(ctrlType);
    }

    BSTR bstrClass = nullptr;
    if (SUCCEEDED(pFocused->get_CurrentClassName(&bstrClass)) && bstrClass) {
        outInfo.classNameLower = ToLowerCopy(bstrClass);
        SysFreeString(bstrClass);
    }

    int pid = 0;
    if (SUCCEEDED(pFocused->get_CurrentProcessId(&pid)) && pid > 0) {
        std::wstring procName = QueryProcessNameLowerByPid(static_cast<DWORD>(pid));
        if (!procName.empty()) {
            outInfo.processNameLower = procName;
        }
    }

    VARIANT var;
    VariantInit(&var);
    if (SUCCEEDED(pFocused->GetCurrentPropertyValue(UIA_IsValuePatternAvailablePropertyId, &var))) {
        if (var.vt == VT_BOOL) {
            outInfo.isValuePatternAvailable = (var.boolVal == VARIANT_TRUE);
        }
        VariantClear(&var);
    }

    VariantInit(&var);
    if (SUCCEEDED(pFocused->GetCurrentPropertyValue(UIA_ValueIsReadOnlyPropertyId, &var))) {
        if (var.vt == VT_BOOL) {
            outInfo.isReadOnly = (var.boolVal == VARIANT_TRUE);
        }
        VariantClear(&var);
    }

    VariantInit(&var);
    if (SUCCEEDED(pFocused->GetCurrentPropertyValue(UIA_IsTextEditPatternAvailablePropertyId, &var))) {
        if (var.vt == VT_BOOL) {
            outInfo.isTextEditPatternAvailable = (var.boolVal == VARIANT_TRUE);
        }
        VariantClear(&var);
    }

    VariantInit(&var);
    if (SUCCEEDED(pFocused->GetCurrentPropertyValue(UIA_AriaRolePropertyId, &var))) {
        if (var.vt == VT_BSTR && var.bstrVal) {
            outInfo.ariaRoleLower = ToLowerCopy(var.bstrVal);
        }
        VariantClear(&var);
    }

    pFocused->Release();
    return true;
}

void ScreenReaderContext::ApplyFocusProbeLocked(
    const FocusProbeInfo& info,
    HWND rootHwnd,
    bool fgChanged,
    bool bypassCooldown)
{
    const bool nextCapable = IsBrowseCapableFocus(info);
    const bool prevEditable = m_focusIsEditableControl.exchange(IsEditableControlFocus(info), std::memory_order_acq_rel);
    const bool nextEditable = m_focusIsEditableControl.load(std::memory_order_acquire);
    m_isBrowseCapableApp.store(nextCapable, std::memory_order_release);

    const InteractionMode nextAuto = ClassifyFocusInfo(info);
    const InteractionMode prevAuto = static_cast<InteractionMode>(
        m_autoMode.exchange(static_cast<int>(nextAuto), std::memory_order_acq_rel));

    if (prevAuto != nextAuto) {
        Logger::Instance().LogFormat(
            "CONTEXT",
            "Auto mode -> %s (proc=%ls, ctrl=%d, class=%ls, ro=%d, val=%d, aria=%ls)",
            nextAuto == InteractionMode::Browse ? "Browse" : "Edit",
            info.processNameLower.c_str(),
            info.controlTypeId,
            info.classNameLower.c_str(),
            info.isReadOnly ? 1 : 0,
            info.isValuePatternAvailable ? 1 : 0,
            info.ariaRoleLower.c_str());
    }

    ManualOverride curOverride = static_cast<ManualOverride>(m_manualOverride.load(std::memory_order_acquire));
    if (curOverride != ManualOverride::None) {
        const ULONGLONG elapsed = GetTickCount64() - m_lastManualToggleTick;
        const bool pastCooldown = bypassCooldown || (elapsed >= kManualToggleCooldownMs);
        const BrowseSwitchMode switchMode = static_cast<BrowseSwitchMode>(Settings::Instance().GetBrowseSwitchMode());

        bool clearReasonFg = fgChanged && rootHwnd != NULL && rootHwnd != m_overrideRootHwnd && pastCooldown;
        bool clearReasonAutoTransition = (switchMode == BrowseSwitchMode::AutoAndManual) &&
                                         (prevAuto != nextAuto) && pastCooldown;
        bool clearReasonLeftEdit = (switchMode == BrowseSwitchMode::EnterOrHotkeyForEdit) &&
                                   (curOverride == ManualOverride::ForceEdit) &&
                                   prevEditable && !nextEditable && pastCooldown;

        if (clearReasonFg || clearReasonAutoTransition || clearReasonLeftEdit) {
            m_manualOverride.store(static_cast<int>(ManualOverride::None), std::memory_order_release);
            m_overrideRootHwnd = NULL;
            Logger::Instance().Log("CONTEXT", clearReasonFg ? "Cleared manual override on foreground window switch"
                                                            : "Cleared manual override on focus transition");
        }
    }

    RecomputeEffectiveModeLocked(true);
}

void ScreenReaderContext::RefreshProcessAndState(bool forceProbeFocus) {
    ActiveScreenReader detectedReader = DetectRunningScreenReaderProcess();
    ScreenReaderProfile profile = static_cast<ScreenReaderProfile>(Settings::Instance().GetScreenReaderProfile());
    ActiveScreenReader resolvedReader = detectedReader;
    if (profile == ScreenReaderProfile::ForceNVDA) {
        resolvedReader = ActiveScreenReader::NVDA;
    } else if (profile == ScreenReaderProfile::ForceNarrator) {
        resolvedReader = ActiveScreenReader::Narrator;
    }

    bool shouldProbe = forceProbeFocus;
    FocusProbeInfo info;
    HWND rootHwnd = GetForegroundWindow();
    if (shouldProbe) {
        ProbeFocusedElementInfo(info, rootHwnd);
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_testOverrideEnabled) return;

    m_activeReader.store(static_cast<int>(resolvedReader), std::memory_order_release);

    bool fgChanged = m_pendingForegroundChange.exchange(false, std::memory_order_acq_rel);
    if (shouldProbe) {
        ApplyFocusProbeLocked(info, rootHwnd, fgChanged, false);
    } else {
        ManualOverride curOverride = static_cast<ManualOverride>(m_manualOverride.load(std::memory_order_acquire));
        if (curOverride != ManualOverride::None) {
            ULONGLONG elapsed = GetTickCount64() - m_lastManualToggleTick;
            if (fgChanged && rootHwnd != NULL && rootHwnd != m_overrideRootHwnd && elapsed >= kManualToggleCooldownMs) {
                m_manualOverride.store(static_cast<int>(ManualOverride::None), std::memory_order_release);
                m_overrideRootHwnd = NULL;
                Logger::Instance().Log("CONTEXT", "Cleared manual override on foreground window switch");
            }
        }
        RecomputeEffectiveModeLocked(true);
    }
}

DWORD WINAPI ScreenReaderContext::WorkerThreadProc(LPVOID param) {
    ScreenReaderContext* self = static_cast<ScreenReaderContext*>(param);

    HRESULT coHr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool coInitOk = SUCCEEDED(coHr);

    IUIAutomation* pAuto = nullptr;
    HRESULT uiaHr = CoCreateInstance(CLSID_CUIAutomation, NULL, CLSCTX_INPROC_SERVER,
                                     IID_IUIAutomation, reinterpret_cast<void**>(&pAuto));
    if (SUCCEEDED(uiaHr) && pAuto) {
        self->m_pAutomation = pAuto;
        Logger::Instance().Log("CONTEXT", "UI Automation background worker initialized");
    } else {
        Logger::Instance().LogFormat("CONTEXT", "CoCreateInstance(CUIAutomation) failed: 0x%08lX", (unsigned long)uiaHr);
    }

    HANDLE handles[2] = { self->m_hStopEvent, self->m_hWakeEvent };
    self->RefreshProcessAndState(true);

    while (true) {
        DWORD waitRes = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
        if (waitRes != WAIT_OBJECT_0 + 1) {
            break;
        }

        // Coalesce rapid focus bursts (browser page load / tabbing) over a brief 60 ms window
        if (WaitForSingleObject(self->m_hStopEvent, 60) == WAIT_OBJECT_0) {
            break;
        }
        ResetEvent(self->m_hWakeEvent);

        bool needFocus = self->m_pendingProbeFocus.exchange(false, std::memory_order_acq_rel);
        self->RefreshProcessAndState(needFocus);
    }

    if (pAuto) {
        pAuto->Release();
        self->m_pAutomation = nullptr;
    }
    if (coInitOk) {
        CoUninitialize();
    }
    return 0;
}

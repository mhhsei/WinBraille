#pragma once
#include <windows.h>
#include <atomic>
#include <mutex>
#include <string>

enum class BrowseModeAction {
    KeepBrailleTyping = 0,
    ReleaseToNormalKeyboard = 1,
    BrailleSingleLetterNav = 2
};

enum class BrowseSwitchMode {
    AutoAndManual = 0,
    EnterOrHotkeyForEdit = 1,
    ManualOnly = 2
};

enum class ScreenReaderProfile {
    Auto = 0,
    ForceNVDA = 1,
    ForceNarrator = 2
};

enum class ActiveScreenReader {
    None = 0,
    NVDA = 1,
    Narrator = 2
};

enum class InteractionMode {
    Edit = 0,
    Browse = 1
};

struct FocusProbeInfo {
    std::wstring processNameLower;
    std::wstring classNameLower;
    int controlTypeId = 0;
    bool isValuePatternAvailable = false;
    bool isReadOnly = false;
    bool isTextEditPatternAvailable = false;
    std::wstring ariaRoleLower;
};

class ScreenReaderContext {
public:
    static ScreenReaderContext& Instance();

    // Background worker lifecycle (never calls COM on the keyboard hook thread)
    void StartAsyncWorker(HWND notifyHwnd, UINT notifyMsg);
    void StopAsyncWorker();
    void NotifyFocusOrForegroundChanged(HWND hwnd, bool isForegroundChange);
    void RequestAsyncProcessRefresh();
    void OnSettingsChanged();

    // Lock-free cached readers safe for WH_KEYBOARD_LL hook
    InteractionMode GetEffectiveModeFast() const;
    InteractionMode GetAutoDetectedModeFast() const;
    ActiveScreenReader GetActiveScreenReaderFast() const;
    bool IsBrowseModeActiveFast() const;
    bool HasManualOverrideToEditFast() const;
    bool IsBrowseCapableAppFast() const;
    bool IsFocusEditableFast() const;

    // Manual sync controls (CapsLock+Space / Insert+Space / Escape / Enter / F+D+Space)
    void OnScreenReaderModeToggleKey();
    InteractionMode ToggleManualModeOverride();
    bool ClearManualEditOverrideOnEscape();
    bool OnEnterKeyPressed();
    void ResetManualOverride();

    // Pure classification logic for unit tests and worker thread
    static InteractionMode ClassifyFocusInfo(const FocusProbeInfo& info);
    static bool IsBrowseCapableFocus(const FocusProbeInfo& info);
    static bool IsEditableControlFocus(const FocusProbeInfo& info);
    static ActiveScreenReader DetectRunningScreenReaderProcess();

    // Deterministic test hooks
    void SetTestOverride(
        bool enableOverride,
        ActiveScreenReader reader = ActiveScreenReader::None,
        InteractionMode autoMode = InteractionMode::Edit,
        bool browseCapable = true,
        bool focusEditable = false);
    void ApplyProbedFocusForTest(
        const FocusProbeInfo& info,
        bool fgChanged = false,
        bool bypassCooldown = true);

private:
    ScreenReaderContext();
    ~ScreenReaderContext();

    enum class ManualOverride {
        None = 0,
        ForceEdit = 1,
        ForceBrowse = 2
    };

    static DWORD WINAPI WorkerThreadProc(LPVOID param);
    static std::wstring QueryProcessNameLowerByPid(DWORD pid);
    static HWND GetRootWindowSafe(HWND hwnd);

    void RefreshProcessAndState(bool forceProbeFocus);
    bool ProbeFocusedElementInfo(FocusProbeInfo& outInfo, HWND& outRootHwnd);
    void ApplyFocusProbeLocked(const FocusProbeInfo& info, HWND rootHwnd, bool fgChanged, bool bypassCooldown);
    void RecomputeEffectiveModeLocked(bool notifyIfChanged);

    std::atomic<int> m_effectiveMode;
    std::atomic<int> m_autoMode;
    std::atomic<int> m_activeReader;
    std::atomic<int> m_manualOverride;
    std::atomic<bool> m_isBrowseCapableApp;
    std::atomic<bool> m_focusIsEditableControl;

    mutable std::mutex m_mutex;
    HWND m_overrideRootHwnd;
    ULONGLONG m_lastManualToggleTick;
    void* m_pAutomation; // IUIAutomation* owned strictly by worker thread

    std::atomic<HWND> m_notifyHwnd;
    std::atomic<UINT> m_notifyMsg;
    HANDLE m_hWakeEvent;
    HANDLE m_hStopEvent;
    HANDLE m_hWorkerThread;
    std::atomic<bool> m_pendingProbeFocus;
    std::atomic<bool> m_pendingForegroundChange;
    std::atomic<HWND> m_lastEventHwnd;

    bool m_testOverrideEnabled;
    ActiveScreenReader m_testReader;
    InteractionMode m_testAutoMode;
};

#pragma once
#include <windows.h>
#include <atomic>
#include <mutex>
#include <string>

class BrailleDeviceDetector {
public:
    static BrailleDeviceDetector& Instance();

    // Non-blocking / read-only 3-tier scan (never calls CreateFile on COM/HID ports)
    bool Refresh();

    // Lock-free cached detection check for WH_KEYBOARD_LL hook
    bool IsDetectedFast() const;

    std::wstring GetDetectedDeviceName() const;

    // Background worker for zero-blocking asynchronous detection
    void StartAsyncWorker(HWND notifyHwnd, UINT notifyMsg);
    void StopAsyncWorker();
    void RequestAsyncRefresh();

    // Test hook to deterministically simulate connected / disconnected states
    void SetTestOverride(bool enableOverride, bool forceDetected = false, const std::wstring& name = L"");

    // Pure matching helper for PnP HardwareID / FriendlyName / DeviceDesc / Mfg
    static bool MatchPnpDeviceStrings(
        const std::wstring& hardwareId,
        const std::wstring& friendlyName,
        const std::wstring& deviceDesc,
        const std::wstring& mfg,
        bool screenReaderRunning,
        std::wstring& outLabel);

    static bool IsScreenReaderProcessRunning();

private:
    BrailleDeviceDetector();
    ~BrailleDeviceDetector();

    static DWORD WINAPI WorkerThreadProc(LPVOID param);

    std::atomic<bool> m_detected;
    mutable std::mutex m_mutex;
    std::wstring m_detectedName;

    std::atomic<HWND> m_notifyHwnd;
    std::atomic<UINT> m_notifyMsg;
    HANDLE m_hWakeEvent;
    HANDLE m_hStopEvent;
    HANDLE m_hWorkerThread;

    bool m_testOverrideEnabled;
    bool m_testForceDetected;
    std::wstring m_testForceName;
};

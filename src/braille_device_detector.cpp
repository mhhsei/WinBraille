#include "braille_device_detector.h"
#include "settings.h"
#include <setupapi.h>
#include <tlhelp32.h>
#include <vector>
#include <cwctype>
#include <cstdio>

#ifndef HID_USAGE_PAGE_BRAILLE
#define HID_USAGE_PAGE_BRAILLE 0x0041
#endif

static std::wstring ToLowerCopy(const std::wstring& s) {
    std::wstring out = s;
    for (wchar_t& ch : out) {
        ch = static_cast<wchar_t>(towlower(ch));
    }
    return out;
}

static bool ContainsSubstr(const std::wstring& haystackLower, const wchar_t* needleLower) {
    return haystackLower.find(needleLower) != std::wstring::npos;
}

static std::wstring PickDisplayLabel(
    const std::wstring& friendlyName,
    const std::wstring& deviceDesc,
    const wchar_t* fallbackLabel)
{
    if (!friendlyName.empty()) return friendlyName;
    if (!deviceDesc.empty()) return deviceDesc;
    return fallbackLabel;
}

static std::wstring ReadDevicePropertyString(HDEVINFO hDevInfo, PSP_DEVINFO_DATA pDevInfoData, DWORD property) {
    DWORD dataType = 0;
    DWORD requiredSize = 0;
    SetupDiGetDeviceRegistryPropertyW(hDevInfo, pDevInfoData, property, &dataType, NULL, 0, &requiredSize);
    if (requiredSize == 0) {
        return L"";
    }

    std::vector<BYTE> buffer(requiredSize + sizeof(wchar_t), 0);
    if (!SetupDiGetDeviceRegistryPropertyW(hDevInfo, pDevInfoData, property, &dataType,
                                           buffer.data(), requiredSize, NULL)) {
        return L"";
    }

    const wchar_t* wptr = reinterpret_cast<const wchar_t*>(buffer.data());
    size_t maxChars = requiredSize / sizeof(wchar_t);

    if (dataType == REG_MULTI_SZ) {
        // Join null-separated multi-string entries with spaces until double-null terminator
        std::wstring joined;
        size_t i = 0;
        while (i < maxChars) {
            if (wptr[i] == L'\0') break;
            if (!joined.empty()) joined.push_back(L' ');
            size_t len = wcsnlen(wptr + i, maxChars - i);
            joined.append(wptr + i, len);
            i += len + 1;
        }
        return joined;
    }

    return std::wstring(wptr, wcsnlen(wptr, maxChars));
}

BrailleDeviceDetector& BrailleDeviceDetector::Instance() {
    static BrailleDeviceDetector instance;
    return instance;
}

BrailleDeviceDetector::BrailleDeviceDetector()
    : m_detected(false),
      m_notifyHwnd(NULL),
      m_notifyMsg(0),
      m_hWakeEvent(NULL),
      m_hStopEvent(NULL),
      m_hWorkerThread(NULL),
      m_testOverrideEnabled(false),
      m_testForceDetected(false)
{
}

BrailleDeviceDetector::~BrailleDeviceDetector() {
    StopAsyncWorker();
}

void BrailleDeviceDetector::StartAsyncWorker(HWND notifyHwnd, UINT notifyMsg) {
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
    }
}

void BrailleDeviceDetector::StopAsyncWorker() {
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

void BrailleDeviceDetector::RequestAsyncRefresh() {
    if (m_hWakeEvent) {
        SetEvent(m_hWakeEvent);
    }
}

DWORD WINAPI BrailleDeviceDetector::WorkerThreadProc(LPVOID param) {
    BrailleDeviceDetector* self = static_cast<BrailleDeviceDetector*>(param);
    HANDLE handles[2] = { self->m_hStopEvent, self->m_hWakeEvent };

    while (true) {
        DWORD waitRes = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
        if (waitRes != WAIT_OBJECT_0 + 1) {
            // Stop event signaled or wait error
            break;
        }

        // Coalesce bursty WM_DEVICECHANGE notifications within a 200 ms window
        if (WaitForSingleObject(self->m_hStopEvent, 200) == WAIT_OBJECT_0) {
            break;
        }
        ResetEvent(self->m_hWakeEvent);

        const bool prev = self->IsDetectedFast();
        const bool now = self->Refresh();
        if (prev != now) {
            HWND hNotify = self->m_notifyHwnd.load(std::memory_order_acquire);
            UINT msg = self->m_notifyMsg.load(std::memory_order_acquire);
            if (hNotify && IsWindow(hNotify)) {
                PostMessageW(hNotify, msg, now ? 1 : 0, 0);
            }
        }
    }
    return 0;
}

bool BrailleDeviceDetector::IsDetectedFast() const {
    return m_detected.load(std::memory_order_acquire);
}

std::wstring BrailleDeviceDetector::GetDetectedDeviceName() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_detectedName;
}

void BrailleDeviceDetector::SetTestOverride(bool enableOverride, bool forceDetected, const std::wstring& name) {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_testOverrideEnabled = enableOverride;
        m_testForceDetected = forceDetected;
        m_testForceName = name;
        if (enableOverride) {
            m_detectedName = forceDetected ? name : L"";
        }
    }
    if (enableOverride) {
        m_detected.store(forceDetected, std::memory_order_release);
    } else {
        Refresh();
    }
}

bool BrailleDeviceDetector::IsScreenReaderProcessRunning() {
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) {
        return false;
    }

    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(PROCESSENTRY32W);
    bool found = false;

    if (Process32FirstW(hSnap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"nvda.exe") == 0 ||
                _wcsicmp(pe.szExeFile, L"jfw.exe") == 0 ||
                _wcsicmp(pe.szExeFile, L"narrator.exe") == 0) {
                found = true;
                break;
            }
        } while (Process32NextW(hSnap, &pe));
    }

    CloseHandle(hSnap);
    return found;
}

bool BrailleDeviceDetector::MatchPnpDeviceStrings(
    const std::wstring& hardwareId,
    const std::wstring& friendlyName,
    const std::wstring& deviceDesc,
    const std::wstring& mfg,
    bool screenReaderRunning,
    std::wstring& outLabel)
{
    const std::wstring hwLower  = ToLowerCopy(hardwareId);
    const std::wstring fnLower  = ToLowerCopy(friendlyName);
    const std::wstring descLower = ToLowerCopy(deviceDesc);
    const std::wstring mfgLower = ToLowerCopy(mfg);
    const std::wstring allLower = hwLower + L" " + fnLower + L" " + descLower + L" " + mfgLower;

    // 1. Dedicated Braille Display USB Vendor IDs (no false positives)
    static const struct {
        const wchar_t* vid;
        const wchar_t* label;
    } DEDICATED_VIDS[] = {
        { L"vid_0f4e", L"Freedom Scientific Focus 點字顯示器" },
        { L"vid_1c71", L"HumanWare 點字顯示器" },
        { L"vid_1fe4", L"Help Tech / Handy Tech 點字顯示器" },
        { L"vid_0904", L"Baum / VisioBraille 點字顯示器" }
    };

    for (const auto& entry : DEDICATED_VIDS) {
        if (ContainsSubstr(hwLower, entry.vid)) {
            outLabel = PickDisplayLabel(friendlyName, deviceDesc, entry.label);
            return true;
        }
    }

    // 2. Vendor / Model keywords (USB & Bluetooth paired/connected devices)
    static const wchar_t* KEYWORDS[] = {
        L"braille",
        L"seika",
        L"focus 14",
        L"focus 40",
        L"focus 80",
        L"focus blue",
        L"brailliant",
        L"brailleedge",
        L"braille edge",
        L"braillesense",
        L"smartbeetle",
        L"smart beetle",
        L"superbraille",
        L"\x8D85\x9EDE", // 超點
        L"hims",
        L"humanware",
        L"freedom scientific",
        L"handy tech",
        L"help tech",
        L"orbit reader",
        L"eurobraille",
        L"papenmeier",
        L"albatross",
        L"optelec",
        L"alva",
        L"supervario",
        L"variopro",
        L"varioconnect",
        L"mantis q",
        L"chameleon 20",
        L"emotion"
    };

    for (const wchar_t* kw : KEYWORDS) {
        if (ContainsSubstr(allLower, kw)) {
            outLabel = PickDisplayLabel(friendlyName, deviceDesc, L"點字顯示器");
            return true;
        }
    }

    // 3. Seika / SuperBraille CP2102 USB-to-UART bridge (only when a screen reader is running)
    if (screenReaderRunning && ContainsSubstr(hwLower, L"vid_10c4&pid_ea60")) {
        outLabel = PickDisplayLabel(friendlyName, deviceDesc, L"Seika / 超點序列點字顯示器");
        return true;
    }

    return false;
}

bool BrailleDeviceDetector::Refresh() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_testOverrideEnabled) {
            m_detected.store(m_testForceDetected, std::memory_order_release);
            m_detectedName = m_testForceDetected ? m_testForceName : L"";
            return m_testForceDetected;
        }
    }

    bool found = false;
    std::wstring foundLabel;

    // Tier 1: USB-IF HID Braille standard (Usage Page 0x41) via Raw Input metadata
    UINT numDevices = 0;
    if (GetRawInputDeviceList(NULL, &numDevices, sizeof(RAWINPUTDEVICELIST)) == 0 && numDevices > 0) {
        std::vector<RAWINPUTDEVICELIST> deviceList(numDevices);
        UINT count = GetRawInputDeviceList(deviceList.data(), &numDevices, sizeof(RAWINPUTDEVICELIST));
        if (count != static_cast<UINT>(-1)) {
            for (UINT i = 0; i < count; ++i) {
                if (deviceList[i].dwType != RIM_TYPEHID) continue;

                RID_DEVICE_INFO info = {};
                info.cbSize = sizeof(RID_DEVICE_INFO);
                UINT cbSize = sizeof(RID_DEVICE_INFO);
                if (GetRawInputDeviceInfoW(deviceList[i].hDevice, RIDI_DEVICEINFO, &info, &cbSize) != static_cast<UINT>(-1)) {
                    if (info.dwType == RIM_TYPEHID && info.hid.usUsagePage == HID_USAGE_PAGE_BRAILLE) {
                        wchar_t buf[96] = {};
                        swprintf_s(buf, L"HID 點字顯示器 (VID_%04lX&PID_%04lX)",
                                   info.hid.dwVendorId, info.hid.dwProductId);
                        found = true;
                        foundLabel = buf;
                        break;
                    }
                }
            }
        }
    }

    // Tier 2: Read-only Windows PnP device tree enumeration (USB + Bluetooth)
    if (!found) {
        const bool srRunning = IsScreenReaderProcessRunning();
        HDEVINFO hDevInfo = SetupDiGetClassDevsW(NULL, NULL, NULL, DIGCF_PRESENT | DIGCF_ALLCLASSES);
        if (hDevInfo != INVALID_HANDLE_VALUE) {
            SP_DEVINFO_DATA devInfoData = {};
            devInfoData.cbSize = sizeof(SP_DEVINFO_DATA);

            for (DWORD idx = 0; SetupDiEnumDeviceInfo(hDevInfo, idx, &devInfoData); ++idx) {
                std::wstring hwId = ReadDevicePropertyString(hDevInfo, &devInfoData, SPDRP_HARDWAREID);
                std::wstring friendly = ReadDevicePropertyString(hDevInfo, &devInfoData, SPDRP_FRIENDLYNAME);
                std::wstring desc = ReadDevicePropertyString(hDevInfo, &devInfoData, SPDRP_DEVICEDESC);
                std::wstring mfg = ReadDevicePropertyString(hDevInfo, &devInfoData, SPDRP_MFG);

                if (MatchPnpDeviceStrings(hwId, friendly, desc, mfg, srRunning, foundLabel)) {
                    found = true;
                    break;
                }
            }
            SetupDiDestroyDeviceInfoList(hDevInfo);
        }
    }

    // Tier 3: Calibration fallback for unrecognized legacy serial braille displays
    if (!found && Settings::Instance().IsBrailleDisplayFallbackEnabled()) {
        found = true;
        foundLabel = L"已校準之點字顯示器";
    }

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_detectedName = found ? foundLabel : L"";
    }
    m_detected.store(found, std::memory_order_release);
    return found;
}

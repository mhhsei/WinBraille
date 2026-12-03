#include "audio_controller.h"
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <algorithm>

AudioController& AudioController::Instance() {
    static AudioController instance;
    return instance;
}

struct ScopedCoInitialize {
    HRESULT hr;
    ScopedCoInitialize() {
        hr = CoInitialize(NULL);
    }
    ~ScopedCoInitialize() {
        if (SUCCEEDED(hr)) {
            CoUninitialize();
        }
    }
};

static IAudioEndpointVolume* GetEndpointVolume() {
    IMMDeviceEnumerator* deviceEnumerator = NULL;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_INPROC_SERVER,
                                  __uuidof(IMMDeviceEnumerator), (LPVOID*)&deviceEnumerator);
    if (FAILED(hr) || !deviceEnumerator) {
        return NULL;
    }

    IMMDevice* defaultDevice = NULL;
    hr = deviceEnumerator->GetDefaultAudioEndpoint(eRender, eConsole, &defaultDevice);
    deviceEnumerator->Release();
    if (FAILED(hr) || !defaultDevice) {
        return NULL;
    }

    IAudioEndpointVolume* endpointVolume = NULL;
    hr = defaultDevice->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_INPROC_SERVER,
                                 NULL, (LPVOID*)&endpointVolume);
    defaultDevice->Release();
    if (FAILED(hr)) {
        return NULL;
    }

    return endpointVolume;
}

int AudioController::AdjustMasterVolume(float delta) {
    ScopedCoInitialize comInit;
    IAudioEndpointVolume* epv = GetEndpointVolume();
    if (!epv) return -1;

    float current = 0.0f;
    epv->GetMasterVolumeLevelScalar(&current);

    float newVol = current + delta;
    if (newVol < 0.0f) newVol = 0.0f;
    if (newVol > 1.0f) newVol = 1.0f;

    epv->SetMasterVolumeLevelScalar(newVol, NULL);

    // If volume was raised, ensure unmuted automatically
    if (delta > 0.0f) {
        BOOL isMuted = FALSE;
        epv->GetMute(&isMuted);
        if (isMuted) {
            epv->SetMute(FALSE, NULL);
        }
    }

    int volPercent = (int)(newVol * 100.0f + 0.5f);
    epv->Release();
    return volPercent;
}

bool AudioController::ToggleMasterMute(bool& outIsMuted) {
    ScopedCoInitialize comInit;
    IAudioEndpointVolume* epv = GetEndpointVolume();
    if (!epv) return false;

    BOOL isMuted = FALSE;
    epv->GetMute(&isMuted);

    BOOL newMute = !isMuted;
    epv->SetMute(newMute, NULL);

    outIsMuted = (newMute != FALSE);
    epv->Release();
    return true;
}

int AudioController::GetMasterVolume() {
    ScopedCoInitialize comInit;
    IAudioEndpointVolume* epv = GetEndpointVolume();
    if (!epv) return -1;

    float current = 0.0f;
    epv->GetMasterVolumeLevelScalar(&current);
    epv->Release();

    return (int)(current * 100.0f + 0.5f);
}

bool AudioController::IsMasterMuted() {
    ScopedCoInitialize comInit;
    IAudioEndpointVolume* epv = GetEndpointVolume();
    if (!epv) return false;

    BOOL isMuted = FALSE;
    epv->GetMute(&isMuted);
    epv->Release();

    return (isMuted != FALSE);
}

static bool IsYouTubeForeground(HWND& outHwnd) {
    HWND hwnd = GetForegroundWindow();
    if (!hwnd) return false;
    outHwnd = hwnd;
    wchar_t title[512] = {};
    if (GetWindowTextW(hwnd, title, 512) > 0) {
        for (wchar_t* p = title; *p; ++p) {
            *p = towlower(*p);
        }
        if (wcsstr(title, L"youtube") != NULL) {
            return true;
        }
    }
    return false;
}

static void SendShiftChar(char ch) {
    WORD vk = (WORD)(ch >= 'a' && ch <= 'z' ? (ch - 'a' + 'A') : ch);

    INPUT inputs[4] = {};

    // 1. Shift Down
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_SHIFT;
    inputs[0].ki.dwFlags = 0;
    inputs[0].ki.dwExtraInfo = 0xBEEFCAFE;

    // 2. Key Down
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = vk;
    inputs[1].ki.dwFlags = 0;
    inputs[1].ki.dwExtraInfo = 0xBEEFCAFE;

    // 3. Key Up
    inputs[2].type = INPUT_KEYBOARD;
    inputs[2].ki.wVk = vk;
    inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
    inputs[2].ki.dwExtraInfo = 0xBEEFCAFE;

    // 4. Shift Up
    inputs[3].type = INPUT_KEYBOARD;
    inputs[3].ki.wVk = VK_SHIFT;
    inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
    inputs[3].ki.dwExtraInfo = 0xBEEFCAFE;

    SendInput(4, inputs, sizeof(INPUT));
}

static void DispatchMediaKey(BYTE vk) {
    INPUT inputs[2] = {};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = vk;
    inputs[0].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
    inputs[0].ki.dwExtraInfo = 0xBEEFCAFE;

    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = vk;
    inputs[1].ki.dwFlags = KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP;
    inputs[1].ki.dwExtraInfo = 0xBEEFCAFE;

    SendInput(2, inputs, sizeof(INPUT));
}

void AudioController::PlayPause() {
    HWND hFg = NULL;
    if (IsYouTubeForeground(hFg)) {
        INPUT inputs[2] = {};
        inputs[0].type = INPUT_KEYBOARD;
        inputs[0].ki.wVk = 'K';
        inputs[0].ki.dwExtraInfo = 0xBEEFCAFE;

        inputs[1].type = INPUT_KEYBOARD;
        inputs[1].ki.wVk = 'K';
        inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
        inputs[1].ki.dwExtraInfo = 0xBEEFCAFE;

        SendInput(2, inputs, sizeof(INPUT));
    }
    DispatchMediaKey(VK_MEDIA_PLAY_PAUSE);
}

void AudioController::NextTrack() {
    HWND hFg = NULL;
    if (IsYouTubeForeground(hFg)) {
        SendShiftChar('N');
    }
    DispatchMediaKey(VK_MEDIA_NEXT_TRACK);
}

void AudioController::PrevTrack() {
    HWND hFg = NULL;
    if (IsYouTubeForeground(hFg)) {
        SendShiftChar('P');
    }
    DispatchMediaKey(VK_MEDIA_PREV_TRACK);
}



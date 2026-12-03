#include "speech_announcer.h"
#include "settings.h"
#define INITGUID
#include <windows.h>
#include <sapi.h>
#include <ole2.h>

SpeechAnnouncer& SpeechAnnouncer::Instance() {
    static SpeechAnnouncer instance;
    return instance;
}

SpeechAnnouncer::SpeechAnnouncer() : m_pVoice(nullptr) {
}

SpeechAnnouncer::~SpeechAnnouncer() {
    Cleanup();
}

void SpeechAnnouncer::Init() {
    if (!m_pVoice) {
        CoInitialize(NULL);
        ISpVoice* pVoice = nullptr;
        HRESULT hr = CoCreateInstance(CLSID_SpVoice, NULL, CLSCTX_ALL, IID_ISpVoice, (void**)&pVoice);
        if (SUCCEEDED(hr) && pVoice) {
            m_pVoice = pVoice;
        }
    }
}

void SpeechAnnouncer::Cleanup() {
    if (m_pVoice) {
        ISpVoice* pVoice = reinterpret_cast<ISpVoice*>(m_pVoice);
        pVoice->Release();
        m_pVoice = nullptr;
    }
}

void SpeechAnnouncer::Speak(const std::wstring& text) {

    if (!m_pVoice) {
        Init();
    }

    if (m_pVoice && !text.empty()) {
        ISpVoice* pVoice = reinterpret_cast<ISpVoice*>(m_pVoice);
        // SPF_ASYNC: Non-blocking
        // SPF_PURGEBEFORESPEAK: Immediately cuts off any previous queued speech so user gets instant status
        pVoice->Speak(text.c_str(), SPF_ASYNC | SPF_PURGEBEFORESPEAK, NULL);
    }
}

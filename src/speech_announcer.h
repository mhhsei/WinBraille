#pragma once
#include <string>

class SpeechAnnouncer {
public:
    static SpeechAnnouncer& Instance();

    void Init();
    void Cleanup();

    // Voice announcement (Asynchronous, purges previous speech)
    void Speak(const std::wstring& text);

private:
    SpeechAnnouncer();
    ~SpeechAnnouncer();

    void* m_pVoice; // ISpVoice*
};

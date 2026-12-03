#pragma once
#include <windows.h>
#include <string>

class AudioController {
public:
    static AudioController& Instance();

    // Adjust master volume by delta (-0.05f to +0.05f)
    // Returns new volume percentage (0 - 100), or -1 on failure
    int AdjustMasterVolume(float delta);

    // Toggle master mute
    // outIsMuted receives the new mute state (true = muted, false = unmuted)
    // Returns true on success
    bool ToggleMasterMute(bool& outIsMuted);

    // Get current master volume percentage (0 - 100)
    int GetMasterVolume();

    // Check if master volume is currently muted
    bool IsMasterMuted();

    // Multimedia Playback Controls (Play/Pause, Next Track, Previous Track)
    void PlayPause();
    void NextTrack();
    void PrevTrack();

private:
    AudioController() = default;
};

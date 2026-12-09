#pragma once
#include <windows.h>
#include "screen_reader_context.h"

struct NavCommand {
    bool handled = false;
    bool valid = false;
    bool pendingPrefix = false;
    WORD vk = 0;
    bool shift = false;
    bool ctrl = false;
    const wchar_t* labelZh = L"";
};

class BrowseNavigator {
public:
    BrowseNavigator();

    void Reset();
    bool HasPendingPrefix() const { return m_shiftNext || m_numberNext; }

    // Translate an 8-dot chord + space into a single-letter / control navigation key
    NavCommand TranslateChord(
        unsigned char dotMask,
        bool hasSpace,
        bool physicalShiftHeld,
        ActiveScreenReader reader);

private:
    bool m_shiftNext;
    bool m_numberNext;
};

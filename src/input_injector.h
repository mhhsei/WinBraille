#pragma once
#include <windows.h>
#include <string>

class InputInjector {
public:
    static void SendUnicode(const std::wstring& text);
    static void SendUnicode(wchar_t ch);
    static void SendZhuyinKeys(const std::string& keys);
    static void SendVirtualKey(WORD vk, bool shift = false);
    static bool IsChineseImeActive();
    static void EnsureChineseImeMode();
    static void EnsureEnglishImeMode();
    static void SendShiftTap();
    static void EnsureHookOnTop();
    static void SetPreInjectHook(void (*fn)());
};

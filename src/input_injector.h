#pragma once
#include <windows.h>
#include <string>

class InputInjector {
public:
    static constexpr ULONG_PTR EXTRA_INFO_TYPING = 0xBEEFCAFE;
    static constexpr ULONG_PTR EXTRA_INFO_NAVIGATION = 0xBEEF5201;

    static void SendUnicode(const std::wstring& text);
    static void SendUnicode(wchar_t ch);
    static void SendZhuyinKeys(const std::string& keys);
    static void SendVirtualKey(WORD vk, bool shift = false);
    static void SendNavigationKey(WORD vk, bool shift = false, bool ctrl = false);
    static bool IsChineseImeActive();
    static void EnsureChineseImeMode();
    static void EnsureEnglishImeMode();
    static void SendShiftTap();
    static void EnsureHookOnTop();
    static void SetPreInjectHook(void (*fn)());
};

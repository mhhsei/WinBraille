#include "browse_navigator.h"
#include "braille_tables.h"

namespace {

char LetterToDigit(char letterLower) {
    if (letterLower >= 'a' && letterLower <= 'i') {
        return static_cast<char>('1' + (letterLower - 'a'));
    }
    if (letterLower == 'j') {
        return '0';
    }
    return '\0';
}

const wchar_t* DigitHeadingLabel(char digitChar) {
    switch (digitChar) {
        case '1': return L"第1層標題";
        case '2': return L"第2層標題";
        case '3': return L"第3層標題";
        case '4': return L"第4層標題";
        case '5': return L"第5層標題";
        case '6': return L"第6層標題";
        case '7': return L"第7層標題";
        case '8': return L"第8層標題";
        case '9': return L"第9層標題";
        default:  return L"標題";
    }
}

const wchar_t* SharedLetterLabel(char lowerCh) {
    switch (lowerCh) {
        case 'h': return L"標題";
        case 'k': return L"連結";
        case 'b': return L"按鈕";
        case 'e': return L"編輯區";
        case 'f': return L"表單";
        case 't': return L"表格";
        case 'l': return L"清單";
        case 'i': return L"清單項目";
        case 'd': return L"地標";
        case 'g': return L"圖形";
        case 'c': return L"下拉選單";
        case 'r': return L"單選";
        case 'x': return L"核取方塊";
        default:  return nullptr;
    }
}

const wchar_t* NvdaOnlyLetterLabel(char lowerCh) {
    switch (lowerCh) {
        case 'u': return L"未訪連結";
        case 'v': return L"已訪連結";
        case 'n': return L"非連結文字";
        case 'q': return L"引言";
        case 'o': return L"內嵌物件";
        case 's': return L"分隔線";
        case 'm': return L"頁框";
        case 'a': return L"註解";
        case 'w': return L"拼字錯誤";
        default:  return nullptr;
    }
}

} // namespace

BrowseNavigator::BrowseNavigator()
    : m_shiftNext(false),
      m_numberNext(false)
{
}

void BrowseNavigator::Reset() {
    m_shiftNext = false;
    m_numberNext = false;
}

NavCommand BrowseNavigator::TranslateChord(
    unsigned char dotMask,
    bool hasSpace,
    bool physicalShiftHeld,
    ActiveScreenReader reader)
{
    NavCommand cmd;
    cmd.handled = true;

    // 1. Space alone
    if (hasSpace && dotMask == 0) {
        Reset();
        cmd.valid = true;
        cmd.vk = VK_SPACE;
        cmd.labelZh = L"空格";
        return cmd;
    }

    // 2. Any other Space + dot combination not handled as a global chord is invalid in nav mode
    if (hasSpace || dotMask == 0) {
        Reset();
        cmd.valid = false;
        return cmd;
    }

    // 3. 8-dot control keys (checked before prefix consumption)
    if (dotMask == 0x40) {
        Reset();
        cmd.valid = true;
        cmd.vk = VK_BACK;
        cmd.labelZh = L"退格";
        return cmd;
    }
    if (dotMask == 0x80) {
        Reset();
        cmd.valid = true;
        cmd.vk = VK_RETURN;
        cmd.labelZh = L"Enter";
        return cmd;
    }
    if (dotMask == 0xC0) {
        Reset();
        cmd.valid = true;
        cmd.vk = VK_ESCAPE;
        cmd.labelZh = L"Escape";
        return cmd;
    }

    // Reject Dot 8 combined with other dots in navigation mode
    if ((dotMask & 0x80) != 0) {
        Reset();
        cmd.valid = false;
        return cmd;
    }

    const bool hasDot7 = (dotMask & 0x40) != 0;
    const unsigned char baseMask = dotMask & 0x3F;

    // 4. 6-dot prefixes (Dot 6 = Shift-next, Dots 3,4,5,6 = Number-next)
    if (!hasDot7 && baseMask == 0x20) {
        m_shiftNext = true;
        cmd.valid = true;
        cmd.pendingPrefix = true;
        cmd.labelZh = L"反向";
        return cmd;
    }
    if (!hasDot7 && baseMask == 0x3C) {
        m_numberNext = true;
        cmd.valid = true;
        cmd.pendingPrefix = true;
        cmd.labelZh = L"數符";
        return cmd;
    }

    const bool reverse = hasDot7 || physicalShiftHeld || m_shiftNext;
    const bool useNumberSign = m_numberNext;
    m_shiftNext = false;
    m_numberNext = false;

    const char asciiCh = static_cast<char>(BRAILLE_ASCII_TABLE[baseMask]);
    char effectiveChar = asciiCh;

    if (useNumberSign) {
        effectiveChar = LetterToDigit(asciiCh);
        if (effectiveChar == '\0') {
            cmd.valid = false;
            return cmd;
        }
    }

    // Default None to NVDA nav table when user manually activates Browse Mode
    const bool isNarrator = (reader == ActiveScreenReader::Narrator);

    // 5. Heading levels 1-6 (NVDA & Narrator) and 7-9 (Narrator only)
    if (effectiveChar >= '1' && effectiveChar <= '9') {
        if (effectiveChar >= '7' && !isNarrator) {
            cmd.valid = false;
            return cmd;
        }
        cmd.valid = true;
        cmd.vk = static_cast<WORD>(effectiveChar);
        cmd.shift = reverse;
        cmd.labelZh = DigitHeadingLabel(effectiveChar);
        return cmd;
    }

    if (effectiveChar == '0') {
        cmd.valid = false;
        return cmd;
    }

    // 6. Paragraph navigation ('p'): native P on Narrator, Ctrl+Down/Up on NVDA
    if (effectiveChar == 'p') {
        cmd.valid = true;
        if (isNarrator) {
            cmd.vk = 'P';
            cmd.shift = reverse;
            cmd.ctrl = false;
            cmd.labelZh = L"段落";
        } else {
            cmd.vk = reverse ? VK_UP : VK_DOWN;
            cmd.shift = false;
            cmd.ctrl = true;
            cmd.labelZh = reverse ? L"上一段落" : L"下一段落";
        }
        return cmd;
    }

    // 7. Shared single-letter navigation keys
    if (const wchar_t* sharedLabel = SharedLetterLabel(effectiveChar)) {
        cmd.valid = true;
        cmd.vk = static_cast<WORD>(effectiveChar - 'a' + 'A');
        cmd.shift = reverse;
        cmd.labelZh = sharedLabel;
        return cmd;
    }

    // 8. NVDA-only single-letter navigation keys
    if (!isNarrator) {
        if (const wchar_t* nvdaLabel = NvdaOnlyLetterLabel(effectiveChar)) {
            cmd.valid = true;
            cmd.vk = static_cast<WORD>(effectiveChar - 'a' + 'A');
            cmd.shift = reverse;
            cmd.labelZh = nvdaLabel;
            return cmd;
        }
    }

    cmd.valid = false;
    return cmd;
}

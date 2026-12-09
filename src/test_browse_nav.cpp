#include <iostream>
#include <cassert>
#include <cstring>
#include <uiautomation.h>
#include "browse_navigator.h"
#include "screen_reader_context.h"
#include "settings.h"

namespace {

// Dot masks matching braille_tables.h: dot1=0x01, dot2=0x02, dot3=0x04, dot4=0x08, dot5=0x10, dot6=0x20, dot7=0x40, dot8=0x80
constexpr unsigned char kDotH = 0x01 | 0x02 | 0x10;             // dots 1,2,5 -> 'h'
constexpr unsigned char kDotK = 0x01 | 0x04;                    // dots 1,3   -> 'k'
constexpr unsigned char kDotP = 0x01 | 0x02 | 0x04 | 0x08;      // dots 1,2,3,4 -> 'p'
constexpr unsigned char kDotU = 0x01 | 0x04 | 0x20;             // dots 1,3,6 -> 'u'
constexpr unsigned char kDotA = 0x01;                           // dot 1      -> 'a'
constexpr unsigned char kDotF = 0x01 | 0x02 | 0x08;             // dots 1,2,4 -> 'f'
constexpr unsigned char kDotG = 0x01 | 0x02 | 0x08 | 0x10;      // dots 1,2,4,5 -> 'g'
constexpr unsigned char kDotLower1 = 0x02;                      // dot 2      -> '1'
constexpr unsigned char kDotLower7 = 0x02 | 0x04 | 0x10 | 0x20; // dots 2,3,5,6 -> '7'
constexpr unsigned char kDot6 = 0x20;
constexpr unsigned char kDot7 = 0x40;
constexpr unsigned char kDot8 = 0x80;
constexpr unsigned char kNumberSign = 0x04 | 0x08 | 0x10 | 0x20; // dots 3,4,5,6 -> '#'

void TestSharedAndProfileNav() {
    std::cout << "[TEST] Shared & NVDA/Narrator profile navigation..." << std::endl;
    BrowseNavigator nav;

    // Heading 'h' -> H on both
    NavCommand c1 = nav.TranslateChord(kDotH, false, false, ActiveScreenReader::NVDA);
    assert(c1.handled && c1.valid && !c1.pendingPrefix && c1.vk == 'H' && !c1.shift && !c1.ctrl);

    NavCommand c2 = nav.TranslateChord(kDotH, false, false, ActiveScreenReader::Narrator);
    assert(c2.handled && c2.valid && c2.vk == 'H' && !c2.shift && !c2.ctrl);

    // Link 'k' -> K on both
    NavCommand k = nav.TranslateChord(kDotK, false, false, ActiveScreenReader::NVDA);
    assert(k.valid && k.vk == 'K');

    // NVDA-only 'u' (unvisited link): valid on NVDA, rejected cleanly on Narrator
    NavCommand uNvda = nav.TranslateChord(kDotU, false, false, ActiveScreenReader::NVDA);
    assert(uNvda.handled && uNvda.valid && uNvda.vk == 'U' && !uNvda.shift);

    NavCommand uNarrator = nav.TranslateChord(kDotU, false, false, ActiveScreenReader::Narrator);
    assert(uNarrator.handled && !uNarrator.valid && uNarrator.vk == 0);

    // Paragraph 'p': Ctrl+Down/Up on NVDA, P / Shift+P on Narrator
    NavCommand pNvda = nav.TranslateChord(kDotP, false, false, ActiveScreenReader::NVDA);
    assert(pNvda.valid && pNvda.vk == VK_DOWN && pNvda.ctrl && !pNvda.shift);

    NavCommand pNvdaBack = nav.TranslateChord(kDotP | kDot7, false, false, ActiveScreenReader::NVDA);
    assert(pNvdaBack.valid && pNvdaBack.vk == VK_UP && pNvdaBack.ctrl && !pNvdaBack.shift);

    NavCommand pNar = nav.TranslateChord(kDotP, false, false, ActiveScreenReader::Narrator);
    assert(pNar.valid && pNar.vk == 'P' && !pNar.ctrl && !pNar.shift);

    NavCommand pNarBack = nav.TranslateChord(kDotP | kDot7, false, false, ActiveScreenReader::Narrator);
    assert(pNarBack.valid && pNarBack.vk == 'P' && !pNarBack.ctrl && pNarBack.shift);

    std::cout << "  -> PASSED" << std::endl;
}

void TestBackwardAndDigitsNav() {
    std::cout << "[TEST] Backward modifiers & heading level digits..." << std::endl;
    BrowseNavigator nav;

    // 1. Backward via Dot 7
    NavCommand hDot7 = nav.TranslateChord(kDotH | kDot7, false, false, ActiveScreenReader::NVDA);
    assert(hDot7.valid && hDot7.vk == 'H' && hDot7.shift);

    // 2. Backward via physical Shift held
    NavCommand hShift = nav.TranslateChord(kDotH, false, true, ActiveScreenReader::NVDA);
    assert(hShift.valid && hShift.vk == 'H' && hShift.shift);

    // 3. Backward via 6-dot Dot 6 prefix
    NavCommand pfxShift = nav.TranslateChord(kDot6, false, false, ActiveScreenReader::NVDA);
    assert(pfxShift.handled && pfxShift.valid && pfxShift.pendingPrefix && nav.HasPendingPrefix());
    NavCommand hPrefixed = nav.TranslateChord(kDotH, false, false, ActiveScreenReader::NVDA);
    assert(hPrefixed.valid && hPrefixed.vk == 'H' && hPrefixed.shift && !nav.HasPendingPrefix());

    // 4. Lower-cell digits 1..6 on both, 7 on Narrator only
    NavCommand d1 = nav.TranslateChord(kDotLower1, false, false, ActiveScreenReader::NVDA);
    assert(d1.valid && d1.vk == '1' && !d1.shift);

    NavCommand d7Nvda = nav.TranslateChord(kDotLower7, false, false, ActiveScreenReader::NVDA);
    assert(d7Nvda.handled && !d7Nvda.valid);

    NavCommand d7Nar = nav.TranslateChord(kDotLower7, false, false, ActiveScreenReader::Narrator);
    assert(d7Nar.valid && d7Nar.vk == '7' && !d7Nar.shift);

    // 5. Literary '#' + letter digits (with Dot 6 backward)
    NavCommand pfxShift2 = nav.TranslateChord(kDot6, false, false, ActiveScreenReader::Narrator);
    assert(pfxShift2.pendingPrefix);
    NavCommand pfxNum = nav.TranslateChord(kNumberSign, false, false, ActiveScreenReader::Narrator);
    assert(pfxNum.pendingPrefix);
    NavCommand h6Prev = nav.TranslateChord(kDotF, false, false, ActiveScreenReader::Narrator); // 'f' -> '6'
    assert(h6Prev.valid && h6Prev.vk == '6' && h6Prev.shift);

    NavCommand pfxNum2 = nav.TranslateChord(kNumberSign, false, false, ActiveScreenReader::Narrator);
    assert(pfxNum2.pendingPrefix);
    NavCommand h7Nar = nav.TranslateChord(kDotG, false, false, ActiveScreenReader::Narrator); // 'g' -> '7'
    assert(h7Nar.valid && h7Nar.vk == '7' && !h7Nar.shift && !nav.HasPendingPrefix());

    NavCommand pfxNum3 = nav.TranslateChord(kNumberSign, false, false, ActiveScreenReader::NVDA);
    assert(pfxNum3.pendingPrefix);
    NavCommand a1 = nav.TranslateChord(kDotA, false, false, ActiveScreenReader::NVDA);
    assert(a1.valid && a1.vk == '1' && !a1.shift);

    // 6. Control keys
    assert(nav.TranslateChord(0, true, false, ActiveScreenReader::NVDA).vk == VK_SPACE);
    assert(nav.TranslateChord(kDot7, false, false, ActiveScreenReader::NVDA).vk == VK_BACK);
    assert(nav.TranslateChord(kDot8, false, false, ActiveScreenReader::NVDA).vk == VK_RETURN);
    assert(nav.TranslateChord(kDot7 | kDot8, false, false, ActiveScreenReader::NVDA).vk == VK_ESCAPE);

    // Non-zero dot + unhandled space is rejected cleanly
    NavCommand badSpace = nav.TranslateChord(kDotH, true, false, ActiveScreenReader::NVDA);
    assert(badSpace.handled && !badSpace.valid);

    std::cout << "  -> PASSED" << std::endl;
}

void TestFocusClassification() {
    std::cout << "[TEST] UIA Focus classification rules..." << std::endl;

    // 1. Terminals & editors stay in Edit mode
    FocusProbeInfo cmdInfo;
    cmdInfo.processNameLower = L"windowsterminal.exe";
    cmdInfo.controlTypeId = UIA_DocumentControlTypeId;
    assert(ScreenReaderContext::ClassifyFocusInfo(cmdInfo) == InteractionMode::Edit);

    FocusProbeInfo notepadInfo;
    notepadInfo.processNameLower = L"notepad.exe";
    notepadInfo.classNameLower = L"richeditd2dpt";
    notepadInfo.controlTypeId = UIA_DocumentControlTypeId;
    assert(ScreenReaderContext::ClassifyFocusInfo(notepadInfo) == InteractionMode::Edit);

    // 2. Chrome / Edge web document -> Browse
    FocusProbeInfo edgeDoc;
    edgeDoc.processNameLower = L"msedge.exe";
    edgeDoc.controlTypeId = UIA_DocumentControlTypeId;
    edgeDoc.isValuePatternAvailable = false;
    edgeDoc.isReadOnly = false;
    assert(ScreenReaderContext::ClassifyFocusInfo(edgeDoc) == InteractionMode::Browse);

    // 3. Chrome / Edge link / button / heading text -> Browse
    FocusProbeInfo edgeLink;
    edgeLink.processNameLower = L"chrome.exe";
    edgeLink.controlTypeId = UIA_HyperlinkControlTypeId;
    assert(ScreenReaderContext::ClassifyFocusInfo(edgeLink) == InteractionMode::Browse);

    // 4. Chrome searchbox / edit input -> Edit
    FocusProbeInfo edgeEdit;
    edgeEdit.processNameLower = L"chrome.exe";
    edgeEdit.controlTypeId = UIA_EditControlTypeId;
    edgeEdit.isValuePatternAvailable = true;
    edgeEdit.isReadOnly = false;
    assert(ScreenReaderContext::ClassifyFocusInfo(edgeEdit) == InteractionMode::Edit);

    // 5. Chrome contenteditable ARIA textbox -> Edit
    FocusProbeInfo ariaTextbox;
    ariaTextbox.processNameLower = L"msedge.exe";
    ariaTextbox.controlTypeId = UIA_GroupControlTypeId;
    ariaTextbox.ariaRoleLower = L"textbox";
    ariaTextbox.isReadOnly = false;
    assert(ScreenReaderContext::ClassifyFocusInfo(ariaTextbox) == InteractionMode::Edit);

    // 5b. Chrome read-only input or non-editable <select> combobox -> Browse
    FocusProbeInfo readOnlyInput;
    readOnlyInput.processNameLower = L"chrome.exe";
    readOnlyInput.controlTypeId = UIA_EditControlTypeId;
    readOnlyInput.isReadOnly = true;
    assert(ScreenReaderContext::ClassifyFocusInfo(readOnlyInput) == InteractionMode::Browse);

    FocusProbeInfo htmlSelect;
    htmlSelect.processNameLower = L"msedge.exe";
    htmlSelect.controlTypeId = UIA_ComboBoxControlTypeId;
    htmlSelect.isValuePatternAvailable = false;
    htmlSelect.isReadOnly = false;
    assert(ScreenReaderContext::ClassifyFocusInfo(htmlSelect) == InteractionMode::Browse);

    // 6. PDF Reader -> Browse
    FocusProbeInfo pdfDoc;
    pdfDoc.processNameLower = L"acrord32.exe";
    pdfDoc.controlTypeId = UIA_DocumentControlTypeId;
    assert(ScreenReaderContext::ClassifyFocusInfo(pdfDoc) == InteractionMode::Browse);

    // 7. Word editable vs read-only
    FocusProbeInfo wordEdit;
    wordEdit.processNameLower = L"winword.exe";
    wordEdit.isReadOnly = false;
    assert(ScreenReaderContext::ClassifyFocusInfo(wordEdit) == InteractionMode::Edit);

    FocusProbeInfo wordReadOnly;
    wordReadOnly.processNameLower = L"winword.exe";
    wordReadOnly.isReadOnly = true;
    assert(ScreenReaderContext::ClassifyFocusInfo(wordReadOnly) == InteractionMode::Browse);

    std::cout << "  -> PASSED" << std::endl;
}

void TestManualOverrideAndEscapeSync() {
    std::cout << "[TEST] Manual override, CapsLock+Space toggle, and Escape reset..." << std::endl;
    auto& ctx = ScreenReaderContext::Instance();
    ctx.SetTestOverride(true, ActiveScreenReader::NVDA, InteractionMode::Browse);

    assert(ctx.IsBrowseModeActiveFast());
    assert(!ctx.HasManualOverrideToEditFast());

    // CapsLock+Space / Insert+Space toggles Browse -> ForceEdit
    ctx.OnScreenReaderModeToggleKey();
    assert(!ctx.IsBrowseModeActiveFast());
    assert(ctx.GetEffectiveModeFast() == InteractionMode::Edit);
    assert(ctx.HasManualOverrideToEditFast());

    // Escape clears ForceEdit back to Browse when autoMode == Browse
    assert(ctx.ClearManualEditOverrideOnEscape());
    assert(ctx.IsBrowseModeActiveFast());
    assert(!ctx.HasManualOverrideToEditFast());

    // Manual F+D+Space chord on an Edit screen forces Browse, Escape does not interfere
    ctx.SetTestOverride(true, ActiveScreenReader::NVDA, InteractionMode::Edit);
    assert(!ctx.IsBrowseModeActiveFast());
    assert(ctx.ToggleManualModeOverride() == InteractionMode::Browse);
    assert(ctx.IsBrowseModeActiveFast());
    assert(!ctx.ClearManualEditOverrideOnEscape());
    assert(ctx.ToggleManualModeOverride() == InteractionMode::Edit);
    assert(!ctx.IsBrowseModeActiveFast());

    ctx.SetTestOverride(false);
    std::cout << "  -> PASSED" << std::endl;
}

void TestBug2AndBug3SyncFixes() {
    std::cout << "[TEST] Non-browse CapsLock+Space guard & same-window focus transition reset..." << std::endl;
    auto& ctx = ScreenReaderContext::Instance();

    // Verify IsBrowseCapableFocus
    FocusProbeInfo braveDoc;
    braveDoc.processNameLower = L"brave.exe";
    braveDoc.controlTypeId = UIA_DocumentControlTypeId;
    assert(ScreenReaderContext::IsBrowseCapableFocus(braveDoc));

    FocusProbeInfo cmdInfo;
    cmdInfo.processNameLower = L"cmd.exe";
    cmdInfo.controlTypeId = UIA_DocumentControlTypeId;
    assert(!ScreenReaderContext::IsBrowseCapableFocus(cmdInfo));

    // Bug 2 fix: Under NVDA in non-browse app (cmd.exe), CapsLock+Space is ignored (stays Edit)
    Settings::Instance().SetBrowseSwitchMode(static_cast<int>(BrowseSwitchMode::AutoAndManual));
    ctx.SetTestOverride(true, ActiveScreenReader::NVDA, InteractionMode::Edit, false, true);
    ctx.OnScreenReaderModeToggleKey();
    assert(!ctx.IsBrowseModeActiveFast());

    // Under Narrator, Scan Mode can toggle even in non-browse apps
    ctx.SetTestOverride(true, ActiveScreenReader::Narrator, InteractionMode::Edit, false, true);
    ctx.OnScreenReaderModeToggleKey();
    assert(ctx.IsBrowseModeActiveFast());

    // Bug 3 fix: Stale ForceEdit override inside browser window clears when focus moves back to document
    ctx.SetTestOverride(true, ActiveScreenReader::NVDA, InteractionMode::Edit, true, true);
    ctx.OnScreenReaderModeToggleKey(); // sets ForceBrowse
    assert(ctx.IsBrowseModeActiveFast());
    ctx.OnScreenReaderModeToggleKey(); // sets ForceEdit
    assert(!ctx.IsBrowseModeActiveFast());
    assert(ctx.HasManualOverrideToEditFast());

    FocusProbeInfo ffEdit;
    ffEdit.processNameLower = L"firefox.exe";
    ffEdit.controlTypeId = UIA_EditControlTypeId;
    ffEdit.isValuePatternAvailable = true;
    ffEdit.isReadOnly = false;
    ctx.ApplyProbedFocusForTest(ffEdit, false, true); // edit -> edit keeps override

    FocusProbeInfo ffDoc;
    ffDoc.processNameLower = L"firefox.exe";
    ffDoc.controlTypeId = UIA_DocumentControlTypeId;
    ffDoc.isReadOnly = true;
    ctx.ApplyProbedFocusForTest(ffDoc, false, true); // edit -> browse clears stale override!
    assert(!ctx.HasManualOverrideToEditFast());
    assert(ctx.IsBrowseModeActiveFast());

    ctx.SetTestOverride(false);
    std::cout << "  -> PASSED" << std::endl;
}

void TestEnterOrHotkeyForEditAndManualOnly() {
    std::cout << "[TEST] EnterOrHotkeyForEdit & ManualOnly switch modes..." << std::endl;
    auto& ctx = ScreenReaderContext::Instance();

    // Mode 1: EnterOrHotkeyForEdit
    Settings::Instance().SetBrowseSwitchMode(static_cast<int>(BrowseSwitchMode::EnterOrHotkeyForEdit));
    ctx.SetTestOverride(true, ActiveScreenReader::NVDA, InteractionMode::Edit, true, true);
    // Landing on an editable field inside browser stays in Browse Mode until Enter or CapsLock+Space!
    assert(ctx.IsBrowseModeActiveFast());

    // Pressing Enter on that editable field enters Edit Mode
    assert(ctx.OnEnterKeyPressed());
    assert(!ctx.IsBrowseModeActiveFast());

    // Pressing Escape returns back to Browse Mode
    assert(ctx.ClearManualEditOverrideOnEscape());
    assert(ctx.IsBrowseModeActiveFast());

    // Enter again -> Edit Mode, then tabbing out to a non-editable link clears back to Browse Mode
    assert(ctx.OnEnterKeyPressed());
    assert(!ctx.IsBrowseModeActiveFast());
    FocusProbeInfo linkInfo;
    linkInfo.processNameLower = L"msedge.exe";
    linkInfo.controlTypeId = UIA_HyperlinkControlTypeId;
    linkInfo.isReadOnly = true;
    ctx.ApplyProbedFocusForTest(linkInfo, false, true);
    assert(ctx.IsBrowseModeActiveFast());

    // Pressing Enter on non-editable link does NOT enter Edit Mode
    assert(!ctx.OnEnterKeyPressed());
    assert(ctx.IsBrowseModeActiveFast());

    // Mode 2: ManualOnly
    Settings::Instance().SetBrowseSwitchMode(static_cast<int>(BrowseSwitchMode::ManualOnly));
    ctx.SetTestOverride(true, ActiveScreenReader::NVDA, InteractionMode::Browse, true, false);
    assert(!ctx.IsBrowseModeActiveFast()); // stays Edit without manual toggle
    ctx.OnScreenReaderModeToggleKey();
    assert(ctx.IsBrowseModeActiveFast());
    ctx.OnScreenReaderModeToggleKey();
    assert(!ctx.IsBrowseModeActiveFast());

    Settings::Instance().SetBrowseSwitchMode(static_cast<int>(BrowseSwitchMode::AutoAndManual));
    ctx.SetTestOverride(false);
    std::cout << "  -> PASSED" << std::endl;
}

void RunLiveUiaSmokeTest() {
    std::cout << "[LIVE] Probing live screen reader process and UIA worker..." << std::endl;
    ActiveScreenReader detected = ScreenReaderContext::DetectRunningScreenReaderProcess();
    std::cout << "  Running ScreenReader process: "
              << (detected == ActiveScreenReader::NVDA ? "NVDA" :
                  detected == ActiveScreenReader::Narrator ? "Narrator" : "None")
              << std::endl;

    auto& ctx = ScreenReaderContext::Instance();
    ctx.StartAsyncWorker(NULL, 0);
    Sleep(250);
    std::cout << "  Worker AutoMode="
              << (ctx.GetAutoDetectedModeFast() == InteractionMode::Browse ? "Browse" : "Edit")
              << ", EffectiveMode="
              << (ctx.GetEffectiveModeFast() == InteractionMode::Browse ? "Browse" : "Edit")
              << std::endl;
    ctx.StopAsyncWorker();
    std::cout << "  -> LIVE SMOKE PASSED" << std::endl;
}

} // namespace

int main(int argc, char** argv) {
    wchar_t tempPath[MAX_PATH] = { 0 };
    GetTempPathW(MAX_PATH, tempPath);
    std::wstring testCfgDir = std::wstring(tempPath) + L"winbraille_test_nav_" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(testCfgDir.c_str(), NULL);
    Settings::Instance().Init(testCfgDir);

    std::cout << "========================================" << std::endl;
    std::cout << "  WinBraille Browse Navigation Tests" << std::endl;
    std::cout << "========================================" << std::endl;

    TestSharedAndProfileNav();
    TestBackwardAndDigitsNav();
    TestFocusClassification();
    TestManualOverrideAndEscapeSync();
    TestBug2AndBug3SyncFixes();
    TestEnterOrHotkeyForEditAndManualOnly();

    if (argc > 1 && std::strcmp(argv[1], "--live-uia") == 0) {
        RunLiveUiaSmokeTest();
    }

    DeleteFileW((testCfgDir + L"\\BKey.ini").c_str());
    RemoveDirectoryW(testCfgDir.c_str());

    std::cout << "========================================" << std::endl;
    std::cout << "  ALL BROWSE NAV TESTS PASSED!" << std::endl;
    std::cout << "========================================" << std::endl;
    return 0;
}

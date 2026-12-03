#include <iostream>
#include <cassert>
#include <string>
#include "braille_tables.h"

// Test standalone Braille ASCII conversion
void test_braille_ascii() {
    std::cout << "[TEST] Running test_braille_ascii..." << std::endl;
    // Dot 1 = F (bit 0 = 0x01) -> 'a'
    assert(BRAILLE_ASCII_TABLE[0x01] == 'a');
    // Dots 1, 2 = F+D (bit 0 | bit 1 = 0x03) -> 'b'
    assert(BRAILLE_ASCII_TABLE[0x03] == 'b');
    // Dots 1, 4 = F+J (bit 0 | bit 3 = 0x09) -> 'c'
    assert(BRAILLE_ASCII_TABLE[0x09] == 'c');
    // Dots 1, 4, 5 = F+J+K (0x01 | 0x08 | 0x10 = 0x19) -> 'd'
    assert(BRAILLE_ASCII_TABLE[0x19] == 'd');
    // Space alone (0x00) -> ' '
    assert(BRAILLE_ASCII_TABLE[0x00] == ' ');
    std::cout << "  -> PASSED" << std::endl;
}

// Test Taiwan Braille Tones table
void test_taiwan_braille_tones() {
    std::cout << "[TEST] Running test_taiwan_braille_tones..." << std::endl;
    assert(BRAILLE_TONES[0].braille_char == '\'');
    assert(BRAILLE_TONES[0].zhuyin_key == ' ');
    assert(BRAILLE_TONES[0].mask == 0x01);

    assert(BRAILLE_TONES[1].braille_char == '1');
    assert(BRAILLE_TONES[1].zhuyin_key == '6');
    assert(BRAILLE_TONES[1].mask == 0x02);

    assert(BRAILLE_TONES[2].braille_char == '`');
    assert(BRAILLE_TONES[2].zhuyin_key == '3');
    assert(BRAILLE_TONES[2].mask == 0x04);

    assert(BRAILLE_TONES[3].braille_char == '\"');
    assert(BRAILLE_TONES[3].zhuyin_key == '4');
    assert(BRAILLE_TONES[3].mask == 0x08);

    assert(BRAILLE_TONES[4].braille_char == 'a');
    assert(BRAILLE_TONES[4].zhuyin_key == '7');
    assert(BRAILLE_TONES[4].mask == 0x10);
    std::cout << "  -> PASSED" << std::endl;
}

// Test Phn.tbl lookup (e.g. ㄓㄜ -> a! with tones 41235)
void test_phn_lookup() {
    std::cout << "[TEST] Running test_phn_lookup..." << std::endl;
    bool found_zhe = false;
    for (size_t i = 0; i < EMBEDDED_PHN_COUNT; ++i) {
        if (std::string(EMBEDDED_PHN_TABLE[i].braille) == "a!") {
            assert(std::string(EMBEDDED_PHN_TABLE[i].zhuyin) == "5k");
            // tones '41235' -> bits 0,1,2,3,4 all set (0x1F)
            assert((EMBEDDED_PHN_TABLE[i].tone_mask & 0x08) != 0); // 4th tone allowed
            assert((EMBEDDED_PHN_TABLE[i].tone_mask & 0x01) != 0); // 1st tone allowed
            found_zhe = true;
            break;
        }
    }
    assert(found_zhe);

    // Test single vowel ㄜ -> '!' with zhuyin 'k'
    bool found_e = false;
    for (size_t i = 0; i < EMBEDDED_PHN_COUNT; ++i) {
        if (std::string(EMBEDDED_PHN_TABLE[i].braille) == "!") {
            assert(std::string(EMBEDDED_PHN_TABLE[i].zhuyin) == "k");
            found_e = true;
            break;
        }
    }
    assert(found_e);
    std::cout << "  -> PASSED" << std::endl;
}

// Test Sign.tbl symbols lookup
void test_sign_lookup() {
    std::cout << "[TEST] Running test_sign_lookup..." << std::endl;
    bool found_bo = false;
    bool found_alpha = false;
    for (size_t i = 0; i < EMBEDDED_SIGN_COUNT; ++i) {
        if (std::string(EMBEDDED_SIGN_TABLE[i].braille) == "#o") {
            assert(std::wstring(EMBEDDED_SIGN_TABLE[i].symbol) == L"ㄅ");
            found_bo = true;
        }
        if (std::string(EMBEDDED_SIGN_TABLE[i].braille) == ".a") {
            assert(std::wstring(EMBEDDED_SIGN_TABLE[i].symbol) == L"α");
            found_alpha = true;
        }
    }
    assert(found_bo);
    assert(found_alpha);
    std::cout << "  -> PASSED" << std::endl;
}

int main() {
    std::cout << "========================================" << std::endl;
    std::cout << "  BKey Standalone Verification Test Suite" << std::endl;
    std::cout << "========================================" << std::endl;
    test_braille_ascii();
    test_taiwan_braille_tones();
    test_phn_lookup();
    test_sign_lookup();
    std::cout << "========================================" << std::endl;
    std::cout << "  ALL TESTS PASSED SUCCESSFULLY! (100%)" << std::endl;
    std::cout << "========================================" << std::endl;
    return 0;
}

#include <unity.h>

#include <cstring>
#include <string>

#include "../../src/constants/strings.h"
#include "../../src/utils/printableText.h"

// rad-app#3436: the page fonts hold only printable ASCII, and the box dropped
// every other character the dashboard sent. The texts below are the ones the
// Lockbox screen review (#2362, part B7) captured on the Test Rig.

void setUp() {}
void tearDown() {}

namespace {

std::string fold(const std::string& text) { return printableText::fold(text); }

bool printable(const std::string& text) {
    for (const char c : text) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x20 || u > 0x7E) return false;
    }
    return true;
}

std::string utf8(uint32_t cp) {
    std::string out;
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
    return out;
}

// rad-app apps/web/src/app/api/lockbox/ask/answer.ts cuts a reason at 90
// characters: 89 of the reason, its trailing space trimmed, then "…".
const char kCutReason[] =
    "Your keyholder has paused hygiene openings until the task you submitted "
    "this morning has\xE2\x80\xA6";

}  // namespace

// The cut reason ran into the box's own sentence: "... has The box stays
// locked." (G08, U04).
void test_a_cut_reason_ends_in_dots_before_the_box_sentence() {
    TEST_ASSERT_EQUAL_STRING(
        "Your keyholder has paused hygiene openings until the task you "
        "submitted this morning has... The box stays locked.",
        (fold(kCutReason) + Str::Screen::BREAK_REFUSED_SUFFIX).c_str());
    TEST_ASSERT_EQUAL_STRING(
        "Your keyholder has paused hygiene openings until the task you "
        "submitted this morning has... The box stays locked until Chaster "
        "allows it.",
        (fold(kCutReason) + Str::Screen::UNLOCK_REFUSED_SUFFIX).c_str());
}

// "requested  waiting" (G06): the dash left two spaces.
void test_dashes_become_hyphens() {
    TEST_ASSERT_EQUAL_STRING(
        "A break has already been requested - waiting for the device.",
        fold("A break has already been requested \xE2\x80\x94 waiting for "
             "the device.")
            .c_str());
    TEST_ASSERT_EQUAL_STRING("10-20 min", fold("10\xE2\x80\x93" "20 min").c_str());
    TEST_ASSERT_EQUAL_STRING("-5", fold("\xE2\x88\x92" "5").c_str());
}

void test_quotes_and_spaces_become_plain_ones() {
    TEST_ASSERT_EQUAL_STRING(
        "Don't open \"Hygiene\" yet",
        fold("Don\xE2\x80\x99t open \xE2\x80\x9CHygiene\xE2\x80\x9D yet")
            .c_str());
    TEST_ASSERT_EQUAL_STRING("\"Lock\" 'one'",
                             fold("\xC2\xAB" "Lock\xC2\xBB \xE2\x80\x98one"
                                  "\xE2\x80\x99")
                                 .c_str());
    // No-break, narrow no-break and thin spaces.
    TEST_ASSERT_EQUAL_STRING("5 min 2 h 3 s",
                             fold("5\xC2\xA0min 2\xE2\x80\xAFh 3\xE2\x80\x89s")
                                 .c_str());
}

void test_accented_letters_lose_their_accent() {
    TEST_ASSERT_EQUAL_STRING("Zoe", fold("Zo\xC3\xAB").c_str());
    TEST_ASSERT_EQUAL_STRING("Jose Muller", fold("Jos\xC3\xA9 M\xC3\xBCller").c_str());
    TEST_ASSERT_EQUAL_STRING("AEsir Strasse", fold("\xC3\x86sir Stra\xC3\x9F" "e").c_str());
    TEST_ASSERT_EQUAL_STRING("Creme brulee", fold("Cr\xC3\xA8me br\xC3\xBBl\xC3\xA9" "e").c_str());
    TEST_ASSERT_EQUAL_STRING("OEuvre", fold("\xC5\x92uvre").c_str());
}

// Anything else is left out, without a double space or a space at either end.
void test_other_characters_are_left_out_without_extra_spaces() {
    TEST_ASSERT_EQUAL_STRING("Good job",
                             fold("Good \xF0\x9F\x8E\x89 job").c_str());
    TEST_ASSERT_EQUAL_STRING("Good job",
                             fold("\xF0\x9F\x94\x92 Good job \xF0\x9F\x94\x92")
                                 .c_str());
    TEST_ASSERT_EQUAL_STRING("Lock 1",
                             fold("Lock \xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F"
                                  "\x92\xBB\xEF\xB8\x8F 1")
                                 .c_str());
    TEST_ASSERT_EQUAL_STRING("ab", fold("a\xE2\x80\x8B" "b").c_str());  // zero-width space
    TEST_ASSERT_EQUAL_STRING("", fold("\xF0\x9F\x94\x92").c_str());
    // Control bytes and malformed sequences.
    TEST_ASSERT_EQUAL_STRING("Tasks pending",
                             fold("Tasks\x07 pending\n").c_str());
    TEST_ASSERT_EQUAL_STRING("a b", fold("a \xE2\x80 b").c_str());
    TEST_ASSERT_EQUAL_STRING("a b", fold("a \x80\xBF b").c_str());
    // Spaces the dashboard sent are kept.
    TEST_ASSERT_EQUAL_STRING("a  b ", fold("a  b ").c_str());
}

void test_printable_ascii_is_kept() {
    std::string ascii;
    for (char c = ' '; c <= '~'; c++) ascii += c;
    TEST_ASSERT_EQUAL_STRING(ascii.c_str(), fold(ascii).c_str());
}

// Every code point gives printable ASCII no longer than its UTF-8 sequence,
// which is what lets copy() write over its own input.
void test_every_code_point_folds_to_shorter_printable_ascii() {
    for (uint32_t cp = 0x20; cp < 0x30000; cp++) {
        if (cp >= 0xD800 && cp <= 0xDFFF) continue;
        if (cp == 0x7F) continue;
        const std::string in = utf8(cp);
        const std::string out = fold(in);
        TEST_ASSERT_TRUE(printable(out));
        TEST_ASSERT_LESS_OR_EQUAL_size_t(in.size(), out.size());
    }
}

void test_copy_is_bounded_and_works_in_place() {
    // A reason longer than the buffer stops before the replacement that does
    // not fit; it never ends in part of one.
    char out[12];
    TEST_ASSERT_EQUAL_size_t(
        10, printableText::copy(out, sizeof(out), "Not yet ok\xE2\x80\xA6"));
    TEST_ASSERT_EQUAL_STRING("Not yet ok", out);
    TEST_ASSERT_EQUAL_size_t(
        9, printableText::copy(out, sizeof(out), "Not yet o\xE2\x80\xA6"));
    TEST_ASSERT_EQUAL_STRING("Not yet o", out);  // never ".." of a "..."

    char roomy[16];
    TEST_ASSERT_EQUAL_size_t(
        12, printableText::copy(roomy, sizeof(roomy), "Not yet o\xE2\x80\xA6"));
    TEST_ASSERT_EQUAL_STRING("Not yet o...", roomy);

    // In place.
    char text[96];
    strcpy(text, kCutReason);
    printableText::copy(text, sizeof(text), text);
    TEST_ASSERT_EQUAL_STRING(fold(kCutReason).c_str(), text);
    strcpy(text, "Jos\xC3\xA9 \xF0\x9F\x8E\x89 \xE2\x80\x94 M\xC3\xBCller\xE2\x80\xA6");
    printableText::copy(text, sizeof(text), text);
    TEST_ASSERT_EQUAL_STRING("Jose - Muller...", text);

    TEST_ASSERT_EQUAL_size_t(0, printableText::copy(out, sizeof(out), nullptr));
    TEST_ASSERT_EQUAL_STRING("", out);
    TEST_ASSERT_EQUAL_size_t(0, printableText::copy(out, 0, "x"));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_cut_reason_ends_in_dots_before_the_box_sentence);
    RUN_TEST(test_dashes_become_hyphens);
    RUN_TEST(test_quotes_and_spaces_become_plain_ones);
    RUN_TEST(test_accented_letters_lose_their_accent);
    RUN_TEST(test_other_characters_are_left_out_without_extra_spaces);
    RUN_TEST(test_printable_ascii_is_kept);
    RUN_TEST(test_every_code_point_folds_to_shorter_printable_ascii);
    RUN_TEST(test_copy_is_bounded_and_works_in_place);
    return UNITY_END();
}

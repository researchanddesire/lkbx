#include <unity.h>

#include <cmath>
#include <cstdint>

#include "../../src/constants/menuPalette.h"

// rad-app#3396: on the home, Settings and lock menus every unselected item was
// drawn in Colors::bgGray600, 2.8:1 on the black page, and the unselected
// Emergency Unlock in Colors::dimRed, 2.0:1. These checks hold the menu
// palette to the WCAG 2.x contrast ratio body text of this size needs (4.5:1)
// and keep the selected row brighter than the rest.
//
// rad-app#3401: the button hints at the bottom of the other pages ("< Back",
// "Lock >") and the LOCAL PLAY label used the same 2.8:1 grey; they now use
// MenuPalette::hint, held to the same ratio.

void setUp() {}
void tearDown() {}

namespace {

// RGB565 -> 8-bit channels by bit replication, as the framebuffer capture
// (`screen`) expands them.
struct Rgb {
    int r;
    int g;
    int b;
};

Rgb expand(uint16_t c) {
    const int r = (c >> 11) & 0x1f;
    const int g = (c >> 5) & 0x3f;
    const int b = c & 0x1f;
    return {(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)};
}

double linear(int channel) {
    const double v = channel / 255.0;
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}

double luminance(uint16_t c) {
    const Rgb rgb = expand(c);
    return 0.2126 * linear(rgb.r) + 0.7152 * linear(rgb.g) +
           0.0722 * linear(rgb.b);
}

double contrast(uint16_t a, uint16_t b) {
    const double la = luminance(a);
    const double lb = luminance(b);
    const double hi = la > lb ? la : lb;
    const double lo = la > lb ? lb : la;
    return (hi + 0.05) / (lo + 0.05);
}

// The colours the menus drew with before rad-app#3396.
constexpr uint16_t OLD_UNFOCUSED = 0x4aac;  // Colors::bgGray600
constexpr uint16_t OLD_EMERGENCY_UNFOCUSED = 0x8000;  // Colors::dimRed
constexpr uint16_t OLD_EMERGENCY_FOCUSED = 0xf800;    // Colors::red

constexpr double BODY_TEXT = 4.5;

}  // namespace

void test_contrast_matches_known_values() {
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 21.0, contrast(0xffff, 0x0000));
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 1.0, contrast(0x8452, 0x8452));
    // The values the review measured on the captures (A01-A03, A11-A15).
    TEST_ASSERT_DOUBLE_WITHIN(0.05, 2.77, contrast(OLD_UNFOCUSED, 0x0000));
    TEST_ASSERT_DOUBLE_WITHIN(0.05, 17.7,
                              contrast(0xffff, MenuPalette::highlight));
    TEST_ASSERT_DOUBLE_WITHIN(0.05, 1.98,
                              contrast(OLD_EMERGENCY_UNFOCUSED, 0x0000));
}

void test_old_colours_fail() {
    TEST_ASSERT_TRUE(contrast(OLD_UNFOCUSED, MenuPalette::page) < BODY_TEXT);
    TEST_ASSERT_TRUE(contrast(OLD_EMERGENCY_UNFOCUSED, MenuPalette::page) <
                     BODY_TEXT);
    // The selected Emergency Unlock's pure red on its bar fell just short.
    TEST_ASSERT_TRUE(contrast(OLD_EMERGENCY_FOCUSED, MenuPalette::highlight) <
                     BODY_TEXT);
}

void test_unselected_items_are_readable() {
    TEST_ASSERT_TRUE(contrast(MenuPalette::unfocusedText, MenuPalette::page) >=
                     BODY_TEXT);
    TEST_ASSERT_DOUBLE_WITHIN(
        0.05, 6.04, contrast(MenuPalette::unfocusedText, MenuPalette::page));
}

void test_selected_item_stands_out() {
    // The selected item's text on its bar stays readable...
    TEST_ASSERT_TRUE(contrast(MenuPalette::focusedText,
                              MenuPalette::highlight) >= BODY_TEXT);
    // ...and clearly brighter than every unselected item, so the selection
    // does not rest on the dark bar alone.
    TEST_ASSERT_TRUE(luminance(MenuPalette::focusedText) >
                     luminance(MenuPalette::unfocusedText));
    TEST_ASSERT_TRUE(
        contrast(MenuPalette::focusedText, MenuPalette::unfocusedText) >= 3.0);
    TEST_ASSERT_TRUE(MenuPalette::highlight != MenuPalette::page);
}

void test_emergency_unlock_is_readable_in_both_states() {
    // Unselected, on the page.
    TEST_ASSERT_TRUE(contrast(MenuPalette::emergencyUnfocused,
                              MenuPalette::page) >= BODY_TEXT);
    // Selected, on its bar.
    TEST_ASSERT_TRUE(contrast(MenuPalette::emergencyFocused,
                              MenuPalette::highlight) >= BODY_TEXT);
    // The selected red is the brighter one.
    TEST_ASSERT_TRUE(luminance(MenuPalette::emergencyFocused) >
                     luminance(MenuPalette::emergencyUnfocused));
}

void test_emergency_unlock_stays_red() {
    // Both states keep red well ahead of green and blue, so the row still
    // reads as the dangerous one beside the grey items.
    const uint16_t emergency[] = {MenuPalette::emergencyFocused,
                                  MenuPalette::emergencyUnfocused};
    for (const uint16_t c : emergency) {
        const Rgb rgb = expand(c);
        TEST_ASSERT_EQUAL(255, rgb.r);
        TEST_ASSERT_TRUE(rgb.g <= 110);
        TEST_ASSERT_TRUE(rgb.b <= 110);
    }
}

void test_button_hints_are_readable() {
    // Label, arrow and outline of every hint, and the LOCAL PLAY label, sit
    // on the black page.
    TEST_ASSERT_TRUE(contrast(MenuPalette::hint, MenuPalette::page) >=
                     BODY_TEXT);
    TEST_ASSERT_DOUBLE_WITHIN(0.05, 6.04,
                              contrast(MenuPalette::hint, MenuPalette::page));
    // The grey they used before (captures A09, A17-A20) did not reach it.
    TEST_ASSERT_TRUE(contrast(OLD_UNFOCUSED, MenuPalette::page) < BODY_TEXT);
    TEST_ASSERT_TRUE(MenuPalette::hint != OLD_UNFOCUSED);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_contrast_matches_known_values);
    RUN_TEST(test_old_colours_fail);
    RUN_TEST(test_unselected_items_are_readable);
    RUN_TEST(test_selected_item_stands_out);
    RUN_TEST(test_emergency_unlock_is_readable_in_both_states);
    RUN_TEST(test_emergency_unlock_stays_red);
    RUN_TEST(test_button_hints_are_readable);
    return UNITY_END();
}

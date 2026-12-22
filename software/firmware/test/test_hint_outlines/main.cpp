#include <unity.h>

#include <cstdint>

#include "../../src/constants/Sizes.h"
#include "../../src/ui/hintOutlines.h"

// rad-app#3402: drawButtons drew the right hint's outline under
// `if (left.visible)`. A page with only a right hint ("Menu >" on the locked
// pages and the Chaster answers, "Accept >", "End Break >") had no outline
// around it, and a page with only "< Back" (Timer Unavailable, Add time, the
// vote page) had an empty box on the right. Each outline now goes with its
// own hint, and a page with both keeps the layout it had.

void setUp() {}
void tearDown() {}

namespace {

// FreeSans9pt7b label widths are what drawButtons measures; any widths do
// for the layout.
constexpr uint16_t BACK_TEXT = 38;  // "Back"
constexpr uint16_t MENU_TEXT = 46;  // "Menu"
constexpr uint16_t LOCK_TEXT = 39;  // "Lock"

constexpr int16_t W = Display::WIDTH;
constexpr int16_t H = Display::HEIGHT;
constexpr int16_t MARGIN = Display::Padding::P2;

hintOutlines::Outlines layout(bool leftVisible, uint16_t leftText,
                              bool rightVisible, uint16_t rightText) {
    return hintOutlines::forHints(leftVisible, leftText, rightVisible,
                                  rightText, W, H, MARGIN);
}

void expectBox(int16_t x, int16_t y, int16_t w, int16_t h,
               const hintOutlines::Box& box) {
    TEST_ASSERT_EQUAL_INT16(x, box.x);
    TEST_ASSERT_EQUAL_INT16(y, box.y);
    TEST_ASSERT_EQUAL_INT16(w, box.w);
    TEST_ASSERT_EQUAL_INT16(h, box.h);
}

}  // namespace

void test_an_outline_fits_its_label_and_arrow() {
    // 10 px either side of the label plus the 24 px arrow, as before.
    TEST_ASSERT_EQUAL_INT16(BACK_TEXT + 20 + 24, hintOutlines::width(BACK_TEXT));
    TEST_ASSERT_EQUAL_INT16(44, hintOutlines::width(0));
}

void test_two_hints_keep_their_layout() {
    // "< Back" and "Lock >": the same two boxes the page drew before.
    const auto out = layout(true, BACK_TEXT, true, LOCK_TEXT);
    TEST_ASSERT_EQUAL_UINT8(2, out.count);
    expectBox(12, 216, 82, 24, out.boxes[0]);
    expectBox(W - 12 - 83, 216, 83, 24, out.boxes[1]);
}

void test_a_right_hint_alone_is_outlined() {
    // "Menu >" on a locked page gets the outline "Lock >" has beside
    // "< Back", sized for its own label.
    const auto out = layout(false, 0, true, MENU_TEXT);
    TEST_ASSERT_EQUAL_UINT8(1, out.count);
    expectBox(W - MARGIN - hintOutlines::width(MENU_TEXT), H - 24,
              hintOutlines::width(MENU_TEXT), 24, out.boxes[0]);
    const auto both = layout(true, BACK_TEXT, true, MENU_TEXT);
    expectBox(both.boxes[1].x, both.boxes[1].y, both.boxes[1].w,
              both.boxes[1].h, out.boxes[0]);
}

void test_a_left_hint_alone_leaves_the_right_empty() {
    // "< Back" only: one box on the left, nothing on the right half.
    const auto out = layout(true, BACK_TEXT, false, 0);
    TEST_ASSERT_EQUAL_UINT8(1, out.count);
    expectBox(MARGIN, H - 24, hintOutlines::width(BACK_TEXT), 24,
              out.boxes[0]);
    TEST_ASSERT_TRUE(out.boxes[0].x + out.boxes[0].w < W / 2);
}

void test_no_hints_no_outlines() {
    TEST_ASSERT_EQUAL_UINT8(0, layout(false, BACK_TEXT, false, LOCK_TEXT).count);
}

void test_outlines_sit_on_the_bottom_edge_inside_the_margins() {
    const auto out = layout(true, BACK_TEXT, true, LOCK_TEXT);
    for (uint8_t i = 0; i < out.count; i++) {
        const auto& box = out.boxes[i];
        TEST_ASSERT_EQUAL_INT16(H, box.y + box.h);
        TEST_ASSERT_TRUE(box.x >= MARGIN);
        TEST_ASSERT_TRUE(box.x + box.w <= W - MARGIN);
    }
    // The left box ends before the right one starts.
    TEST_ASSERT_TRUE(out.boxes[0].x + out.boxes[0].w < out.boxes[1].x);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_an_outline_fits_its_label_and_arrow);
    RUN_TEST(test_two_hints_keep_their_layout);
    RUN_TEST(test_a_right_hint_alone_is_outlined);
    RUN_TEST(test_a_left_hint_alone_leaves_the_right_empty);
    RUN_TEST(test_no_hints_no_outlines);
    RUN_TEST(test_outlines_sit_on_the_bottom_edge_inside_the_margins);
    return UNITY_END();
}

#include <unity.h>

#include <algorithm>
#include <cstdlib>
#include <vector>

#include "FrameBuffer.h"

// lib/FrameBuffer keeps two pictures in memory and hands out only what the
// panel does not show yet. A model panel applies every slice here, so each
// check compares what a person would see with what was drawn, and counts what
// it cost to get there.

namespace {

constexpr int kWidth = 320;
constexpr int kHeight = 240;
constexpr uint16_t kBlack = 0x0000;
constexpr uint16_t kWhite = 0xFFFF;
constexpr uint16_t kGuard = 0xA5C3;

struct Bench {
    static constexpr size_t kWords =
        FrameBuffer::memoryBytes(kWidth, kHeight) / sizeof(uint16_t);

    std::vector<uint16_t> memory;
    std::vector<uint16_t> panel;
    std::vector<uint16_t> expected;
    FrameBuffer frame;
    int windows = 0;
    long pixels = 0;
    int calls = 0;

    Bench()
        : memory(kWords + 2, kGuard),
          panel(kWidth * kHeight, 0x1234),
          expected(kWidth * kHeight, kBlack) {
        TEST_ASSERT_TRUE(frame.begin(memory.data() + 1, kWidth, kHeight));
    }

    void expectRect(int x, int y, int w, int h, uint16_t color) {
        for (int row = std::max(0, y); row < std::min(kHeight, y + h); ++row)
            for (int col = std::max(0, x); col < std::min(kWidth, x + w); ++col)
                expected[row * kWidth + col] = color;
    }

    void fill(int x, int y, int w, int h, uint16_t color) {
        frame.fill(x, y, w, h, color);
        expectRect(x, y, w, h, color);
    }

    void apply(const FrameBuffer::Slice &slice) {
        TEST_ASSERT_TRUE(slice.w > 0 && slice.h > 0);
        TEST_ASSERT_TRUE(slice.x >= 0 && slice.x + slice.w <= kWidth);
        TEST_ASSERT_TRUE(slice.y >= 0 && slice.y + slice.h <= kHeight);
        for (int row = 0; row < slice.h; ++row)
            for (int col = 0; col < slice.w; ++col)
                panel[(slice.y + row) * kWidth + slice.x + col] =
                    slice.pixels[row * slice.stride + col];
        ++windows;
        pixels += static_cast<long>(slice.w) * slice.h;
    }

    // One pass from the top to the bottom.
    void pass() {
        windows = 0;
        pixels = 0;
        calls = 0;
        FrameBuffer::Slice slice;
        for (;;) {
            TEST_ASSERT_LESS_THAN(20000, ++calls);
            const FrameBuffer::Next next = frame.nextSlice(slice);
            if (next == FrameBuffer::Next::Done) return;
            if (next == FrameBuffer::Next::Send) apply(slice);
        }
    }

    void assertShown() {
        TEST_ASSERT_TRUE(panel == expected);
        TEST_ASSERT_EQUAL_HEX16(kGuard, memory.front());
        TEST_ASSERT_EQUAL_HEX16(kGuard, memory.back());
    }
};

}  // namespace

void setUp() {}
void tearDown() {}

void test_refuses_what_it_cannot_use() {
    FrameBuffer frame;
    uint16_t memory[8];
    FrameBuffer::Slice slice;
    TEST_ASSERT_FALSE(frame.ready());
    TEST_ASSERT_FALSE(frame.begin(nullptr, 1, 1));
    TEST_ASSERT_FALSE(frame.begin(memory, 0, 1));
    TEST_ASSERT_FALSE(frame.begin(memory, 1, -1));
    TEST_ASSERT_FALSE(frame.ready());
    TEST_ASSERT_TRUE(frame.nextSlice(slice) == FrameBuffer::Next::Done);
}

void test_the_first_pass_sends_the_whole_screen() {
    Bench bench;
    bench.pass();
    bench.assertShown();
    TEST_ASSERT_EQUAL(kWidth * kHeight, bench.pixels);
    bench.pass();
    TEST_ASSERT_EQUAL(0, bench.windows);
}

void test_only_the_changed_pixels_are_sent() {
    Bench bench;
    bench.pass();
    bench.fill(40, 50, 10, 6, kWhite);
    bench.pass();
    bench.assertShown();
    TEST_ASSERT_EQUAL(1, bench.windows);
    TEST_ASSERT_EQUAL(60, bench.pixels);
}

// The pages clear their area and draw it again. What ends up the same must
// not reach the panel, neither as black nor as itself.
void test_clearing_and_drawing_the_same_sends_nothing() {
    Bench bench;
    bench.fill(10, 60, 200, 30, 0x18C3);
    bench.fill(20, 70, 50, 10, kWhite);
    bench.pass();
    bench.fill(0, 40, kWidth, 200, kBlack);
    bench.fill(10, 60, 200, 30, 0x18C3);
    bench.fill(20, 70, 50, 10, kWhite);
    bench.pass();
    TEST_ASSERT_EQUAL(0, bench.windows);
    bench.assertShown();
}

void test_far_apart_changes_are_sent_apart() {
    Bench bench;
    bench.pass();
    // Both dials of the control screen, side by side.
    bench.fill(10, 100, 20, 20, kWhite);
    bench.fill(280, 100, 20, 20, 0x07E0);
    bench.pass();
    bench.assertShown();
    TEST_ASSERT_EQUAL(800, bench.pixels);
    TEST_ASSERT_LESS_OR_EQUAL(40, bench.windows);
}

void test_near_changes_share_a_window() {
    Bench bench;
    bench.pass();
    bench.fill(100, 100, 4, 1, kWhite);
    bench.fill(110, 100, 4, 1, kWhite);
    bench.pass();
    bench.assertShown();
    TEST_ASSERT_EQUAL(1, bench.windows);
    TEST_ASSERT_EQUAL(14, bench.pixels);
}

void test_drawing_outside_the_screen_is_cut_off() {
    Bench bench;
    bench.pass();
    bench.fill(-5, -5, 10, 10, kWhite);
    bench.fill(315, 235, 50, 50, kWhite);
    bench.fill(400, 10, 5, 5, kWhite);
    bench.fill(10, 300, 5, 5, kWhite);
    bench.frame.pixel(-1, 0, kWhite);
    bench.frame.pixel(0, -1, kWhite);
    bench.frame.pixel(kWidth, 0, kWhite);
    bench.frame.pixel(0, kHeight, kWhite);
    bench.pass();
    bench.assertShown();
}

void test_negative_sizes_extend_the_other_way() {
    Bench bench;
    bench.pass();
    bench.frame.fill(50, 60, -4, -3, kWhite);
    bench.expectRect(47, 58, 4, 3, kWhite);
    bench.pass();
    bench.assertShown();
    bench.frame.fill(50, 60, 0, 5, kWhite);
    bench.pass();
    TEST_ASSERT_EQUAL(0, bench.windows);
}

void test_a_bitmap_is_cut_off_at_the_edges() {
    Bench bench;
    bench.pass();
    std::vector<uint16_t> image(12 * 8);
    for (size_t i = 0; i < image.size(); ++i) image[i] = 0x100 + i;
    const int places[][2] = {{100, 100}, {-3, -2}, {314, 236}, {400, 0}};
    for (const auto &place : places) {
        bench.frame.blit(place[0], place[1], image.data(), 12, 8);
        for (int row = 0; row < 8; ++row)
            for (int col = 0; col < 12; ++col)
                bench.expectRect(place[0] + col, place[1] + row, 1, 1,
                                 image[row * 12 + col]);
    }
    bench.pass();
    bench.assertShown();
}

// The sender gives the lock back while it sends, so a page may draw on the
// rows of the slice meanwhile. The slice stays what it was and the new
// drawing follows with the next pass.
void test_drawing_during_a_send_reaches_the_panel_next_time() {
    Bench bench;
    bench.pass();
    bench.fill(0, 0, 100, 10, kWhite);
    FrameBuffer::Slice slice;
    TEST_ASSERT_TRUE(bench.frame.nextSlice(slice) == FrameBuffer::Next::Send);
    bench.fill(0, 0, 50, 10, 0x001F);
    TEST_ASSERT_EQUAL_HEX16(kWhite, slice.pixels[0]);
    bench.apply(slice);
    TEST_ASSERT_EQUAL_HEX16(kWhite, bench.panel[0]);
    bench.pass();
    bench.pass();
    bench.assertShown();
}

void test_one_call_never_looks_at_more_than_its_share() {
    Bench bench;
    bench.pass();
    // Every row was drawn on, none is different.
    bench.fill(0, 0, kWidth, kHeight, kBlack);
    FrameBuffer::Slice slice;
    int calls = 0;
    while (bench.frame.nextSlice(slice) == FrameBuffer::Next::More) ++calls;
    TEST_ASSERT_EQUAL(kHeight / FrameBuffer::kRowsPerCall, calls);
    // And no slice is taller than that share.
    bench.fill(0, 0, kWidth, kHeight, kWhite);
    while (bench.frame.nextSlice(slice) == FrameBuffer::Next::Send) {
        TEST_ASSERT_LESS_OR_EQUAL(FrameBuffer::kRowsPerCall, slice.h);
    }
}

void test_a_lost_panel_is_drawn_again_in_full() {
    Bench bench;
    bench.fill(30, 30, 30, 30, kWhite);
    bench.pass();
    std::fill(bench.panel.begin(), bench.panel.end(), 0x5555);
    bench.frame.invalidate();
    bench.pass();
    bench.assertShown();
}

void test_what_the_caller_sent_is_not_sent_again() {
    Bench bench;
    // A boot picture that went straight to the panel.
    bench.fill(0, 0, kWidth, 100, 0x4208);
    bench.fill(10, 120, 20, 20, 0x4208);
    std::copy(bench.expected.begin(), bench.expected.end(),
              bench.panel.begin());
    bench.frame.assumeShown(0, 0, kWidth, 100);
    // Only part of these rows is known, so they are sent in full.
    bench.frame.assumeShown(10, 120, 20, 20);
    bench.pass();
    TEST_ASSERT_EQUAL(kWidth * (kHeight - 100), bench.pixels);
    bench.assertShown();
    bench.fill(10, 120, 20, 20, kWhite);
    bench.fill(200, 120, 20, 20, kWhite);
    bench.frame.assumeShown(-5, 110, 100, 500);
    bench.pass();
    TEST_ASSERT_EQUAL(400, bench.pixels);
}

void test_the_draw_count_follows_the_drawing() {
    Bench bench;
    const uint32_t before = bench.frame.drawCount();
    bench.frame.pixel(1, 1, kWhite);
    TEST_ASSERT_NOT_EQUAL(before, bench.frame.drawCount());
    const uint32_t after = bench.frame.drawCount();
    bench.frame.pixel(-1, 1, kWhite);
    bench.frame.fill(500, 0, 5, 5, kWhite);
    TEST_ASSERT_EQUAL(after, bench.frame.drawCount());
}

// Any mix of drawing and half finished passes ends with the panel showing
// the picture.
void test_random_drawing_always_arrives() {
    std::srand(20261221);
    auto pick = [](int from, int to) {
        return from + std::rand() % (to - from + 1);
    };
    Bench bench;
    for (int round = 0; round < 300; ++round) {
        for (int i = pick(1, 6); i > 0; --i) {
            const uint16_t color = pick(0, 3) * 0x1111;
            if (pick(0, 1) == 0) {
                bench.fill(pick(-20, 330), pick(-20, 250), pick(1, 120),
                           pick(1, 60), color);
            } else {
                const int x = pick(0, kWidth - 1), y = pick(0, kHeight - 1);
                bench.frame.pixel(x, y, color);
                bench.expectRect(x, y, 1, 1, color);
            }
        }
        FrameBuffer::Slice slice;
        for (int i = pick(0, 8); i > 0; --i) {
            if (bench.frame.nextSlice(slice) == FrameBuffer::Next::Send)
                bench.apply(slice);
        }
        if (round % 10 == 0) {
            bench.pass();
            bench.pass();
            bench.assertShown();
        }
    }
    bench.pass();
    bench.pass();
    bench.assertShown();
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_refuses_what_it_cannot_use);
    RUN_TEST(test_the_first_pass_sends_the_whole_screen);
    RUN_TEST(test_only_the_changed_pixels_are_sent);
    RUN_TEST(test_clearing_and_drawing_the_same_sends_nothing);
    RUN_TEST(test_far_apart_changes_are_sent_apart);
    RUN_TEST(test_near_changes_share_a_window);
    RUN_TEST(test_drawing_outside_the_screen_is_cut_off);
    RUN_TEST(test_negative_sizes_extend_the_other_way);
    RUN_TEST(test_a_bitmap_is_cut_off_at_the_edges);
    RUN_TEST(test_drawing_during_a_send_reaches_the_panel_next_time);
    RUN_TEST(test_one_call_never_looks_at_more_than_its_share);
    RUN_TEST(test_a_lost_panel_is_drawn_again_in_full);
    RUN_TEST(test_what_the_caller_sent_is_not_sent_again);
    RUN_TEST(test_the_draw_count_follows_the_drawing);
    RUN_TEST(test_random_drawing_always_arrives);
    return UNITY_END();
}

#include <unity.h>

#include <cstring>
#include <initializer_list>

#include "../../src/constants/strings.h"
#include "../../src/ui/countdownFrame.h"
#include "../../src/ui/timeLine.h"

// The countdown task works out the time line ten times a second and used to
// send it to the display every time: 15,360 pixels, one at a time, for a line
// that changes once a second at most. It writes the band again only when it
// reads differently from the band on the screen (ui/countdownFrame.h).

using countdownFrame::Band;
using countdownFrame::Layout;

void setUp() {}
void tearDown() {}

namespace {

Band band(Layout layout, const char *line, const char *reason = "") {
    Band made;
    made.write(layout, line, reason);
    return made;
}

void test_the_same_line_is_not_written_twice() {
    TEST_ASSERT_TRUE(band(Layout::TIME, "9:59") == band(Layout::TIME, "9:59"));
    TEST_ASSERT_FALSE(band(Layout::TIME, "9:59") != band(Layout::TIME, "9:59"));
    TEST_ASSERT_TRUE(band(Layout::HELD_TIME, "9:59", "Hygiene opening") ==
                     band(Layout::HELD_TIME, "9:59", "Hygiene opening"));
}

void test_the_next_second_is_written() {
    TEST_ASSERT_TRUE(band(Layout::TIME, "9:59") != band(Layout::TIME, "9:58"));
}

void test_the_same_words_in_another_layout_are_written() {
    // A freeze that lands on a running countdown keeps the time and moves it.
    TEST_ASSERT_TRUE(band(Layout::TIME, "9:59") !=
                     band(Layout::HELD_TIME, "9:59"));
    TEST_ASSERT_TRUE(band(Layout::TIME, "9:59") !=
                     band(Layout::LONG_TIME, "9:59"));
    TEST_ASSERT_TRUE(band(Layout::NOTICE, "Connect Wi-Fi") !=
                     band(Layout::LOCKOUT_NOTICE, "Connect Wi-Fi"));
}

void test_a_new_reason_is_written() {
    TEST_ASSERT_TRUE(band(Layout::HELD_TIME, "9:59", "Time paused") !=
                     band(Layout::HELD_TIME, "9:59", "Pillory"));
}

void test_what_was_written_before_does_not_linger() {
    Band reused = band(Layout::HELD_TIME, "9:59", "Pillory");
    reused.write(Layout::TIME, "9:59");
    TEST_ASSERT_TRUE(reused == band(Layout::TIME, "9:59"));
}

void test_long_text_is_cut_not_overrun() {
    char text[200];
    memset(text, 'a', sizeof(text));
    text[sizeof(text) - 1] = '\0';
    const Band cut = band(Layout::HELD_TIME, text, text);
    TEST_ASSERT_EQUAL_UINT32(sizeof(cut.line) - 1, strlen(cut.line));
    TEST_ASSERT_EQUAL_UINT32(sizeof(cut.reason) - 1, strlen(cut.reason));
}

void test_which_page_a_band_belongs_to() {
    TEST_ASSERT_TRUE(band(Layout::HELD_TIME, "").held());
    TEST_ASSERT_TRUE(band(Layout::HELD_TEXT, "").held());
    TEST_ASSERT_TRUE(band(Layout::LOCKOUT_TIME, "").lockout());
    TEST_ASSERT_TRUE(band(Layout::LOCKOUT_NOTICE, "").lockout());
    for (Layout layout : {Layout::TIME, Layout::LONG_TIME, Layout::NOTICE}) {
        TEST_ASSERT_FALSE(band(layout, "").held());
        TEST_ASSERT_FALSE(band(layout, "").lockout());
        TEST_ASSERT_FALSE(band(layout, "").twoLines());
    }
}

// The time of an owner's session after a lost clock stands where it always
// does on the locked page, with a sentence under it.
void test_a_sentence_under_the_time_does_not_make_it_a_held_page() {
    const Band noted = band(Layout::NOTED_TIME, "6d 23:59:59",
                            timeLine::clockLostText(false));
    TEST_ASSERT_TRUE(noted.twoLines());
    TEST_ASSERT_FALSE(noted.held());
    TEST_ASSERT_FALSE(noted.lockout());
    // Nothing of it is cut off, and it changes once Wi-Fi is there.
    for (bool wifiUp : {false, true}) {
        const char *sentence = timeLine::clockLostText(wifiUp);
        TEST_ASSERT_EQUAL_STRING(
            sentence, band(Layout::NOTED_TIME, "1:00", sentence).reason);
    }
    TEST_ASSERT_TRUE(noted != band(Layout::NOTED_TIME, "6d 23:59:59",
                                   timeLine::clockLostText(true)));
    for (Layout layout : {Layout::HELD_TIME, Layout::HELD_TEXT})
        TEST_ASSERT_TRUE(band(layout, "").twoLines());
}

}  // namespace

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_the_same_line_is_not_written_twice);
    RUN_TEST(test_the_next_second_is_written);
    RUN_TEST(test_the_same_words_in_another_layout_are_written);
    RUN_TEST(test_a_new_reason_is_written);
    RUN_TEST(test_what_was_written_before_does_not_linger);
    RUN_TEST(test_long_text_is_cut_not_overrun);
    RUN_TEST(test_which_page_a_band_belongs_to);
    RUN_TEST(test_a_sentence_under_the_time_does_not_make_it_a_held_page);
    return UNITY_END();
}

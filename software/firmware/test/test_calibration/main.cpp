#include <unity.h>

#include <initializer_list>

#include "../../src/constants/Pins.cpp"
#include "../../src/utils/calibration.h"

void setUp() { Pins::setButtonSwapped(false); }
void tearDown() {}

// The paddle did what it was told: the direction the box ran with is right.
void test_a_direction_that_works_is_kept() {
    for (const bool inverted : {false, true}) {
        const auto result = calibration::judgeMotor(inverted, true, true);
        TEST_ASSERT_TRUE(result.calibrated);
        TEST_ASSERT_EQUAL(inverted, result.inverted);
    }
}

// It opened when told to close and closed when told to open.
void test_a_direction_that_is_the_wrong_way_round_is_turned() {
    for (const bool inverted : {false, true}) {
        const auto result = calibration::judgeMotor(inverted, false, false);
        TEST_ASSERT_TRUE(result.calibrated);
        TEST_ASSERT_EQUAL(!inverted, result.inverted);
    }
}

// A paddle that stayed closed, or stayed open, says nothing about the
// direction. The box keeps the one it had and is not calibrated.
void test_a_paddle_that_does_not_move_changes_nothing() {
    for (const bool inverted : {false, true}) {
        for (const bool closed : {false, true}) {
            const auto result =
                calibration::judgeMotor(inverted, closed, !closed);
            TEST_ASSERT_FALSE(result.calibrated);
            TEST_ASSERT_EQUAL(inverted, result.inverted);
        }
    }
}

void test_a_press_on_the_buttons_pin_keeps_the_two_pins() {
    TEST_ASSERT_FALSE(calibration::judgeButton(false, false));
    TEST_ASSERT_TRUE(calibration::judgeButton(true, false));
}

void test_a_press_on_the_motors_pin_changes_the_two_pins_over() {
    TEST_ASSERT_TRUE(calibration::judgeButton(false, true));
    TEST_ASSERT_FALSE(calibration::judgeButton(true, true));
}

// Both ways: before, a box could only be changed over once per start.
void test_the_two_pins_can_be_changed_over_and_back() {
    TEST_ASSERT_EQUAL(12, Pins::Buttons::buttonEnter);
    TEST_ASSERT_EQUAL(46, Pins::MOTOR::A);
    TEST_ASSERT_FALSE(Pins::isButtonSwapped());

    Pins::setButtonSwapped(true);
    TEST_ASSERT_EQUAL(46, Pins::Buttons::buttonEnter);
    TEST_ASSERT_EQUAL(12, Pins::MOTOR::A);
    TEST_ASSERT_TRUE(Pins::isButtonSwapped());

    Pins::setButtonSwapped(false);
    TEST_ASSERT_EQUAL(12, Pins::Buttons::buttonEnter);
    TEST_ASSERT_EQUAL(46, Pins::MOTOR::A);
    TEST_ASSERT_FALSE(Pins::isButtonSwapped());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_a_direction_that_works_is_kept);
    RUN_TEST(test_a_direction_that_is_the_wrong_way_round_is_turned);
    RUN_TEST(test_a_paddle_that_does_not_move_changes_nothing);
    RUN_TEST(test_a_press_on_the_buttons_pin_keeps_the_two_pins);
    RUN_TEST(test_a_press_on_the_motors_pin_changes_the_two_pins_over);
    RUN_TEST(test_the_two_pins_can_be_changed_over_and_back);
    return UNITY_END();
}

#include <Arduino.h>
#include <unity.h>

#include <cstdint>
#include <cstdio>

#include "../../src/utils/timerDial.h"
#include "../../src/utils/timerDialLabel.h"

// What each position of the Lock Timer dial stands for. The page opened at
// "1 minute", and one step down read "119 seconds".

using lockbox::security::durationMilliseconds;
using lockbox::security::DurationUnit;

void setUp() {}
void tearDown() {}

namespace {

uint64_t milliseconds(int position) {
    const timerDial::Step step = timerDial::at(position);
    uint64_t result = 0;
    TEST_ASSERT_TRUE(durationMilliseconds(step.count, step.unit, result));
    return result;
}

void expectLabel(const char *expected, int position) {
    const timerDial::Step step = timerDial::at(position);
    char label[24];
    timerDial::formatLabel(label, sizeof(label), step.count, step.unit);
    TEST_ASSERT_EQUAL_STRING(expected, label);
}

}  // namespace

void test_every_step_up_is_a_longer_time(void) {
    for (int position = 1; position < timerDial::kPositions; position++) {
        char message[48];
        snprintf(message, sizeof(message), "position %d", position);
        TEST_ASSERT_TRUE_MESSAGE(
            milliseconds(position) > milliseconds(position - 1), message);
    }
}

void test_the_page_opens_at_one_minute(void) {
    expectLabel("1 minute", timerDial::kOpensAt);
    expectLabel("59 seconds", timerDial::kOpensAt - 1);
    expectLabel("2 minutes", timerDial::kOpensAt + 1);
}

void test_the_units_follow_each_other(void) {
    int position = 0;
    expectLabel("30 seconds", position);
    position += 30;
    expectLabel("1 minute", position);
    position += 118;
    expectLabel("119 minutes", position);
    expectLabel("2 hours", ++position);
    position += 21;
    expectLabel("23 hours", position);
    expectLabel("1 day", ++position);
    position += 26;
    expectLabel("27 days", position);
    expectLabel("4 weeks", ++position);
    position += 3;
    expectLabel("7 weeks", position);
    expectLabel("2 months", ++position);
    position += 9;
    expectLabel("11 months", position);
    expectLabel("1 year", ++position);
    position += 999;
    expectLabel("1000 years", position);
    TEST_ASSERT_EQUAL_INT(timerDial::kLastPosition, position);
}

void test_the_dial_stops_at_both_ends(void) {
    expectLabel("30 seconds", -1);
    expectLabel("30 seconds", -1000);
    expectLabel("1000 years", timerDial::kPositions);
    expectLabel("1000 years", timerDial::kPositions + 1000);
}

// The arc fills from its first line in every unit, and never runs past its end.
void test_the_arc_starts_again_in_every_unit(void) {
    DurationUnit unit = timerDial::at(0).unit;
    int index = 0;
    for (int position = 0; position < timerDial::kPositions; position++) {
        const timerDial::Step step = timerDial::at(position);
        if (step.unit != unit) {
            unit = step.unit;
            index = 0;
        }
        TEST_ASSERT_EQUAL_INT(index, step.index);
        TEST_ASSERT_TRUE(step.index < step.steps);
        index++;
    }
}

int main(int argc, char **argv) {
    UNITY_BEGIN();
    RUN_TEST(test_every_step_up_is_a_longer_time);
    RUN_TEST(test_the_page_opens_at_one_minute);
    RUN_TEST(test_the_units_follow_each_other);
    RUN_TEST(test_the_dial_stops_at_both_ends);
    RUN_TEST(test_the_arc_starts_again_in_every_unit);
    return UNITY_END();
}

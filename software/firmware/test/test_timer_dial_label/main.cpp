#include <Arduino.h>
#include <unity.h>

#include <cstring>

#include "../../src/utils/timerDialLabel.h"

// rad-app#3397: the Lock Timer dial opened at "1 minutes", and every unit read
// the same way for a count of one ("1 days", "1 years"). The Settings item
// said "WiFi" where every other screen says "Wi-Fi", and "You're up to date!"
// was missing a "to".

using lockbox::security::DurationUnit;

void setUp() {}
void tearDown() {}

namespace {

void expectLabel(const char *expected, int count, DurationUnit unit) {
    char label[24];
    timerDial::formatLabel(label, sizeof(label), count, unit);
    TEST_ASSERT_EQUAL_STRING(expected, label);
}

}  // namespace

void test_a_count_of_one_is_singular(void) {
    expectLabel("1 second", 1, DurationUnit::Seconds);
    expectLabel("1 minute", 1, DurationUnit::Minutes);
    expectLabel("1 hour", 1, DurationUnit::Hours);
    expectLabel("1 day", 1, DurationUnit::Days);
    expectLabel("1 week", 1, DurationUnit::Weeks);
    expectLabel("1 month", 1, DurationUnit::Months);
    expectLabel("1 year", 1, DurationUnit::Years);
}

void test_other_counts_are_plural(void) {
    expectLabel("0 seconds", 0, DurationUnit::Seconds);
    expectLabel("119 seconds", 119, DurationUnit::Seconds);
    expectLabel("2 minutes", 2, DurationUnit::Minutes);
    expectLabel("10 minutes", 10, DurationUnit::Minutes);
    expectLabel("23 hours", 23, DurationUnit::Hours);
    expectLabel("11 days", 11, DurationUnit::Days);
    expectLabel("21 days", 21, DurationUnit::Days);
    expectLabel("4 weeks", 4, DurationUnit::Weeks);
    expectLabel("11 months", 11, DurationUnit::Months);
    expectLabel("1000 years", 1000, DurationUnit::Years);
}

void test_settings_item_says_wi_fi(void) {
    TEST_ASSERT_EQUAL_STRING("Wi-Fi Settings", Str::Menu::WIFI_SETTINGS);
}

void test_up_to_date_page_reads_scan_the_qr_code_to_see(void) {
    TEST_ASSERT_NOT_NULL(strstr(Str::Screen::NO_UPDATE_DESC,
                                "scan the QR code to see our update log"));
}

int main(int argc, char **argv) {
    UNITY_BEGIN();
    RUN_TEST(test_a_count_of_one_is_singular);
    RUN_TEST(test_other_counts_are_plural);
    RUN_TEST(test_settings_item_says_wi_fi);
    RUN_TEST(test_up_to_date_page_reads_scan_the_qr_code_to_see);
    return UNITY_END();
}

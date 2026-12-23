#include <unity.h>

#include <initializer_list>

#include "esp_sleep.h"
#include "sleep_fakes.h"
#include "../../src/services/sleep.h"
#include "../../src/services/lastInteraction.h"
#include "../../src/constants/Pins.h"
#include "../../src/utils/idleTarget.h"
#include "../../src/utils/timerSleep.h"

void test_power_blocks_sleep_before_disconnect_or_panel_shutdown() {
    sleepFake.power = true;
    bool disconnected = false;
    enterSleep(0, [&]() { disconnected = true; });
    TEST_ASSERT_FALSE(disconnected);
    TEST_ASSERT_EQUAL(0, sleepFake.deepSleeps);
    TEST_ASSERT_TRUE(sleepFake.panelCommands.empty());
    TEST_ASSERT_EQUAL(IdleState::PSEUDO_SLEEP, idleState);
    TEST_ASSERT_EQUAL(IdleState::PSEUDO_SLEEP,
                      idleTargetFromDelta(millis() - lastInteraction, true));
}

void test_usb_host_blocks_sleep_even_without_power_sense() {
    sleepFake.usb = true;
    enterSleep(60000);
    TEST_ASSERT_EQUAL(0, sleepFake.deepSleeps);
    TEST_ASSERT_EQUAL(IdleState::PSEUDO_SLEEP, idleState);
}

void test_battery_sleep_preserves_button_timer_and_adds_power_wake() {
    Pins::Buttons::buttonEnter = 12;
    enterSleep(45000);
    TEST_ASSERT_EQUAL(1, sleepFake.deepSleeps);
    TEST_ASSERT_EQUAL(12, sleepFake.button);
    TEST_ASSERT_EQUAL(0, sleepFake.buttonLevel);
    TEST_ASSERT_EQUAL_UINT64(1ULL << Pins::Power::usbDetect, sleepFake.powerMask);
    TEST_ASSERT_EQUAL_UINT64(45000000, sleepFake.timerUs);
}

void test_inverted_buttons_keep_back_button_wake() {
    Pins::Buttons::buttonEnter = 46;
    enterSleep(0);
    TEST_ASSERT_EQUAL(Pins::Buttons::buttonBack, sleepFake.button);
    TEST_ASSERT_EQUAL(1, sleepFake.deepSleeps);
    Pins::Buttons::buttonEnter = 12;
}

void test_near_expiry_and_failed_wake_configuration_stay_awake() {
    enterSleep(1);
    TEST_ASSERT_EQUAL(0, sleepFake.deepSleeps);
    TEST_ASSERT_EQUAL(IdleState::PSEUDO_SLEEP, idleState);
    sleepFake.wakeError = true;
    enterSleep(0);
    TEST_ASSERT_EQUAL(0, sleepFake.deepSleeps);
    TEST_ASSERT_TRUE(sleepFake.panelCommands.empty());
}

void test_power_arriving_during_preparation_cancels_sleep() {
    enterSleep(0, []() { sleepFake.power = true; });
    TEST_ASSERT_EQUAL(0, sleepFake.deepSleeps);
    TEST_ASSERT_TRUE(sleepFake.panelCommands.empty());
}

// Sleep in the menu of a box that is switched to Bluetooth only. The page
// after the menu lights the screen, so the dark is only asked for here.
void test_a_box_that_stays_within_reach_only_goes_dark() {
    sleepFake.staysWithinReach = true;
    idleState = IdleState::NOT_IDLE;
    bool disconnected = false;
    enterSleep(0, [&]() { disconnected = true; });
    TEST_ASSERT_EQUAL(1, sleepFake.darkAskedFor);
    TEST_ASSERT_FALSE(disconnected);
    TEST_ASSERT_EQUAL(0, sleepFake.deepSleeps);
    TEST_ASSERT_EQUAL(-1, sleepFake.button);
    TEST_ASSERT_TRUE(sleepFake.panelCommands.empty());
    TEST_ASSERT_EQUAL(IdleState::NOT_IDLE, idleState);
}

void test_whatever_lights_the_screen_ends_a_doze() {
    idleState = IdleState::PSEUDO_SLEEP;
    setNotIdle("test");
    TEST_ASSERT_EQUAL(1, sleepFake.wakes);
}

void test_serial_rx_wakes_every_software_sleep_state() {
    initSerialWake();
    for (const auto state : {IdleState::IDLE, IdleState::PSEUDO_SLEEP, IdleState::SLEEP}) {
        idleState = state;
        _mock_millis += 100;
        Serial.handler(nullptr, nullptr, ARDUINO_HW_CDC_RX_EVENT, nullptr);
        TEST_ASSERT_EQUAL(IdleState::NOT_IDLE, idleState);
        TEST_ASSERT_EQUAL_UINT32(millis(), lastInteraction);
    }
}

void test_serial_reset_wakes_but_log_transmission_does_not() {
    initSerialWake();
    idleState = IdleState::PSEUDO_SLEEP;
    Serial.handler(nullptr, nullptr, ARDUINO_HW_CDC_TX_EVENT, nullptr);
    TEST_ASSERT_EQUAL(IdleState::PSEUDO_SLEEP, idleState);
    Serial.handler(nullptr, nullptr, ARDUINO_HW_CDC_BUS_RESET_EVENT, nullptr);
    TEST_ASSERT_EQUAL(IdleState::NOT_IDLE, idleState);
}

void test_late_serial_wake_restores_panel_and_peripherals() {
    initSerialWake();
    sleepFake.duringPanelSleep = []() {
        ++_mock_millis;
        Serial.handler(nullptr, nullptr, ARDUINO_HW_CDC_RX_EVENT, nullptr);
    };
    enterSleep(0);
    TEST_ASSERT_EQUAL(0, sleepFake.deepSleeps);
    TEST_ASSERT_EQUAL(0, sleepFake.resetLow);
    TEST_ASSERT_EQUAL(ST77XX_SLPOUT, sleepFake.panelCommands.back());
    TEST_ASSERT_FALSE(sleepFake.inaAsleep);
    TEST_ASSERT_EQUAL(255, sleepFake.brightness);
    TEST_ASSERT_EQUAL(IdleState::NOT_IDLE, idleState);
}

// --- A box that writes down how much time is left ---------------------------

namespace {

constexpr uint64_t kHourMs = 3600000;
constexpr uint64_t kNoteUs = kNoteWakeMs * 1000;

// The box sleeps with a week to go, and something wakes it.
void sleepsForAWeekAndWakes(int cause) {
    sleepFake.keepsTime = true;
    enterSleep(7 * 24 * kHourMs);
    TEST_ASSERT_EQUAL(1, sleepFake.deepSleeps);
    TEST_ASSERT_EQUAL_UINT64(kNoteUs, sleepFake.timerUs);
    sleepFake = {};
    sleepFake.keepsTime = true;
    sleepFake.savedDelayMs = 7 * 24 * kHourMs - kNoteWakeMs;
    sleepFake.wakeCause = cause;
}

}  // namespace

void test_the_time_left_is_written_down_before_the_box_sleeps() {
    sleepFake.keepsTime = true;
    int notesBefore = 0;
    enterSleep(kHourMs, [&]() { notesBefore = sleepFake.notes; });
    TEST_ASSERT_EQUAL(1, notesBefore);
    TEST_ASSERT_EQUAL(1, sleepFake.deepSleeps);
    TEST_ASSERT_EQUAL_UINT64(kHourMs * 1000, sleepFake.timerUs);
}

void test_a_note_that_fails_keeps_the_box_up_for_another_round() {
    sleepFake.keepsTime = true;
    sleepFake.noteFails = true;
    bool disconnected = false;
    enterSleep(kHourMs, [&]() { disconnected = true; });
    TEST_ASSERT_FALSE(disconnected);
    TEST_ASSERT_EQUAL(0, sleepFake.deepSleeps);
    TEST_ASSERT_TRUE(sleepFake.panelCommands.empty());
    TEST_ASSERT_EQUAL(IdleState::PSEUDO_SLEEP, idleState);
}

// Woken for the note alone the box writes it and sleeps on: screen, motor and
// sensors stay as they were. A press and the cable still wake it.
void test_a_wake_for_the_note_sleeps_on_in_the_dark() {
    sleepsForAWeekAndWakes(ESP_SLEEP_WAKEUP_TIMER);
    sleepOnAfterNote();
    TEST_ASSERT_EQUAL(1, sleepFake.notes);
    TEST_ASSERT_EQUAL(1, sleepFake.deepSleeps);
    TEST_ASSERT_EQUAL_UINT64(kNoteUs, sleepFake.timerUs);
    TEST_ASSERT_EQUAL(12, sleepFake.button);
    TEST_ASSERT_EQUAL(0, sleepFake.buttonLevel);
    TEST_ASSERT_EQUAL_UINT64(1ULL << Pins::Power::usbDetect, sleepFake.powerMask);
    TEST_ASSERT_TRUE(sleepFake.panelCommands.empty());
    TEST_ASSERT_EQUAL(255, sleepFake.brightness);
    TEST_ASSERT_EQUAL(0, sleepFake.resetLow);

    // So it goes on, and the last stretch ends at the deadline: a start like
    // any other.
    sleepFake.savedDelayMs = kHourMs;
    sleepOnAfterNote();
    TEST_ASSERT_EQUAL(2, sleepFake.deepSleeps);
    TEST_ASSERT_EQUAL_UINT64(kHourMs * 1000, sleepFake.timerUs);
    sleepOnAfterNote();
    TEST_ASSERT_EQUAL(2, sleepFake.deepSleeps);
    TEST_ASSERT_EQUAL(2, sleepFake.notes);
}

void test_the_button_that_woke_the_box_before_still_does() {
    Pins::Buttons::buttonEnter = 46;
    sleepsForAWeekAndWakes(ESP_SLEEP_WAKEUP_TIMER);
    // Which button that is comes from the settings, later in the start.
    Pins::Buttons::buttonEnter = 12;
    sleepOnAfterNote();
    TEST_ASSERT_EQUAL(1, sleepFake.deepSleeps);
    TEST_ASSERT_EQUAL(Pins::Buttons::buttonBack, sleepFake.button);
    sleepFake.wakeCause = 0;
    sleepOnAfterNote();
}

void test_a_press_the_cable_or_a_restart_starts_the_box() {
    for (int cause : {ESP_SLEEP_WAKEUP_EXT0, ESP_SLEEP_WAKEUP_EXT1, 0}) {
        sleepFake = {};
        sleepsForAWeekAndWakes(cause);
        sleepOnAfterNote();
        TEST_ASSERT_EQUAL(0, sleepFake.deepSleeps);
        // Nor is the next wake by the timer taken for one of these.
        sleepFake.wakeCause = ESP_SLEEP_WAKEUP_TIMER;
        sleepOnAfterNote();
        TEST_ASSERT_EQUAL(0, sleepFake.deepSleeps);
    }
}

void test_a_note_or_a_wake_that_fails_starts_the_box() {
    sleepsForAWeekAndWakes(ESP_SLEEP_WAKEUP_TIMER);
    sleepFake.noteFails = true;
    sleepOnAfterNote();
    TEST_ASSERT_EQUAL(0, sleepFake.deepSleeps);

    sleepFake = {};
    sleepsForAWeekAndWakes(ESP_SLEEP_WAKEUP_TIMER);
    sleepFake.wakeError = true;
    sleepOnAfterNote();
    TEST_ASSERT_EQUAL(0, sleepFake.deepSleeps);

    // The settings say that the box has to be up now.
    sleepFake = {};
    sleepsForAWeekAndWakes(ESP_SLEEP_WAKEUP_TIMER);
    sleepFake.savedDelayMs = 1;
    sleepOnAfterNote();
    TEST_ASSERT_EQUAL(0, sleepFake.deepSleeps);
}

// A timer the wearer started and the day after an emergency unlock are
// written down in every build, with an owner's session or without one.
void test_a_local_end_is_written_down_as_well() {
    sleepFake.keepsEnd = true;
    enterSleep(7 * 24 * kHourMs);
    TEST_ASSERT_EQUAL(1, sleepFake.endNotes);
    TEST_ASSERT_EQUAL(1, sleepFake.deepSleeps);
    TEST_ASSERT_EQUAL_UINT64(kNoteUs, sleepFake.timerUs);

    sleepFake = {};
    sleepFake.keepsEnd = true;
    sleepFake.savedDelayMs = kHourMs;
    sleepFake.wakeCause = ESP_SLEEP_WAKEUP_TIMER;
    sleepOnAfterNote();
    TEST_ASSERT_EQUAL(1, sleepFake.endNotes);
    TEST_ASSERT_EQUAL(1, sleepFake.deepSleeps);
    TEST_ASSERT_EQUAL_UINT64(kHourMs * 1000, sleepFake.timerUs);
}

// The one that fails keeps the box up, and the other is written all the same.
void test_one_note_does_not_wait_for_the_other() {
    for (const bool ownersFails : {true, false}) {
        sleepFake = {};
        sleepFake.keepsTime = sleepFake.keepsEnd = true;
        sleepFake.noteFails = ownersFails;
        sleepFake.endNoteFails = !ownersFails;
        enterSleep(kHourMs);
        TEST_ASSERT_EQUAL(1, sleepFake.notes);
        TEST_ASSERT_EQUAL(1, sleepFake.endNotes);
        TEST_ASSERT_EQUAL(0, sleepFake.deepSleeps);
    }
}

void test_a_box_without_a_time_to_keep_sleeps_in_one_go() {
    enterSleep(7 * 24 * kHourMs);
    TEST_ASSERT_EQUAL(1, sleepFake.deepSleeps);
    TEST_ASSERT_EQUAL_UINT64(7 * 24 * kHourMs * 1000, sleepFake.timerUs);
    sleepFake = {};
    sleepFake.wakeCause = ESP_SLEEP_WAKEUP_TIMER;
    sleepOnAfterNote();
    TEST_ASSERT_EQUAL(0, sleepFake.deepSleeps);
    TEST_ASSERT_EQUAL(0, sleepFake.notes);
    TEST_ASSERT_EQUAL(0, sleepFake.endNotes);
}

void runSleepTests() {
    RUN_TEST(test_power_blocks_sleep_before_disconnect_or_panel_shutdown);
    RUN_TEST(test_usb_host_blocks_sleep_even_without_power_sense);
    RUN_TEST(test_battery_sleep_preserves_button_timer_and_adds_power_wake);
    RUN_TEST(test_inverted_buttons_keep_back_button_wake);
    RUN_TEST(test_near_expiry_and_failed_wake_configuration_stay_awake);
    RUN_TEST(test_power_arriving_during_preparation_cancels_sleep);
    RUN_TEST(test_a_box_that_stays_within_reach_only_goes_dark);
    RUN_TEST(test_whatever_lights_the_screen_ends_a_doze);
    RUN_TEST(test_serial_rx_wakes_every_software_sleep_state);
    RUN_TEST(test_serial_reset_wakes_but_log_transmission_does_not);
    RUN_TEST(test_late_serial_wake_restores_panel_and_peripherals);
    RUN_TEST(test_the_time_left_is_written_down_before_the_box_sleeps);
    RUN_TEST(test_a_note_that_fails_keeps_the_box_up_for_another_round);
    RUN_TEST(test_a_wake_for_the_note_sleeps_on_in_the_dark);
    RUN_TEST(test_the_button_that_woke_the_box_before_still_does);
    RUN_TEST(test_a_press_the_cable_or_a_restart_starts_the_box);
    RUN_TEST(test_a_note_or_a_wake_that_fails_starts_the_box);
    RUN_TEST(test_a_local_end_is_written_down_as_well);
    RUN_TEST(test_one_note_does_not_wait_for_the_other);
    RUN_TEST(test_a_box_without_a_time_to_keep_sleeps_in_one_go);
}

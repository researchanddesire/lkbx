#include "unity.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <limits>
#include <string>
#include <thread>

#include "LegacyBleInput.h"
#include "LockboxDuration.h"
#include "../../src/utils/RecusiveMutex.h"

using namespace lockbox::security;

void setUp() {}
void tearDown() { freertos_mock::failAllocation = false; }

static std::string command(unsigned int operation, uint64_t end, uint64_t now) {
    return std::to_string(operation) + ";" + std::to_string(end) + ";" + std::to_string(now);
}

// The legacy characteristic used to take lock (1), unlock (0) and timed lock
// (2) with a clock value. Those writes are refused now, well-formed or not.
void test_retired_legacy_lock_operations_are_refused() {
    for (unsigned int op = 0; op <= 3; ++op) {
        TEST_ASSERT_FALSE(validLegacyMessage(command(op, 1800000060000ULL, 1800000000000ULL)));
        TEST_ASSERT_FALSE(validLegacyMessage(command(op, 0, 1800000000000ULL)));
    }
    const char* refused[] = {
        "0;0;1800000000000", "1;0;1800000000000", "0;1700000000000;1800000000000",
        "2;1800000060000;1800000000000", "", "0", "0;", ";0;1800000000000", "0;0",
        "0;;1800000000000", "0;0;", "3;0;1800000000000", "9;0;1800000000000x\t",
        "00;0;1800000000000", "-1;0;1800000000000", "x;0;1800000000000",
        "0;0;1800000000000;", "8;ssid;aaaaaaaa", " 9;ssid;aaaaaaaa"
    };
    for (const char* value : refused) {
        TEST_ASSERT_FALSE_MESSAGE(validLegacyMessage(value), value);
        char buffer[128]{};
        const size_t length = strlen(value);
        memcpy(buffer, value, length + 1);
        std::string_view parsed = "unchanged";
        TEST_ASSERT_FALSE_MESSAGE(legacyQueuePayload(buffer, sizeof(buffer), length, parsed), value);
        TEST_ASSERT_TRUE(parsed == "unchanged");
    }
}

void test_wifi_setup_is_the_one_legacy_write() {
    TEST_ASSERT_TRUE(validLegacyMessage("9;ssid;" + std::string(8, 'a')));
    TEST_ASSERT_TRUE(validLegacyMessage("9;open-network;"));
    // A Wi-Fi write shaped like a retired lock command is still only Wi-Fi.
    WiFiCredentials parsed;
    TEST_ASSERT_TRUE(parseWifiCredentials("9;0;1800000000000", parsed));
    TEST_ASSERT_EQUAL_STRING_LEN("0", parsed.ssid.data(), parsed.ssid.size());
}

void test_wifi_values_are_preserved_exactly() {
    WiFiCredentials parsed;
    const std::string value = "9; test network ; " + std::string(8, 'a') + "; ";
    TEST_ASSERT_TRUE(parseWifiCredentials(value, parsed));
    TEST_ASSERT_EQUAL_STRING_LEN(" test network ", parsed.ssid.data(), parsed.ssid.size());
    const std::string expected = " " + std::string(8, 'a') + "; ";
    TEST_ASSERT_EQUAL_UINT(expected.size(), parsed.password.size());
    TEST_ASSERT_EQUAL_MEMORY(expected.data(), parsed.password.data(), expected.size());
    TEST_ASSERT_TRUE(parseWifiCredentials("9;open-network;", parsed));
    TEST_ASSERT_TRUE(parsed.password.empty());
}

void test_wifi_length_and_format_boundaries() {
    WiFiCredentials parsed;
    const std::string ssid(32, 's');
    for (const size_t length : {8U, 63U, 64U}) {
        const std::string value = "9;" + ssid + ";" + std::string(length, 'a');
        TEST_ASSERT_TRUE(parseWifiCredentials(value, parsed));
        TEST_ASSERT_EQUAL_UINT(32, parsed.ssid.size());
        TEST_ASSERT_EQUAL_UINT(length, parsed.password.size());
    }
    const std::string invalid[] = {
        "9", "9;", "9;;", "9;ssid", "99;ssid;" + std::string(8, 'a'),
        "0;ssid;" + std::string(8, 'a'), "9;" + std::string(33, 's') + ";",
        "9;ssid;" + std::string(7, 'a'), "9;ssid;" + std::string(65, 'a'),
        "9;ssid;" + std::string(64, 'z'), "9;ssid;\t" + std::string(8, 'a')
    };
    for (const auto& value : invalid) {
        parsed = {"unchanged", "unchanged"};
        TEST_ASSERT_FALSE(parseWifiCredentials(value, parsed));
        TEST_ASSERT_TRUE(parsed.ssid == "unchanged");
        TEST_ASSERT_TRUE(parsed.password == "unchanged");
    }
}

void test_queue_and_embedded_nul_rejected_without_truncation() {
    char buffer[128]{};
    const std::string valid = "9;ssid;" + std::string(8, 'a');
    memcpy(buffer, valid.c_str(), valid.size() + 1);
    std::string_view parsed;
    TEST_ASSERT_TRUE(legacyQueuePayload(buffer, sizeof(buffer), valid.size(), parsed));
    TEST_ASSERT_FALSE(legacyQueuePayload(buffer, sizeof(buffer), 128, parsed));
    TEST_ASSERT_FALSE(legacyQueuePayload(buffer, sizeof(buffer), SIZE_MAX, parsed));
    TEST_ASSERT_FALSE(legacyQueuePayload(nullptr, 128, valid.size(), parsed));
    TEST_ASSERT_FALSE(legacyQueuePayload(buffer, 0, 0, parsed));
    TEST_ASSERT_FALSE(legacyQueuePayload(buffer, sizeof(buffer), valid.size() - 1, parsed));
    buffer[valid.size()] = 'x';
    TEST_ASSERT_FALSE(legacyQueuePayload(buffer, sizeof(buffer), valid.size(), parsed));
    buffer[valid.size()] = '\0';
    buffer[3] = '\0';
    TEST_ASSERT_FALSE(legacyQueuePayload(buffer, sizeof(buffer), valid.size(), parsed));
    TEST_ASSERT_FALSE(validLegacyMessage(std::string(128, 'x')));
    const std::string embedded = valid + '\0' + "ignored";
    TEST_ASSERT_FALSE(validLegacyMessage(embedded));
    strcpy(buffer, "0");
    TEST_ASSERT_FALSE(legacyQueuePayload(buffer, sizeof(buffer), 1, parsed));
}

void test_long_duration_choices_do_not_overflow() {
    uint64_t duration = 0;
    const uint64_t days[] = {24, 25, 29};
    const uint64_t dayMs[] = {2073600000ULL, 2160000000ULL, 2505600000ULL};
    for (size_t i = 0; i < 3; ++i) {
        TEST_ASSERT_TRUE(durationMilliseconds(days[i], DurationUnit::Days, duration));
        TEST_ASSERT_EQUAL_UINT64(dayMs[i], duration);
    }
    TEST_ASSERT_TRUE(durationMilliseconds(4, DurationUnit::Weeks, duration));
    TEST_ASSERT_EQUAL_UINT64(2419200000ULL, duration);
    TEST_ASSERT_TRUE(durationMilliseconds(7, DurationUnit::Weeks, duration));
    TEST_ASSERT_EQUAL_UINT64(4233600000ULL, duration);
    TEST_ASSERT_TRUE(durationMilliseconds(1000, DurationUnit::Years, duration));
    TEST_ASSERT_EQUAL_UINT64(31556952000000ULL, duration);
    TEST_ASSERT_TRUE(durationMilliseconds(11, DurationUnit::Months, duration));
    TEST_ASSERT_EQUAL_UINT64(28927206000ULL, duration);
    TEST_ASSERT_TRUE(durationMilliseconds(119, DurationUnit::Seconds, duration));
    TEST_ASSERT_EQUAL_UINT64(119000, duration);
    TEST_ASSERT_TRUE(durationMilliseconds(119, DurationUnit::Minutes, duration));
    TEST_ASSERT_EQUAL_UINT64(7140000, duration);
    TEST_ASSERT_TRUE(durationMilliseconds(23, DurationUnit::Hours, duration));
    TEST_ASSERT_EQUAL_UINT64(82800000, duration);
    TEST_ASSERT_FALSE(durationMilliseconds(1001, DurationUnit::Years, duration));
    TEST_ASSERT_FALSE(durationMilliseconds(UINT64_MAX, DurationUnit::Days, duration));
    TEST_ASSERT_FALSE(durationMilliseconds(1, static_cast<DurationUnit>(99), duration));
    TEST_ASSERT_EQUAL_UINT64(82800000, duration);
}

void test_deadline_addition_remains_safe_before_clock_sync() {
    uint64_t deadline = 0;
    TEST_ASSERT_TRUE(localTimerDeadline(0, 600000, deadline));
    TEST_ASSERT_EQUAL_UINT64(600000, deadline);
    TEST_ASSERT_TRUE(localTimerDeadline(1800000000000LL, MAX_TIMER_DURATION_MS, deadline));
    TEST_ASSERT_EQUAL_UINT64(33356952000000ULL, deadline);
    const int64_t latest = std::numeric_limits<int64_t>::max();
    TEST_ASSERT_TRUE(localTimerDeadline(latest - 1, 1, deadline));
    TEST_ASSERT_EQUAL_UINT64(static_cast<uint64_t>(latest), deadline);
    TEST_ASSERT_FALSE(localTimerDeadline(latest, 1, deadline));
    TEST_ASSERT_FALSE(localTimerDeadline(-1, 600000, deadline));
    TEST_ASSERT_FALSE(localTimerDeadline(0, 0, deadline));
    TEST_ASSERT_FALSE(localTimerDeadline(0, MAX_TIMER_DURATION_MS + 1, deadline));
    TEST_ASSERT_FALSE(localTimerDeadline(0, UINT64_MAX, deadline));
    TEST_ASSERT_EQUAL_UINT64(static_cast<uint64_t>(latest), deadline);
}

void test_mutex_retains_exclusion_after_one_second_and_recursion() {
    ESP32RecursiveMutex mutex;
    mutex.lock();
    mutex.lock();
    std::atomic<bool> entered{false};
    std::atomic<bool> returnedWithoutOwnership{false};
    const auto attemptsBefore = freertos_mock::takeAttempts.load();
    std::thread contender([&] {
        mutex.lock();
        entered = true;
        try { mutex.unlock(); }
        catch (const freertos_mock::AssertionFailure&) { returnedWithoutOwnership = true; }
    });
    while (freertos_mock::takeAttempts.load() == attemptsBefore) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    const bool enteredBeforeRelease = entered.load();
    mutex.unlock();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const bool enteredAfterPartialRelease = entered.load();
    mutex.unlock();
    contender.join();
    TEST_ASSERT_FALSE(enteredBeforeRelease);
    TEST_ASSERT_FALSE(enteredAfterPartialRelease);
    TEST_ASSERT_TRUE(entered.load());
    TEST_ASSERT_FALSE(returnedWithoutOwnership.load());
}

void test_mutex_try_lock_and_allocation_failure() {
    ESP32RecursiveMutex mutex;
    TEST_ASSERT_TRUE(mutex.try_lock());
    TEST_ASSERT_TRUE(mutex.try_lock());
    std::atomic<bool> acquired{false};
    std::thread contender([&] {
        acquired = mutex.try_lock();
        if (acquired) mutex.unlock();
    });
    contender.join();
    mutex.unlock();
    mutex.unlock();
    TEST_ASSERT_FALSE(acquired.load());
    freertos_mock::failAllocation = true;
    bool asserted = false;
    try { ESP32RecursiveMutex unavailable; }
    catch (const freertos_mock::AssertionFailure&) { asserted = true; }
    TEST_ASSERT_TRUE(asserted);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_retired_legacy_lock_operations_are_refused);
    RUN_TEST(test_wifi_setup_is_the_one_legacy_write);
    RUN_TEST(test_wifi_values_are_preserved_exactly);
    RUN_TEST(test_wifi_length_and_format_boundaries);
    RUN_TEST(test_queue_and_embedded_nul_rejected_without_truncation);
    RUN_TEST(test_long_duration_choices_do_not_overflow);
    RUN_TEST(test_deadline_addition_remains_safe_before_clock_sync);
    RUN_TEST(test_mutex_retains_exclusion_after_one_second_and_recursion);
    RUN_TEST(test_mutex_try_lock_and_allocation_failure);
    return UNITY_END();
}

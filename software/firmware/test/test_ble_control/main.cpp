#include "unity.h"

#include <string>
#include <string_view>

#include "BleControlPolicy.h"

using namespace lockbox::security;

void setUp() {}
void tearDown() {}

// Every RAD BLE operation that reaches the product handler and changes the
// box, plus near-miss spellings of the reads.
static constexpr std::string_view kControlOperations[] = {
    "target.set",     "input.emit",    "event.emit",   "encoder.set",
    "encoder.delta",  "session.apply", "setting.write", "setting.reset",
    "indicator.set",  "output.set",    "ota.start",    "stream.start",
    "",               "sensor.read ",  "Sensor.read",  "sensor.readx",
    "setting.readMany", "sensor",      "read",
};

// This suite is built without VERSIONDEV, like staging and production.
void test_release_builds_take_no_bluetooth_control() {
    TEST_ASSERT_FALSE(kBleControlEnabled);
    for (const auto operation : kControlOperations)
        TEST_ASSERT_FALSE_MESSAGE(bleOperationAllowed(operation),
                                  std::string(operation).c_str());
}

void test_control_operations_are_refused_without_control() {
    for (const auto operation : kControlOperations) {
        TEST_ASSERT_FALSE(bleOperationOnlyReads(operation));
        TEST_ASSERT_FALSE(bleOperationAllowed(operation, false));
    }
}

void test_reads_pass_on_every_build() {
    for (const bool control : {false, true}) {
        TEST_ASSERT_TRUE(bleOperationAllowed("sensor.read", control));
        TEST_ASSERT_TRUE(bleOperationAllowed("setting.read", control));
    }
    TEST_ASSERT_TRUE(bleOperationOnlyReads("sensor.read"));
    TEST_ASSERT_TRUE(bleOperationOnlyReads("setting.read"));
}

// Like staging and production, this suite needs clients to pair, and its
// Settings menu offers Bluetooth Pairing and Forget Bluetooth.
void test_release_builds_require_pairing() {
    TEST_ASSERT_TRUE(kBlePairingRequired);
    TEST_ASSERT_EQUAL_INT(1, LKBX_BLE_PAIRING);
}

// Until it is released, owner control is in development builds only.
void test_release_builds_have_no_owner_control() {
    TEST_ASSERT_FALSE(kOwnerControlEnabled);
    TEST_ASSERT_EQUAL_INT(0, LKBX_OWNER);
}

// Development builds keep the bench control surface.
void test_development_builds_keep_bench_control() {
    for (const auto operation : kControlOperations)
        TEST_ASSERT_TRUE(bleOperationAllowed(operation, true));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_release_builds_take_no_bluetooth_control);
    RUN_TEST(test_control_operations_are_refused_without_control);
    RUN_TEST(test_reads_pass_on_every_build);
    RUN_TEST(test_release_builds_require_pairing);
    RUN_TEST(test_release_builds_have_no_owner_control);
    RUN_TEST(test_development_builds_keep_bench_control);
    return UNITY_END();
}

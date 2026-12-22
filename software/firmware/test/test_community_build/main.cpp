#include <unity.h>

#include "../../src/utils/communityBuild.h"

void setUp() {}
void tearDown() {}

namespace {

constexpr bool kCommunity = true;
constexpr bool kOfficial = false;

const std::string kImage(64, 'a');
const std::string kReleaseBuild = "6e9dd43aa1b2c3d4e5f60718293a4b5c6d7e8f90";

// The dashboard's rule for a build it can compare (rad-app selection.ts):
// 7 to 64 hexadecimal digits. Anything else is no build at all to it.
bool dashboardCanCompare(const std::string &build) {
    if (build.size() < 7 || build.size() > 64) return false;
    return build.find_first_not_of("0123456789abcdefABCDEF") ==
           std::string::npos;
}

}  // namespace

// This suite is built without LKBX_COMMUNITY_BUILD, like staging and
// production: every default has to be the official firmware's.
void test_official_firmware_updates_itself_and_stores_a_device_key() {
    TEST_ASSERT_FALSE(communityBuild::kBuilt);
    TEST_ASSERT_TRUE(communityBuild::updatesAtStart());
    TEST_ASSERT_TRUE(communityBuild::mayStoreDeviceKey());
    TEST_ASSERT_EQUAL_STRING(
        kReleaseBuild.c_str(),
        communityBuild::reportedBuild(kReleaseBuild, kImage).c_str());
}

void test_a_community_build_stays_until_its_owner_asks() {
    TEST_ASSERT_FALSE(communityBuild::updatesAtStart(kCommunity));
}

void test_a_community_build_never_asks_for_a_permanent_key() {
    TEST_ASSERT_FALSE(communityBuild::mayStoreDeviceKey(kCommunity));
}

// A box that reports "community", or a commit, is "up to date" to the
// dashboard as soon as its version is the released one. Then Update Device
// could not bring the official firmware back.
void test_the_dashboard_can_tell_a_community_build_from_a_release() {
    TEST_ASSERT_FALSE(dashboardCanCompare("community"));
    const std::string reported =
        communityBuild::reportedBuild("community", kImage, kCommunity);
    TEST_ASSERT_TRUE(dashboardCanCompare(reported));
    TEST_ASSERT_EQUAL_STRING(kImage.c_str(), reported.c_str());
    TEST_ASSERT_TRUE(reported.find(kReleaseBuild) == std::string::npos);
}

void test_an_unreadable_image_hash_leaves_the_build_name() {
    TEST_ASSERT_EQUAL_STRING(
        "community",
        communityBuild::reportedBuild("community", "", kCommunity).c_str());
    TEST_ASSERT_EQUAL_STRING(
        kReleaseBuild.c_str(),
        communityBuild::reportedBuild(kReleaseBuild, "", kOfficial).c_str());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_official_firmware_updates_itself_and_stores_a_device_key);
    RUN_TEST(test_a_community_build_stays_until_its_owner_asks);
    RUN_TEST(test_a_community_build_never_asks_for_a_permanent_key);
    RUN_TEST(test_the_dashboard_can_tell_a_community_build_from_a_release);
    RUN_TEST(test_an_unreadable_image_hash_leaves_the_build_name);
    return UNITY_END();
}

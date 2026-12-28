#ifndef LOCKBOX_COMMUNITY_BUILD_H
#define LOCKBOX_COMMUNITY_BUILD_H

#include <string>

// A community build is firmware someone built from this repository for their
// own Lockbox (the profiles community-r2 and community-r8 in platformio.ini).
// It is the production firmware for the same board and the same dashboard,
// with four differences, all decided here:
//
// - It stays. Official firmware looks for a release each time it starts and
//   installs it, which would replace a home-made build with the next release.
//   A community build does not look at startup.
// - The way back stays open. Settings > Update Device installs the official
//   release, also one of the same version or an older one.
// - It never writes to the chip's eFuses, because that cannot be undone.
//   Official firmware stores a device key there once. A community build does
//   not ask the dashboard for that key; one that is already there is used as
//   before.
// - It says what it is: "Community build" on the start page, and "community"
//   as its build over USB, over Bluetooth and at the dashboard.
//
// No Arduino dependencies, so it is unit-tested on the host
// (test_community_build).
namespace communityBuild {

#ifdef LKBX_COMMUNITY_BUILD
constexpr bool kBuilt = true;
#else
constexpr bool kBuilt = false;
#endif

// Whether the box looks for a release when it starts, and installs it.
constexpr bool updatesAtStart(bool community = kBuilt) { return !community; }

// Whether the box may ask the dashboard for the key it burns into its eFuses.
// Asked before the request: a key the dashboard has issued but the box did not
// store can never be asked for again.
constexpr bool mayStoreDeviceKey(bool community = kBuilt) {
    return !community;
}

// The build an update check names. The dashboard offers a release of the same
// version only to a box whose build it can tell from that release, and it
// compares builds as hexadecimal strings. A community build therefore names
// its own image, so that Update Device always has an official release to offer.
inline std::string reportedBuild(const std::string &build,
                                 const std::string &imageSha256,
                                 bool community = kBuilt) {
    return community && !imageSha256.empty() ? imageSha256 : build;
}

}  // namespace communityBuild

#endif  // LOCKBOX_COMMUNITY_BUILD_H

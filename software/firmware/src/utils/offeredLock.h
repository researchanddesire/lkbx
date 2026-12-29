#ifndef LOCKBOX_OFFERED_LOCK_H
#define LOCKBOX_OFFERED_LOCK_H
#include <stdint.h>

inline bool preserveOfferedDecision(bool sameSession, bool accepted, bool declined) {
    return sameSession && (accepted || declined);
}

inline uint64_t acceptedOfferDeadline(bool pending, uint64_t now, uint64_t duration) {
    constexpr uint64_t kEarliestValidClockMs = 1577836800000ULL; // 2020-01-01
    if (!pending || now < kEarliestValidClockMs || duration == 0 ||
        duration > UINT64_MAX - now) return 0;
    return now + duration;
}

inline bool offeredLockTimedOut(uint32_t started, uint32_t now) {
    return uint32_t(now - started) >= 5 * 60 * 1000;
}

// The page of an offer comes up by itself, over whatever was on the screen. A
// finger may be on its way to the button just then, and the lock it would
// accept can take a week. So Accept counts once the page has been on the
// screen for this long, and Decline at once.
constexpr uint32_t kOfferReadMs = 1000;

// When the page got onto the screen, 0 while it is not there. Every time it is
// drawn it has to be read again.
constexpr uint32_t offerShownAt(bool shown, uint32_t now) {
    return !shown ? 0 : (now != 0 ? now : UINT32_MAX);
}

inline bool offerReadable(uint32_t shownAt, uint32_t now) {
    return shownAt != 0 && uint32_t(now - shownAt) >= kOfferReadMs;
}
#endif

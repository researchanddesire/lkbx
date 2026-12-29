#ifndef LOCKBOX_OWNER_POLICY_H
#define LOCKBOX_OWNER_POLICY_H

#include "bleUpdatePolicy.h"

// When an app may ask to become the owner of this box, and when the owner may
// give it up over Bluetooth (services/owner.h). Both need an open box with no
// session, so nobody gets an owner, or loses the app that can open the box,
// while locked. The question also needs a page it can come up over: someone
// at the box has to read it.
//
// No Arduino dependencies, so it is unit-tested on the host
// (test_owner_claim).

namespace ownerPolicy {

enum class Verdict {
    allowed,
    held,         // locked, a session is held, or the paddle reads locked
    occupied,     // the motor moves, or another page needs the screen
    storageBusy,  // the stored lock state could not be read
};

// The pages the question may come up over (state/OwnerTransitions.inc), and
// its own.
inline bool takesQuestion(const char* state) {
    return bleUpdate::same(state, "home.idle") ||
           bleUpdate::same(state, "home.settings") ||
           bleUpdate::same(state, "blePairing") ||
           bleUpdate::same(state, "ownerClaim");
}

// `box` needs state, storageRead, storedLocked, sessionHeld and paddleLocked
// (readStoredLock in services/rad_ble.cpp).
inline Verdict releaseVerdict(const bleUpdate::BoxState& box) {
    if (!box.storageRead) return Verdict::storageBusy;
    if (bleUpdate::motorMoving(box.state)) return Verdict::occupied;
    if (box.storedLocked || box.sessionHeld || box.paddleLocked)
        return Verdict::held;
    return Verdict::allowed;
}

inline Verdict claimVerdict(const bleUpdate::BoxState& box) {
    const Verdict verdict = releaseVerdict(box);
    if (verdict != Verdict::allowed) return verdict;
    // The day after an emergency unlock no lock starts, and none is arranged.
    if (bleUpdate::startsWith(box.state, "emergency")) return Verdict::held;
    return takesQuestion(box.state) ? Verdict::allowed : Verdict::occupied;
}

// rad-ble result codes and the message shown to the client.
inline const char* code(Verdict verdict) {
    switch (verdict) {
        case Verdict::allowed: return "";
        case Verdict::held: return "invalid_state";
        case Verdict::occupied:
        case Verdict::storageBusy: return "busy";
    }
    return "invalid_state";
}

inline const char* message(Verdict verdict) {
    switch (verdict) {
        case Verdict::allowed: return "";
        case Verdict::held:
            return "The box must be unlocked with no session";
        case Verdict::occupied:
            return "The box is busy; open its home menu and try again";
        case Verdict::storageBusy:
            return "Could not read the lock state; try again";
    }
    return "Refused";
}

}  // namespace ownerPolicy

#endif  // LOCKBOX_OWNER_POLICY_H

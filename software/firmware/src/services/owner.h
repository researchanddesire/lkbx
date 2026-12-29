#ifndef LOCKBOX_SERVICES_OWNER_H
#define LOCKBOX_SERVICES_OWNER_H

#include <ArduinoJson.h>

#include <cstdint>

#include "BleControlPolicy.h"
#include "OwnerClaim.h"
#include "utils/bleUpdatePolicy.h"

namespace radble {
struct RequestMessage;
struct Result;
}  // namespace radble

// The owner of this Lockbox: an app that holds the owner key and controls the
// box over Bluetooth with signed requests. The contract is
// protocol/lkbx-owner-v1.json in RadBLE; the rules and the signatures are in
// lib/LockboxSecurity (OwnerKey.h, OwnerCommands.h, OwnerClaim.h). This keeps
// the key in flash, and one lock around the rest.
//
// A box has one owner at most, from a signed owner.confirm until a signed
// owner.release or Settings > Remove Owner. Forget Bluetooth, a restart and an
// update leave it alone; only erasing NVS also removes it.
//
// Only a build with owner control (kOwnerControlEnabled) has any of this. Every
// caller asks that constant first, and a build that has it off does not link
// where one forgets to.
namespace boxOwner {

// Reads the stored key. Once, before Bluetooth starts.
void load();

// Whether an owner key is stored, for exists().
bool hasStoredKey();

inline bool exists() {
    return lockbox::security::kOwnerControlEnabled && hasStoredKey();
}

// The name the owner's app gave when it asked, from flash.
String storedName();

// --- Bluetooth requests, on rad-ble's task ---

// rad-ble's requestVerifyHandler, called for everything that is not a read.
// An owned box takes only what its owner signed. A box without one takes what
// it always took, and an owner.confirm signed with the key it just gave out.
radble::Result verifyRequest(const radble::RequestMessage &request,
                             void *context);

// The answers on the owner paths. A write gets the state of the box as it is
// now (readStoredLock in services/rad_ble.cpp).
radble::Result readClaim();
radble::Result readChallenge();
// The answer to owner.status: `status` signed for whoever made `nonce`, which
// has passed lockbox::owner::isNonce.
radble::Result signStatus(const char *nonce, const char *status);
radble::Result ask(JsonObjectConst args, const bleUpdate::BoxState &box);
radble::Result confirm(JsonObjectConst args, const bleUpdate::BoxState &box);
radble::Result release(JsonObjectConst args, const bleUpdate::BoxState &box);

// A connection began or ended: nothing said before counts for it. Called on
// the NimBLE host task.
void forgetConnection(std::uint16_t connection);

// --- The pages of the box (state/OwnerTransitions.inc) ---

struct Question {
    lockbox::owner::Claim::State state;
    // Differs from the last one when there is something else to show.
    std::uint32_t revision;
    // The app that asks, or asked last.
    char app[lockbox::owner::Claim::kNameBytes + 1];
};

// What the page has to show now. Ends a question nobody answered in time.
Question question();

// Whether an app waits for an answer.
inline bool asks() {
    return question().state == lockbox::owner::Claim::State::WAITING;
}

// The question as it was at `revision` went on the screen.
void questionShown(std::uint32_t revision);

// Someone pressed the button of the box. Makes the key; false when there is
// no question to say yes to.
bool allow();
void refuse();

// Removes the owner and what is left of its sessions. False when the box is
// locked for one, or when flash did not take it: the owner stays.
bool remove();

}  // namespace boxOwner

#endif  // LOCKBOX_SERVICES_OWNER_H

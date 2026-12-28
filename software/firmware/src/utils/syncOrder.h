#ifndef LOCKBOX_SYNC_ORDER_H
#define LOCKBOX_SYNC_ORDER_H

#include <cstdint>
#include <cstring>

// The dashboard often sends two syncs within a second: a Chaster lock that has
// just been accepted is "locked, still frozen" and right after that "locked".
// It hands both to the broker at the same time, so the older one can arrive
// last. Every sync holds the whole state, so the older one then undid the
// newer: the box went back to "Frozen by Chaster" and stayed there until the
// next message, nine minutes later in the middle case (rad-app#3685).
//
// Every signed message carries the time the dashboard made it, taken from one
// clock (`ts` in the envelope, lib/LockboxSecurity/src/CommandEnvelope.h). The
// box remembers the time of the newest sync it has taken and lets no older one
// change anything.
//
// Two sessions can change at the same moment, and then the older message can
// still be the one that matters: a session that ends while a new one is
// offered. So an older sync for another session is not dropped. The box asks
// the dashboard for its state over HTTPS, which names the one active session.
//
// What is remembered lives in RAM: a restart, like a new connection, begins
// with reading the state from the dashboard.
//
// No Arduino dependencies, so it is unit-tested natively. See
// test/test_sync_order.
namespace syncOrder {

    enum class Verdict : uint8_t {
        APPLY,    // the newest so far, or its age is not known
        IGNORE,   // older than what the box has taken for this session
        CONFIRM,  // older, but about another session: read the state instead
    };

    class Tracker {
      public:
        // `signedAtMs` is the time in the envelope, 0 for plain JSON, which a
        // box without a key takes and which says nothing about its age.
        Verdict take(uint64_t signedAtMs, const char* sessionId) {
            if (signedAtMs == 0) return Verdict::APPLY;
            const char* session = sessionId == nullptr ? "" : sessionId;
            if (signedAtMs >= newestMs_) {
                newestMs_ = signedAtMs;
                std::strncpy(session_, session, sizeof(session_) - 1);
                session_[sizeof(session_) - 1] = '\0';
                return Verdict::APPLY;
            }
            const bool sameSession =
                session[0] != '\0' && std::strcmp(session, session_) == 0;
            return sameSession ? Verdict::IGNORE : Verdict::CONFIRM;
        }

      private:
        uint64_t newestMs_ = 0;
        // A session id is a UUID, 36 characters. A longer one never compares
        // equal, so its older syncs are confirmed instead of ignored.
        char session_[40] = "";
    };

    // Only the MQTT task touches it (services/helpers/initMQTT.h).
    inline Tracker tracker;

}  // namespace syncOrder

#endif  // LOCKBOX_SYNC_ORDER_H

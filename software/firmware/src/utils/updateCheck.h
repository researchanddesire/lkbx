#ifndef LOCKBOX_UPDATE_CHECK_H
#define LOCKBOX_UPDATE_CHECK_H

#include <atomic>
#include <cstdint>

// What the box found when it looked for a firmware update (utils/update.h),
// and which page the Updating screen ends on (state/UpdateResultTransitions.inc).
//
// "You're up to date!" is shown only when the dashboard answered that no
// update is due. A check that got no answer, an offer the box will not
// install and an update that could not be started are not "up to date": the
// box says it could not check and offers Retry (rad-app#3398).
namespace updateCheck {

enum class Outcome : std::uint8_t {
    UPDATE_READY,  // a verified release for this board is staged
    UP_TO_DATE,    // the dashboard answered: no update is due
    NO_ANSWER,     // offline, or the check got no usable answer
    NOT_VERIFIED,  // an offer the box refuses to install (provenance)
    NOT_STARTED,   // a release was found, but the update could not start
};

// The outcome of one check, from what the box saw in the order it saw it:
// a connection, an answer, an offer it accepts, then whether it is due.
inline Outcome classify(bool online, bool answered, bool refused,
                        bool shouldUpdate) {
    if (!online || !answered) return Outcome::NO_ANSWER;
    if (refused) return Outcome::NOT_VERIFIED;
    return shouldUpdate ? Outcome::UPDATE_READY : Outcome::UP_TO_DATE;
}

// Whether the Updating page may end on "You're up to date!".
inline bool showsUpToDate(Outcome outcome) {
    return outcome == Outcome::UP_TO_DATE;
}

// What the Updating page does once its check has an outcome. The check runs
// on a small task of its own (LKBX::runUpdateCheck); only a verified release
// that is due goes on to the install task, whose stack is 26.5 KB.
enum class Next : std::uint8_t {
    INSTALL,       // hand over to the install task
    UP_TO_DATE,    // the page ends on "You're up to date!"
    CHECK_FAILED,  // the page ends on "Update Check Failed"
};

// `staged` is what the check itself returned: a verified release that is due
// is staged. Without one, an outcome of UPDATE_READY is not a reason to
// install (it is another check's), and it is not "up to date" either.
inline Next afterCheck(bool staged, Outcome outcome) {
    if (staged) return Next::INSTALL;
    return showsUpToDate(outcome) ? Next::UP_TO_DATE : Next::CHECK_FAILED;
}

// Whether the result the Updating page was sent (ErrorT, state/Events.h) says
// that nothing was installed and nothing will be: none is due, or the box
// could not check or begin. An install that has begun and failed is not one:
// the box has shut its services down for it and restarts.
template <class ErrorKind>
constexpr bool nothingInstalled(ErrorKind result) {
    return result == ErrorKind::NO_UPDATE_AVAILABLE ||
           result == ErrorKind::UPDATE_CHECK_FAILED;
}

// The last outcome, kept for the page that explains a failed check. Written
// by the check or the update task (or the task that could not start one)
// before it sends the event that draws the page.
inline std::atomic<Outcome> &lastOutcome() {
    static std::atomic<Outcome> outcome{Outcome::NO_ANSWER};
    return outcome;
}

inline void record(Outcome outcome) { lastOutcome().store(outcome); }

inline Outcome last() { return lastOutcome().load(); }

}  // namespace updateCheck

#endif  // LOCKBOX_UPDATE_CHECK_H

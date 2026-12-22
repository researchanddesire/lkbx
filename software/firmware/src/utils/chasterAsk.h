#ifndef LOCKBOX_CHASTER_ASK_H
#define LOCKBOX_CHASTER_ASK_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "breakTiming.h"
#include "freezeState.h"
#include "printableText.h"

// While Chaster controls a session, Chaster decides when the box may open. The
// box therefore asks the dashboard before it opens for a break or unlocks at
// the end of its timer, and it opens only on an answer that says so.
//
//   POST {RAD_SERVER}/api/lockbox/v2/ask   {"deviceToken", "sessionId", "action"}
//   POST {RAD_SERVER}/api/lockbox/ask      {"macAddress", "deviceSecret",
//                                           "sessionId", "action"}
//   200  {"ok": true, "sessionId", "action", "allowed", "code", "reason"}
//
// `action` is "break" or "unlock". The answer must repeat the session and the
// action it answers. Anything else (no Wi-Fi, a timeout, any other status, a
// malformed body, an answer for another question) is no answer, and the box
// stays locked: offline, a Chaster session never opens on its own timer.
// Emergency unlock and a clear from the dashboard do not ask.
//
// A session of the dashboard that Chaster does not control asks the unlock
// question too. The box opens such a session on the end time it holds, and
// that end time is only as new as the last message that reached it: time
// added while the box was asleep or out of range is not on it yet, and a box
// that was woken and unlocked before its Wi-Fi was up opened days early
// (rad-app#2782). The dashboard answers "timer_running" when its own end time
// has not passed, and publishes the session again.
//
// For such a session the dashboard is asked, not obeyed without limit: with
// no answer (no Wi-Fi, a timeout, a dashboard that does not know the session)
// the box opens on the end time it holds, as it always has. A box that has
// only just started waits a little for its Wi-Fi first.
//
// This header has no Arduino dependencies so the rules are unit-tested
// natively. See test/test_chaster_ask.

namespace chasterAsk {
    constexpr char kOk[] = "ok";
    constexpr char kAllowed[] = "allowed";
    constexpr char kSessionId[] = "sessionId";
    constexpr char kAction[] = "action";
    constexpr char kCode[] = "code";
    constexpr char kReason[] = "reason";
    // The dashboard holds no such session for this box: its state is read
    // again instead, which is what ends a session the box missed the end of.
    constexpr char kCodeNoSession[] = "no_session";
    // Chaster could not be asked. Not a refusal: the wearer may ask again.
    constexpr char kCodeUnavailable[] = "unavailable";
    // The whole request, including queue time and the TLS handshake. The
    // dashboard itself waits up to 8 s for Chaster.
    constexpr int kTimeoutMs = 20000;
    // Handing the question to the HTTP worker can fail for a moment: its
    // queue is full, or there is no memory for the request. The box tries
    // once more after a short wait before it reports that it could not ask.
    constexpr uint8_t kSendAttempts = 2;
    constexpr uint32_t kSendRetryMs = 500;
    // The unlock question for a session Chaster does not control: the
    // dashboard answers from its own records, so the box waits less for it.
    constexpr int kOwnRulesTimeoutMs = 8000;
    // A box that started less than this long ago may still be joining its
    // Wi-Fi: such a question waits for the station instead of going
    // unanswered at once.
    constexpr uint32_t kStartupWifiWaitMs = 20000;
    constexpr uint32_t kWifiPollMs = 250;
}  // namespace chasterAsk

enum class AskAction : uint8_t { BREAK, UNLOCK };

// Whether the box asks before it unlocks at the end of its timer: always for
// a Chaster session, and for any other session the dashboard gave it. A timer
// the wearer started on the box is the box's own and asks nobody.
inline bool asksBeforeUnlock(bool chasterControlled,
                             bool holdsDashboardSession) {
    return chasterControlled || holdsDashboardSession;
}

// What the box does when the unlock question gets no answer.
enum class NoAnswer : uint8_t {
    STAY_LOCKED,  // Chaster decides: nobody said yes
    OWN_RULES,    // the box's own end time decides, as it does offline
};

inline NoAnswer unlockWithoutAnswer(bool chasterControlled) {
    return chasterControlled ? NoAnswer::STAY_LOCKED : NoAnswer::OWN_RULES;
}

// Whether a question that cannot be sent because the Wi-Fi station is down
// waits for it. Only the unlock question of a session Chaster does not
// control, and only on a box that has just started: later, a station that is
// down means the box is offline, and it opens without waiting.
inline bool askWaitsForWifi(bool chasterControlled, AskAction action,
                            uint32_t uptimeMs) {
    return !chasterControlled && action == AskAction::UNLOCK &&
           uptimeMs < chasterAsk::kStartupWifiWaitMs;
}

inline const char* askActionText(AskAction action) {
    return action == AskAction::BREAK ? "break" : "unlock";
}

// The question is asked from the delay task, which always exists. A task of
// its own needed one free block of internal RAM as large as its stack, and R8
// hardware often has none that large: the box then could not ask at all and
// showed "Can't Reach Chaster" with Wi-Fi up.
//
// One word names the newest question: its number and what it asks. The
// transition into "locked.asking" writes the word and the delay task reads
// it, so the two always agree on which question is the newest and what it is.
// An answer counts only while its question is still the newest.
constexpr uint32_t kNoAskOrder = 0;

inline uint32_t nextAskOrder(uint32_t previous, AskAction action) {
    uint32_t number = ((previous >> 1) + 1) & 0x7FFFFFFFu;
    // Never the value that means "nothing was asked".
    if (number == 0) number = 1;
    return (number << 1) | (action == AskAction::BREAK ? 1u : 0u);
}

inline AskAction askOrderAction(uint32_t order) {
    return (order & 1u) != 0 ? AskAction::BREAK : AskAction::UNLOCK;
}

// Whether a question the HTTP worker could not take is handed over again.
inline bool askSendMayRetry(uint8_t attemptsMade) {
    return attemptsMade < chasterAsk::kSendAttempts;
}

enum class AskOutcome : uint8_t {
    GRANTED,        // open
    REFUSED,        // Chaster said no; `reason` says why
    UNANSWERED,     // nobody could be asked: stay locked
    STALE_SESSION,  // the dashboard does not know this session: re-read state
};

// Bound of the reason shown on the answer page (bytes, including the NUL).
constexpr size_t kAskReasonBytes = 96;

struct AskAnswer {
    AskOutcome outcome = AskOutcome::UNANSWERED;
    // The dashboard answered, and could not ask Chaster (`unavailable`). The
    // outcome stays UNANSWERED, so the box does what it does with no answer;
    // only the page says who could not be reached (rad-app#3438).
    bool chasterUnavailable = false;
    char reason[kAskReasonBytes] = "";
};

// Reads the dashboard's answer. Fails closed: only a complete 200 that names
// the asked session and action can grant anything.
template <typename TJsonObject>
inline AskAnswer classifyAskAnswer(int httpStatus, const TJsonObject& body,
                                   const char* sessionId, AskAction action) {
    AskAnswer answer{};
    if (httpStatus != 200 || sessionId == nullptr || sessionId[0] == '\0') {
        return answer;
    }

    const auto ok = body[chasterAsk::kOk];
    const auto allowed = body[chasterAsk::kAllowed];
    if (!ok.template is<bool>() || !ok.template as<bool>() ||
        !allowed.template is<bool>()) {
        return answer;
    }

    const auto answeredSession = body[chasterAsk::kSessionId];
    const auto answeredAction = body[chasterAsk::kAction];
    if (!answeredSession.template is<const char*>() ||
        !answeredAction.template is<const char*>() ||
        strcmp(answeredSession.template as<const char*>(), sessionId) != 0 ||
        strcmp(answeredAction.template as<const char*>(),
               askActionText(action)) != 0) {
        return answer;
    }

    // The page fonts draw only printable ASCII: the dashboard's "…" at the
    // end of a cut reason becomes "...", before the reason is bounded, so a
    // reason the dashboard cut to 90 characters fits whole.
    const auto reason = body[chasterAsk::kReason];
    printableText::copy(answer.reason, sizeof(answer.reason),
                        reason.template is<const char*>()
                            ? reason.template as<const char*>()
                            : nullptr);

    if (allowed.template as<bool>()) {
        answer.outcome = AskOutcome::GRANTED;
        return answer;
    }

    const auto code = body[chasterAsk::kCode];
    const char* codeText =
        code.template is<const char*>() ? code.template as<const char*>() : "";
    if (strcmp(codeText, chasterAsk::kCodeNoSession) == 0) {
        answer.outcome = AskOutcome::STALE_SESSION;
    } else if (strcmp(codeText, chasterAsk::kCodeUnavailable) == 0) {
        answer.outcome = AskOutcome::UNANSWERED;
        answer.chasterUnavailable = true;
    } else {
        answer.outcome = AskOutcome::REFUSED;
    }
    return answer;
}

// The page an answer that did not open the box leads to (LKBX::drawAskAnswer).
// It only words what already happened: the outcome alone decides what opens.
enum class AskAnswerPage : uint8_t {
    REFUSED,              // Chaster said no: its reason
    STILL_LOCKED,         // the dashboard's own end time has not passed
    CHASTER_UNAVAILABLE,  // the dashboard answered; Chaster could not be asked
    CHECKING,             // the dashboard holds no such session: state is read
    NO_ANSWER,            // nobody answered: no Wi-Fi, a timeout, a bad body
};

inline AskAnswerPage askAnswerPage(AskOutcome outcome, bool chasterUnavailable,
                                   AskAction action, bool chasterSession) {
    switch (outcome) {
        case AskOutcome::REFUSED:
            // An unlock of a session Chaster does not control was refused by
            // the dashboard's own end time: time was added that the box had
            // not heard of, or a hidden timer is not up yet.
            return action == AskAction::UNLOCK && !chasterSession
                       ? AskAnswerPage::STILL_LOCKED
                       : AskAnswerPage::REFUSED;
        case AskOutcome::STALE_SESSION:
            // The state read that follows replaces the page once it answers.
            return AskAnswerPage::CHECKING;
        case AskOutcome::UNANSWERED:
            return chasterUnavailable ? AskAnswerPage::CHASTER_UNAVAILABLE
                                      : AskAnswerPage::NO_ANSWER;
        case AskOutcome::GRANTED:
        default:
            // A granted answer opens instead of drawing a page.
            return AskAnswerPage::NO_ANSWER;
    }
}

// What a granted unlock does when the answer lands. The question may have been
// overtaken (the wearer was moved off the asking page by the dashboard), and
// the session is checked once more: time may have been added, or a freeze may
// have landed, while the box was asking.
enum class UnlockGrant : uint8_t {
    UNLOCK,  // open
    RETURN,  // no longer ready to unlock: back to the lock page
    DROP,    // nobody is waiting for this answer
};

inline UnlockGrant unlockGrantStep(bool stillAsking, bool sessionStillReady) {
    if (!stillAsking) return UnlockGrant::DROP;
    return sessionStillReady ? UnlockGrant::UNLOCK : UnlockGrant::RETURN;
}

// Whether Chaster controls the session after a sync. A payload that leaves the
// field out (older dashboard, BLE session write) never turns asking off for
// the session the box already holds; a new session starts without it.
inline bool mergeChasterControlled(bool newSession, bool stored,
                                   bool hasIncoming, bool incoming) {
    if (hasIncoming) return incoming;
    return newSession ? false : stored;
}

// Reads one boolean flag from a sync payload. False when the key is absent or
// is not a boolean, which leaves the stored value alone.
template <typename TJsonObject>
inline bool sessionFlagFromJson(const TJsonObject& document, const char* key,
                                bool& value) {
    const auto field = document[key];
    if (!freezeFieldPresent(field) || !field.template is<bool>()) return false;
    value = field.template as<bool>();
    return true;
}

// The dashboard says "ask before opening" with two fields: `chasterControlled`
// and the older `requiresPermission`. Either one being true makes the box ask;
// the payload carries the answer when it carries either field.
struct AskFlag {
    bool present = false;
    bool asks = false;
};

inline AskFlag combineAskFlags(bool hasChasterControlled, bool chasterControlled,
                               bool hasRequiresPermission,
                               bool requiresPermission) {
    AskFlag flag{};
    flag.present = hasChasterControlled || hasRequiresPermission;
    flag.asks = (hasChasterControlled && chasterControlled) ||
                (hasRequiresPermission && requiresPermission);
    return flag;
}

// The dashboard publishes "Chaster would refuse this unlock" through the freeze
// fields, with a reason that starts with this label. The box shows that as
// waiting, not as frozen.
constexpr char kUnlockHoldLabel[] = "Waiting for Chaster";

// The text after the label, or nullptr when the reason is not an unlock hold.
// An unlock hold without a detail returns an empty string.
inline const char* unlockHoldDetail(const char* reason) {
    if (reason == nullptr) return nullptr;
    const size_t labelLength = sizeof(kUnlockHoldLabel) - 1;
    if (strncmp(reason, kUnlockHoldLabel, labelLength) != 0) return nullptr;
    const char* detail = reason + labelLength;
    while (*detail == ':' || *detail == ' ') detail++;
    return detail;
}

inline bool isUnlockHoldReason(const char* reason) {
    return unlockHoldDetail(reason) != nullptr;
}

// The reason line under the held-session heading: the detail of an unlock
// hold, the whole reason of a freeze.
inline const char* heldReasonLine(const char* reason) {
    const char* detail = unlockHoldDetail(reason);
    return detail != nullptr ? detail : reason;
}

// A hidden timer the dashboard decides (Guess the timer on Chaster, or a
// keyholder who hides the time) keeps its end from the wearer after the end
// too. At the box's own deadline nothing changes: no Ready to unlock page, no
// wake from sleep, no break that ends early. The wearer chooses Unlock in the
// lock menu whenever they like, the box asks the dashboard (and the dashboard
// Chaster), and the box opens once the answer allows it and its own deadline
// has passed, exactly as from Ready to unlock. Before, the Ready to unlock
// page told the wearer the time was up (Gorgias ticket 289779418).
//
// A visible timer shows Ready to unlock at its deadline, and a timer the
// wearer started on the box releases itself there, as before.
inline bool endKeptFromWearer(bool isTimeDisp, bool asksDashboard) {
    return !isTimeDisp && asksDashboard;
}

// Whether the box shows Ready to unlock once its own deadline has passed.
inline bool readyPageShown(bool isTimeDisp, bool asksDashboard) {
    return !endKeptFromWearer(isTimeDisp, asksDashboard);
}

// Whether the lock menu offers Unlock: for a hidden timer the dashboard
// decides, before its end as well as after it, so the menu looks the same at
// any time.
inline bool lockMenuOffersUnlock(bool lockedTimer, bool isTimeDisp,
                                 bool asksDashboard) {
    return lockedTimer && endKeptFromWearer(isTimeDisp, asksDashboard);
}

// While the timer is hidden, nothing on the screen may depend on the time
// left. The dashboard can publish an unlock hold shortly before the end of the
// timer, and holds the session that way after its end for as long as Chaster
// refuses the unlock; showing either would tell the wearer where the end is.
// So with a hidden timer an unlock hold never gets its own page: the ordinary
// locked page stays up, and the wearer learns of the hold from the answer to
// Unlock. The hold still holds: a held session never turns ready
// (isReadyToUnlock reads the stored flag, not this).
//
// A real freeze is always shown: it does not depend on the time left.
inline bool holdShownOnScreen(bool isFrozen, bool isUnlockHold,
                              bool isTimeDisp, uint64_t lockEnd) {
    if (!isFrozen) return false;
    if (isTimeDisp || !isUnlockHold) return true;
    // No deadline to give away.
    return lockEnd == 0;
}

// The screen wakes for the last seconds of a visible countdown. A hidden timer
// must not: a screen that lights up on its own says the end is near.
inline bool wakesScreenNearExpiry(bool isTimeDisp, bool held,
                                  uint64_t remainingMs) {
    return isTimeDisp && !held && remainingMs > 0 && remainingMs < 30000;
}

// Choosing Sleep close to the end of a visible timer returns to the countdown
// instead. With a hidden timer the Sleep item behaves the same at any time.
inline bool sleepReturnsToTimer(bool isTimeDisp, bool held, bool nearExpiry) {
    return isTimeDisp && !held && nearExpiry;
}

// A break a Chaster session is on ends when Chaster, the keyholder or the
// wearer ends it, never because the box's own deadline passed: on a Chaster
// session that deadline does not decide anything.
inline bool breakEndsAtLockWindow(bool chasterControlled, bool clockTrusted,
                                  uint64_t lockEnd, uint64_t now) {
    return !chasterControlled && clockTrusted && isLockWindowOver(lockEnd, now);
}

#endif  // LOCKBOX_CHASTER_ASK_H

#ifndef LOCKBOX_COUNTDOWN_FRAME_H
#define LOCKBOX_COUNTDOWN_FRAME_H

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "utils/freezeState.h"

// The countdown task (LKBX::runUnlockTimer) works out the time line of the
// locked pages ten times a second, so that it follows a freeze, added time
// and the deadline closely. What it works out changes once a second at most,
// and not at all for a hidden timer or a notice.
//
// So a pass only says what the band should read and in which layout. It is
// written into a picture, and that picture put on the screen, only when this
// differs from what the screen shows. A page that is drawn again wipes the
// band; the countdown learns that from the count of page clears
// (utils/clearDisplay.h) and from the display version
// (freezeDisplayVersion), not from here.
namespace countdownFrame {

enum class Layout : uint8_t {
    TIME,            // the time in the large face
    LONG_TIME,       // more than a year: the smaller face
    NOTICE,          // a sentence instead of a time (ui/timeLine.h)
    LOCKOUT_TIME,    // the E-LOCK-20 page's time, beside its QR code
    LOCKOUT_NOTICE,  // the same line when it is a sentence
    HELD_TIME,       // the held page: the paused time over the reason
    HELD_TEXT,       // the held page: a sentence over the reason
    NOTED_TIME,      // the time over a sentence, where it stands otherwise
};

struct Band {
    Layout layout = Layout::TIME;
    char line[64] = "";
    // The second line: why the time is held, or what it lacks.
    char reason[kFreezeReasonDisplayBytes] = "";

    void write(Layout wanted, const char *text, const char *why = "") {
        layout = wanted;
        snprintf(line, sizeof(line), "%s", text);
        snprintf(reason, sizeof(reason), "%s", why);
    }

    bool held() const {
        return layout == Layout::HELD_TIME || layout == Layout::HELD_TEXT;
    }
    bool lockout() const {
        return layout == Layout::LOCKOUT_TIME ||
               layout == Layout::LOCKOUT_NOTICE;
    }
    bool twoLines() const { return held() || layout == Layout::NOTED_TIME; }

    bool operator==(const Band &other) const {
        return layout == other.layout && strcmp(line, other.line) == 0 &&
               strcmp(reason, other.reason) == 0;
    }
    bool operator!=(const Band &other) const { return !(*this == other); }
};

}  // namespace countdownFrame

#endif  // LOCKBOX_COUNTDOWN_FRAME_H

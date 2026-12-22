#ifndef LOCKBOX_FRAME_DIAG_H
#define LOCKBOX_FRAME_DIAG_H

#include <cstdint>

// How fast the screen is drawn, in bench builds only (-D LKBX_MEM_DIAG,
// software/scripts/memdiag/README.md). Every picture sent to the display is
// counted under the part of the screen it belongs to, with the time spent
// making it (compose) and the time spent sending it (flush). The memory
// diagnostics print the counts every ten seconds and start again from zero:
//
//   Diag F <part>,<pictures>,<compose us>,<flush us>,<longest us>,
//          <intervals>,<moving ms>,<display busy>;...
//
// `intervals` pictures came less than a second after the one before, and
// `moving ms` is the sum of those gaps, so intervals / moving ms is the frame
// rate while the page moves; a longer gap is a page at rest. `display busy`
// counts pictures that were not sent because another task held the display.
// The part "press" is not a picture: it is the time from a button press the
// state machine took to the end of the first page, menu or dial drawn after
// it. In every other build all of this is empty.
namespace frameDiag {

enum class Part : uint8_t {
    PAGE,
    MENU,
    DIAL,
    COUNTDOWN,
    BREAK_TIME,
    LOCK_ANIMATION,
    SPINNER,
    STATUS_BAR,
    PRESS,
    COUNT,
};

#ifdef LKBX_MEM_DIAG

struct Counts {
    uint32_t pictures;
    uint32_t composeUs;
    uint32_t flushUs;
    uint32_t longestUs;
    uint32_t intervals;
    uint32_t movingMs;
    uint32_t busy;
};

const char *name(Part part);

// Counts one picture that has just been sent.
void sent(Part part, uint32_t composeUs, uint32_t flushUs);

// Counts one that was not: the display was busy.
void busy(Part part);

// A button press is about to be handed to the state machine.
void pressed();

// The counts since the last call, which clears them. False: nothing to say.
bool take(Part part, Counts &counts);

// Times one picture: made from construction to composed(), sent from there to
// the end of the scope. Without composed() all of it was sending, which is
// how a page drawn straight to the display is counted.
class Picture {
  public:
    explicit Picture(Part part);
    ~Picture();
    Picture(const Picture &) = delete;
    Picture &operator=(const Picture &) = delete;

    void composed();
    // Nothing was sent, because there was nothing to send.
    void none() { outcome_ = Outcome::NONE; }
    // Nothing was sent, because the display was busy.
    void missed() { outcome_ = Outcome::BUSY; }

  private:
    enum class Outcome : uint8_t { SENT, NONE, BUSY };
    const Part part_;
    Outcome outcome_ = Outcome::SENT;
    const int64_t startedUs_;
    int64_t composedUs_;
};

#else

inline void sent(Part, uint32_t, uint32_t) {}
inline void busy(Part) {}
inline void pressed() {}

class Picture {
  public:
    explicit Picture(Part) {}
    ~Picture() {}
    void composed() {}
    void none() {}
    void missed() {}
};

#endif

}  // namespace frameDiag

#endif  // LOCKBOX_FRAME_DIAG_H

#ifndef LOCKBOX_SECOND_LOOK_H
#define LOCKBOX_SECOND_LOOK_H

#include <atomic>
#include <cstdint>

// A second look at a break that came too early.
//
// For a minute after a break the box opens for no break of the dashboard's:
// what arrives then is mostly the echo of the break that has just ended
// (isServerBreakEcho in utils/breakTiming.h). But a keyholder, or the wearer
// on Chaster, can open the lock again within that minute. The box let that
// break go by as well and never came back to it: Chaster and the dashboard
// said "open", the time ran, and the box stayed closed until it was restarted
// (rad-app#4189).
//
// So the box notes such a break and reads its state again once the minute is
// over. It keeps nothing of the message itself. A break that has ended by
// then isn't in the answer any more, and one that still stands goes through
// the same checks as any other (serverBreakIsStale in utils/syncState.h).
//
// The dashboard also shows a break the wearer has ended for as long as it has
// not heard of the end. The second look therefore waits until the broker has
// taken the box's LOCKED report (utils/lockedReport.h), and a little longer
// for the dashboard to act on it. A report that is never taken needs no second
// look: the box is off the broker then, and it reads its state after every
// new connection anyway.
//
// It is kept in RAM only, because a box that starts reads its state as well.
//
// No Arduino dependencies, so it is unit-tested natively. See
// test/test_second_look.
namespace secondLook {
    // On top of the minute, so that the read never lands on its last moment.
    constexpr uint32_t kAfterTheMinuteMs = 1000;
    // From the acknowledgement of the LOCKED report to the read.
    constexpr uint32_t kReportSettlesMs = 10 * 1000;
    // The longest wait. The minute is measured on the box's clock, which can
    // have been set back since the break.
    constexpr uint32_t kLongestWaitMs = 60 * 60 * 1000;
}  // namespace secondLook

class SecondLook {
  public:
    // Any task: a break was let go by, and the minute it fell into lasts for
    // another `leftMs`. A later one replaces it.
    void want(uint32_t nowMs, uint64_t leftMs) {
        const uint32_t wait =
            leftMs > secondLook::kLongestWaitMs
                ? secondLook::kLongestWaitMs
                : static_cast<uint32_t>(leftMs) + secondLook::kAfterTheMinuteMs;
        at_.store(kWanted | static_cast<uint32_t>(nowMs + wait),
                  std::memory_order_release);
    }

    // Everything below is for the one task that runs the state read, on each
    // of its passes.

    bool wanted() const {
        return at_.load(std::memory_order_acquire) != 0;
    }

    // Whether to read the state now. True once for each break noted.
    // `reportUnheard`: the broker has not taken the LOCKED report yet.
    bool due(uint32_t nowMs, bool reportUnheard) {
        uint64_t at = at_.load(std::memory_order_acquire);
        if (at == 0) {
            waitsForReport_ = false;
            return false;
        }
        if (reportUnheard) {
            waitsForReport_ = true;
            unheardAtMs_ = nowMs;
            return false;
        }
        // Signed differences stay correct when millis() starts over.
        if (static_cast<int32_t>(nowMs - static_cast<uint32_t>(at)) < 0)
            return false;
        if (waitsForReport_ &&
            nowMs - unheardAtMs_ < secondLook::kReportSettlesMs)
            return false;
        // One noted at this very moment keeps its own time.
        if (!at_.compare_exchange_strong(at, 0, std::memory_order_acq_rel))
            return false;
        waitsForReport_ = false;
        return true;
    }

  private:
    static constexpr uint64_t kWanted = 1ULL << 32;

    // When to look, in millis(), with kWanted set; 0 when nothing is noted.
    std::atomic<uint64_t> at_{0};
    // When the LOCKED report was last seen without its acknowledgement.
    bool waitsForReport_ = false;
    uint32_t unheardAtMs_ = 0;
};

#endif  // LOCKBOX_SECOND_LOOK_H

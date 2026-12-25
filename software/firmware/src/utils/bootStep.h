#ifndef LOCKBOX_BOOT_STEP_H
#define LOCKBOX_BOOT_STEP_H

#include <atomic>
#include <cstdint>

// The steps of a start (Wi-Fi, update check, clock, sign-in, pairing check,
// session read) each run on a task of their own, with a stack of 4 to 10 KB
// of internal RAM. A step ends by sending Done or Error from its own task,
// and the page that event leads to asks for the next step's task in its
// entry action, which is still running on the stack of the step that is
// ending. Created there, the new task's stack was taken while the old one was
// still held: two stacks at every handover, and three or four when a step
// ends at once (offline, every step does), because a deleted task's stack is
// only given back by the idle task. On the emulator the start cost 23 to
// 38 KB of free internal RAM that way, at the moment TLS and the MQTT client
// need it most.
//
// So an entry action only asks for its step (`ask`), and the delay task
// starts it a moment later (`take`): the task that asked has ended and the
// idle task has given its stack back, and the new stack goes into the same
// block. `kSettleMs` is that moment. The delay task looks every 100 ms, so a
// step starts 30 to 130 ms after it was asked for.
namespace bootStep {

enum class Step : uint8_t {
    NONE = 0,
    WIFI_CHECK,
    WIFI_CONNECT,
    UPDATE_CHECK,
    CLOCK_SYNC,
    MQTT_CONNECT,
    PAIRING_CHECK,
    SESSION_SYNC,
    // Not a step of a start, but the same handover: the install task of the
    // Updating page, asked for once a check has staged a verified release:
    // the start's check, or the page's own as it ends (LKBX::startUpdate,
    // LKBX::runUpdateCheck). Its 26.5 KB stack is the largest the firmware
    // creates, so it is taken once the check's stack has come back.
    UPDATE_INSTALL,
};

constexpr uint32_t kSettleMs = 30;

// One step waits at a time: a start runs its steps in a row, and a step
// asked for while another still waits belongs to a page the box has already
// left, so the newer one replaces it. Asked from whichever task enters the
// page, taken by the delay task.
class Handover {
   public:
    void ask(Step step, uint32_t nowMs) {
        waiting.store(pack(step, nowMs), std::memory_order_release);
    }

    // The step to start now, or NONE while none waits or the one that waits
    // was asked for less than kSettleMs ago. A step is handed out once.
    Step take(uint32_t nowMs) {
        uint32_t seen = waiting.load(std::memory_order_acquire);
        const Step step = stepOf(seen);
        if (step == Step::NONE) return Step::NONE;
        if (age(seen, nowMs) < kSettleMs) return Step::NONE;
        // Another step asked for since the look takes this one's place and
        // waits its own moment.
        if (!waiting.compare_exchange_strong(seen, 0,
                                             std::memory_order_acq_rel)) {
            return Step::NONE;
        }
        return step;
    }

    bool isWaiting() const {
        return stepOf(waiting.load(std::memory_order_acquire)) != Step::NONE;
    }

   private:
    // The step in the top byte, when it was asked for in the other three
    // (milliseconds, wrapping every 4.6 hours: far longer than a step waits).
    static constexpr uint32_t kTimeMask = 0x00FFFFFFu;
    static uint32_t pack(Step step, uint32_t nowMs) {
        return (static_cast<uint32_t>(step) << 24) | (nowMs & kTimeMask);
    }
    static Step stepOf(uint32_t packed) {
        return static_cast<Step>(packed >> 24);
    }
    static uint32_t age(uint32_t packed, uint32_t nowMs) {
        return ((nowMs & kTimeMask) - (packed & kTimeMask)) & kTimeMask;
    }

    std::atomic<uint32_t> waiting{0};
};

}  // namespace bootStep

#endif  // LOCKBOX_BOOT_STEP_H

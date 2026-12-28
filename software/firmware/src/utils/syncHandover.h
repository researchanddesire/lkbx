#ifndef LOCKBOX_SYNC_HANDOVER_H
#define LOCKBOX_SYNC_HANDOVER_H

#include <atomic>
#include <cstdint>
#include <cstring>

#include "syncEffect.h"

// What a message from the dashboard makes the box do, handed from the MQTT
// task to the delay task.
//
// Two locks meet where a message arrives, and each is waited for without a
// limit:
//  - The MQTT client holds a lock of its own while it hands a message over
//    (esp_mqtt_task in ESP-IDF's mqtt_client.c), and every report of the box
//    waits for that lock (esp_mqtt_client_enqueue).
//  - The state machine holds its lock for a whole step, from the first
//    movement of the paddle to the report at the end (RecusiveMutex.h).
//
// The message handler used to send its events to the state machine itself, so
// it waited for the second lock with the first one in its hand. A break on a
// Chaster session takes them the other way round: the delay task gets the
// answer to the box's question, holds the state machine while the paddle
// opens, and then reports the break. The dashboard's message about the same
// break arrives in that very second or two, and from then on each waited for
// the other. The box stood open, took no press any more and was offline until
// somebody cut its power: 9 of 136 such breaks in a month (rad-app#4124).
//
// So whoever holds the MQTT client's lock never waits for the state machine.
// The handler stores what a message says and puts down the step that follows
// from it; the delay task carries the step out on its next pass, as it does
// for a state it has read over HTTPS (LKBX::serviceSyncHandover).
//
// A step carries nothing with it: it goes by the session that is stored when
// it is carried out. So the same step twice in a row waits only once, and a
// break that is over by then opens nothing (breakStillStands).
//
// No Arduino dependencies, so it is unit-tested natively. See
// test/test_sync_handover.
class SyncHandover {
  public:
    // How many steps can wait. The delay task takes one every 100 ms and is
    // held up for a few seconds at most, while the paddle moves.
    static constexpr int kPlaces = 8;

    // The MQTT task: `step` is to be carried out, after the ones that wait
    // already. False when all places were taken: the oldest step is gone
    // then, because the newest is the one that fits the stored session.
    bool put(SyncEffect step) {
        if (step == SyncEffect::NONE) return true;
        const uint32_t place = static_cast<uint32_t>(step);
        uint32_t seen = waiting_.load(std::memory_order_relaxed);
        do {
            if ((seen & kPlaceMask) == place) return true;
        } while (!waiting_.compare_exchange_weak(
            seen, (seen << kPlaceBits) | place, std::memory_order_release,
            std::memory_order_relaxed));
        return (seen >> kOldestShift) == 0;
    }

    // The delay task: the step that waits longest, or NONE. It is handed out
    // once.
    SyncEffect take() {
        uint32_t seen = waiting_.load(std::memory_order_acquire);
        while (seen != 0) {
            int shift = kOldestShift;
            while ((seen >> shift) == 0) shift -= kPlaceBits;
            if (waiting_.compare_exchange_weak(
                    seen, seen & ~(kPlaceMask << shift),
                    std::memory_order_acq_rel, std::memory_order_acquire)) {
                return static_cast<SyncEffect>(seen >> shift);
            }
        }
        return SyncEffect::NONE;
    }

    // The MQTT task: the dashboard asks for a restart (the box was unpaired).
    void askRestart() { restart_.store(true, std::memory_order_release); }

    // The delay task: whether to restart now. Never before the steps that
    // wait: a dashboard that unpairs a box ends its session with a message
    // just before, and a restart in between would leave the paddle closed on
    // a box that holds no lock any more.
    bool restartDue() const {
        return restart_.load(std::memory_order_acquire) &&
               waiting_.load(std::memory_order_acquire) == 0;
    }

  private:
    // Eight places of four bits, the newest step in the lowest: a new step
    // moves the others up, and the oldest of a full row falls out.
    static constexpr int kPlaceBits = 4;
    static constexpr uint32_t kPlaceMask = 0xFu;
    static constexpr int kOldestShift = kPlaceBits * (kPlaces - 1);
    static_assert(kPlaceBits * kPlaces == 32, "the places fill one word");
    static_assert(static_cast<uint32_t>(SyncEffect::BREAK) <= kPlaceMask,
                  "a step fits its place");

    std::atomic<uint32_t> waiting_{0};
    std::atomic<bool> restart_{false};
};

// Whether a break that waited may still open the box, by the state that is
// stored now. The wearer can have ended the break in the meantime, or a later
// message can have said "locked" or ended the session.
inline bool breakStillStands(const char* storedState) {
    return strcmp(storedState, "break") == 0 ||
           strcmp(storedState, "break_ending") == 0;
}

#endif  // LOCKBOX_SYNC_HANDOVER_H

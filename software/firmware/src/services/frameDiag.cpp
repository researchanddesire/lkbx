#ifdef LKBX_MEM_DIAG

#include "frameDiag.h"

#include <esp_timer.h>
#include <freertos/FreeRTOS.h>

namespace frameDiag {
namespace {

// A longer gap is a page at rest, not a slow frame.
constexpr int64_t kRestUs = 1000000;

struct Slot {
    Counts counts;
    int64_t lastUs;  // 0: nothing sent yet
};

// Everything below is read and written under `lock`.
Slot slots[static_cast<size_t>(Part::COUNT)];
int64_t pressedUs = 0;
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;

Slot &slotOf(Part part) { return slots[static_cast<size_t>(part)]; }

// The parts a press is answered with.
bool answersPress(Part part) {
    return part == Part::PAGE || part == Part::MENU || part == Part::DIAL ||
           part == Part::LOCK_ANIMATION;
}

void add(Counts &counts, uint32_t composeUs, uint32_t flushUs) {
    counts.pictures++;
    counts.composeUs += composeUs;
    counts.flushUs += flushUs;
    const uint32_t whole = composeUs + flushUs;
    if (whole > counts.longestUs) counts.longestUs = whole;
}

}  // namespace

const char *name(Part part) {
    switch (part) {
        case Part::PAGE: return "page";
        case Part::MENU: return "menu";
        case Part::DIAL: return "dial";
        case Part::COUNTDOWN: return "countdown";
        case Part::BREAK_TIME: return "break";
        case Part::LOCK_ANIMATION: return "lock";
        case Part::SPINNER: return "spinner";
        case Part::STATUS_BAR: return "status";
        case Part::PRESS: return "press";
        default: return "?";
    }
}

void sent(Part part, uint32_t composeUs, uint32_t flushUs) {
    const int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&lock);
    Slot &slot = slotOf(part);
    add(slot.counts, composeUs, flushUs);
    const int64_t gap = now - slot.lastUs;
    if (slot.lastUs != 0 && gap < kRestUs) {
        slot.counts.intervals++;
        slot.counts.movingMs += static_cast<uint32_t>((gap + 500) / 1000);
    }
    slot.lastUs = now;
    if (pressedUs != 0 && answersPress(part)) {
        add(slotOf(Part::PRESS).counts, 0,
            static_cast<uint32_t>(now - pressedUs));
        pressedUs = 0;
    }
    portEXIT_CRITICAL(&lock);
}

void busy(Part part) {
    portENTER_CRITICAL(&lock);
    slotOf(part).counts.busy++;
    portEXIT_CRITICAL(&lock);
}

void pressed() {
    const int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&lock);
    pressedUs = now;
    portEXIT_CRITICAL(&lock);
}

bool take(Part part, Counts &counts) {
    portENTER_CRITICAL(&lock);
    Slot &slot = slotOf(part);
    counts = slot.counts;
    slot.counts = Counts{};
    portEXIT_CRITICAL(&lock);
    return counts.pictures != 0 || counts.busy != 0;
}

Picture::Picture(Part part)
    : part_(part), startedUs_(esp_timer_get_time()), composedUs_(startedUs_) {}

void Picture::composed() { composedUs_ = esp_timer_get_time(); }

Picture::~Picture() {
    if (outcome_ == Outcome::NONE) return;
    if (outcome_ == Outcome::BUSY) {
        busy(part_);
        return;
    }
    sent(part_, static_cast<uint32_t>(composedUs_ - startedUs_),
         static_cast<uint32_t>(esp_timer_get_time() - composedUs_));
}

}  // namespace frameDiag

#endif  // LKBX_MEM_DIAG

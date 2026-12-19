#ifndef LOCKBOX_COUNTDOWN_FRAME_H
#define LOCKBOX_COUNTDOWN_FRAME_H

#include <cstddef>
#include <cstdint>

// The countdown task (LKBX::runUnlockTimer) works out the time line of the
// locked pages ten times a second, so that it follows a freeze, added time
// and the deadline closely. What it works out changes once a second at most,
// and not at all for a hidden timer or a notice. The band is 320 x 48 pixels,
// sent to the display one pixel at a time: drawn on every pass it kept the
// task busy for most of each 100 ms and held the display for as long, which
// is why pages entered from other tasks found the display busy
// (rad-app#3417).
//
// So the band goes to the screen only when it differs from the one that is
// there. `fingerprint` stands for a band: its pixels, where it starts and how
// many rows of it are shown. A page that is drawn again wipes the band; the
// countdown learns that from the count of page clears (utils/clearDisplay.h)
// and from the display version (freezeDisplayVersion), not from here.
namespace countdownFrame {

// FNV-1a over the rows that are shown, then the band's top and height.
inline uint32_t fingerprint(const uint8_t *rows, size_t bytes, int top,
                            int height) {
    uint32_t hash = 2166136261u;
    auto mix = [&hash](uint8_t byte) {
        hash ^= byte;
        hash *= 16777619u;
    };
    if (rows != nullptr) {
        for (size_t index = 0; index < bytes; index++) mix(rows[index]);
    }
    auto mixNumber = [&mix](int value) {
        for (int shift = 0; shift < 32; shift += 8) {
            mix(static_cast<uint8_t>(static_cast<uint32_t>(value) >> shift));
        }
    };
    mixNumber(top);
    mixNumber(height);
    return hash;
}

// Bytes of a 1-bit canvas `width` pixels wide that hold its top `height` rows.
constexpr size_t rowBytes(int width, int height) {
    return static_cast<size_t>((width + 7) / 8) * static_cast<size_t>(height);
}

}  // namespace countdownFrame

#endif  // LOCKBOX_COUNTDOWN_FRAME_H

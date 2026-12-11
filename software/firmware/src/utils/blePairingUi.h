#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>

// What the Bluetooth pairing pages show (Settings > Bluetooth Pairing, and the
// welcome page during first setup). rad-ble reports the pairing on the NimBLE
// host task (the code to show, the result, the window opening and closing);
// those callbacks only record it here. The delay task takes the change and
// draws it (LKBX::serviceBlePairing), so nothing is drawn on the host task.
namespace blePairing {

enum class Phase : std::uint8_t {
    // The window is open and no phone or computer has asked to pair yet.
    waiting,
    // A client asked to pair: the code is on screen.
    code,
    // The client typed the code. The window closed after this one pairing.
    paired,
    // The code was wrong, the client cancelled or the pairing was not
    // authenticated. The window stays open for another try.
    failed,
    // The window ran out (or was closed) before anything paired.
    closed,
};

// The longest the code takes on screen: "123 456" and its terminator.
inline constexpr std::size_t kCodeTextBytes = 8;

// The six digits, zero-padded and split in two for reading aloud.
inline void formatCode(std::uint32_t code, char (&out)[kCodeTextBytes]) {
    const auto value = static_cast<unsigned long>(code % 1000000UL);
    std::snprintf(out, sizeof(out), "%03lu %03lu", value / 1000UL,
                  value % 1000UL);
}

class Ui {
  public:
    // A pairing page opened the window: start over and draw it.
    void reset() {
        code_.store(0, std::memory_order_relaxed);
        phase_.store(static_cast<std::uint8_t>(Phase::waiting),
                     std::memory_order_relaxed);
        dirty_.store(true, std::memory_order_release);
    }

    void onCode(std::uint32_t code) {
        code_.store(code, std::memory_order_relaxed);
        set(Phase::code);
    }

    void onFinished(bool paired) { set(paired ? Phase::paired : Phase::failed); }

    // A window that closes after a pairing keeps showing that it paired.
    void onWindow(bool open) {
        if (open) return;
        auto current = phase_.load(std::memory_order_relaxed);
        while (current != static_cast<std::uint8_t>(Phase::paired) &&
               current != static_cast<std::uint8_t>(Phase::closed)) {
            if (phase_.compare_exchange_weak(
                    current, static_cast<std::uint8_t>(Phase::closed),
                    std::memory_order_relaxed)) {
                dirty_.store(true, std::memory_order_release);
                return;
            }
        }
    }

    Phase phase() const {
        return static_cast<Phase>(phase_.load(std::memory_order_relaxed));
    }

    std::uint32_t code() const { return code_.load(std::memory_order_relaxed); }

    // The change to draw since the last call, if there is one.
    bool take(Phase &phase, std::uint32_t &code) {
        if (!dirty_.exchange(false, std::memory_order_acq_rel)) return false;
        phase = this->phase();
        code = code_.load(std::memory_order_relaxed);
        return true;
    }

  private:
    void set(Phase phase) {
        phase_.store(static_cast<std::uint8_t>(phase),
                     std::memory_order_relaxed);
        dirty_.store(true, std::memory_order_release);
    }

    std::atomic<std::uint8_t> phase_{static_cast<std::uint8_t>(Phase::closed)};
    std::atomic<std::uint32_t> code_{0};
    std::atomic<bool> dirty_{false};
};

// The welcome page keeps a window open for as long as it is shown, until one
// client has paired: first setup has no menu to open one from, and the box
// shows that page only before it has been set up. Each window still closes
// after one pairing, so a second client needs the Settings page.
inline bool welcomeReopensWindow(bool windowOpen, Phase phase) {
    return !windowOpen && phase != Phase::paired;
}

// A window stays open only while a page that opens one is on screen, whatever
// event takes the box away from it. The delay task closes a window that has
// outlived its page (LKBX::serviceBlePairing). An exit action would do the
// same, but the first on_exit in the table makes the state machine keep a
// name for on_exit with every event: about 2 KB of internal RAM.
inline bool closesStrayWindow(bool windowOpen, bool onPairingPage) {
    return windowOpen && !onPairingPage;
}

}  // namespace blePairing

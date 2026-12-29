#ifndef LOCKBOX_VERSION_TRIAL_H
#define LOCKBOX_VERSION_TRIAL_H

#include <cstdint>

// Whether a version that an update has just put on the box stays, or the one
// before it comes back (rad-app#4121).
//
// An update over Wi-Fi leaves the version that installed it whole in the other
// program slot. So the new one is on trial for its first two minutes in one
// go: when it crashes three times before it has had them, the box starts the
// version before again. Only crashes count. A box that is switched off, falls
// asleep or runs out of battery says nothing about its firmware.
//
// This is done by the new version itself, first thing in every start, because
// an update never changes the boot loader of a box that is already sold. What
// it can't help with is a version that crashes before setup(), which it does
// on every box, the Test Rig's included.
//
// No Arduino and no flash in here: services/newVersion.cpp stores the note and
// switches the programs, test_version_trial plays the rules.
class VersionTrial {
   public:
    static constexpr uint32_t kCrashes = 3;
    static constexpr uint32_t kSettledMs = 2 * 60 * 1000;

    // What outlasts a restart and a loss of power. Stored as it is, in one
    // write; all zero while nothing is stored. A program is known by a part of
    // its own checksum, 0 for none.
    struct Note {
        uint64_t settled = 0;  // the last one that was fine on this box
        uint64_t tried = 0;    // the one on trial
        uint64_t bad = 0;      // the one the box must not go to
        uint64_t crashes = 0;  // of the one on trial
    };
    static_assert(sizeof(Note) == 32, "the note is stored as it is");

    struct Start {
        uint64_t program = 0;  // the one that runs
        uint64_t other = 0;    // the one in the other slot
        // An update put the running one here, so the other one installed it. A
        // program written by cable knows nothing about the other slot.
        bool byUpdate = false;
        // The last run ended in a crash or in a watchdog's restart.
        bool crashed = false;
    };

    enum class Act : uint8_t {
        NOTHING,
        STORE,    // the note has changed
        GO_BACK,  // to the other program: see sentBack() and staysHere()
    };

    VersionTrial() = default;
    explicit VersionTrial(const Note& stored) : note_(stored) {}

    // First thing in every start.
    Act begin(const Start& start) {
        program_ = start.program;
        other_ = start.other;
        onTrial_ = start.byUpdate && program_ != 0 && other_ != 0 &&
                   program_ != other_ && program_ != note_.settled &&
                   other_ != note_.bad;
        if (!onTrial_) return Act::NOTHING;
        if (note_.tried != program_) {
            // Its first start here. What ended before it was another program.
            note_.tried = program_;
            note_.crashes = 0;
            return Act::STORE;
        }
        if (start.crashed) ++note_.crashes;
        if (note_.crashes >= kCrashes) return Act::GO_BACK;
        return start.crashed ? Act::STORE : Act::NOTHING;
    }

    // The two ends of GO_BACK. The note of sentBack() is stored before the
    // programs are switched: without it, two that both crash would take turns.
    // Installed again by hand, the same version gets a new trial.
    void sentBack() { end(program_); }
    // The other program is damaged, so the box goes on with this one.
    void staysHere() { end(other_); }

    // The box restarts itself because the start failed: as good as a crash.
    // True when the note has changed.
    bool startFailed() {
        if (!onTrial_) return false;
        ++note_.crashes;
        return true;
    }

    // It has run for kSettledMs, or it has installed an update, after which it
    // is the version to come back to. True when the note has changed.
    bool settle() {
        onTrial_ = false;
        if (program_ == 0 || note_.settled == program_) return false;
        note_ = Note();
        note_.settled = program_;
        return true;
    }

    // The box may still go back to the version before.
    bool onTrial() const { return onTrial_; }
    // The version in the other slot was sent back.
    bool otherWasBad() const { return other_ != 0 && other_ == note_.bad; }

    const Note& note() const { return note_; }

   private:
    void end(uint64_t bad) {
        onTrial_ = false;
        note_.tried = 0;
        note_.crashes = 0;
        note_.bad = bad;
    }

    Note note_;
    uint64_t program_ = 0;
    uint64_t other_ = 0;
    bool onTrial_ = false;
};

#endif  // LOCKBOX_VERSION_TRIAL_H

#include <cstdint>
#include <random>
#include <vector>

#include "../../src/utils/versionTrial.h"
#include "unity.h"

// A version that keeps crashing in its first two minutes makes room for the
// one that installed it (rad-app#4121).

namespace {
    using Act = VersionTrial::Act;

    // What a version does on this box.
    struct Program {
        uint64_t id = 0;
        bool hasTrial = true;       // versions up to 2.0.9 have none
        int crashAfterSeconds = 0;  // 0: never
    };

    // The two program slots, what the boot loader reads, and the note. The
    // steps are those of services/newVersion.cpp, which
    // software/scripts/test_new_version.py reads from the source.
    struct Box {
        Program slots[2];
        uint32_t sequence = 1;  // odd: the first slot runs, as written by cable
        VersionTrial::Note flash;
        bool canStore = true;
        bool otherIsDamaged = false;
        int storesLeft = -1;  // then the power goes, -1: never

        // Of the run that has just ended.
        bool crashed = false;
        int starts = 0;
        int stores = 0;

        const Program& running() const { return slots[(sequence - 1) % 2]; }
        Program& other() { return slots[sequence % 2]; }

        void byCable(const Program& program) {
            slots[0] = program;
            sequence = 1;
            crashed = false;
        }

        struct PowerGone {};

        bool store(const VersionTrial& trial) {
            if (!canStore) return false;
            if (storesLeft == 0) throw PowerGone();
            if (storesLeft > 0) --storesLeft;
            flash = trial.note();
            ++stores;
            return true;
        }

        VersionTrial::Start start() {
            VersionTrial::Start start;
            start.program = running().id;
            start.other = other().id;
            start.byUpdate = sequence > 1;
            start.crashed = crashed;
            return start;
        }

        // One start that lasts `seconds`, less when the version crashes before.
        // True when it was on trial and can still go back at its end.
        bool run(int seconds) {
            ++starts;
            const Program program = running();
            const int crash = program.crashAfterSeconds;
            const bool crashes = crash != 0 && crash <= seconds;
            bool onTrial = false;
            if (program.hasTrial) {
                VersionTrial trial(flash);
                const Act act = trial.begin(start());
                if (act == Act::GO_BACK) {
                    const VersionTrial before = trial;
                    trial.sentBack();
                    if (!store(trial)) {
                        trial = before;
                    } else if (!otherIsDamaged) {
                        ++sequence;
                        crashed = false;
                        return false;
                    } else {
                        trial = before;
                        trial.staysHere();
                        store(trial);
                    }
                } else if (act == Act::STORE) {
                    store(trial);
                }
                const int lasts = crashes ? crash : seconds;
                if (trial.onTrial() &&
                    lasts * 1000U >= VersionTrial::kSettledMs) {
                    trial.settle();
                    store(trial);
                }
                onTrial = trial.onTrial();
            }
            crashed = crashes;
            return onTrial;
        }

        void crashLoop(int times) {
            for (int i = 0; i < times; ++i) run(3600);
        }

        // Over Wi-Fi, by the version that runs.
        void update(const Program& program) {
            if (running().hasTrial) {
                VersionTrial trial(flash);
                trial.begin(start());
                if (trial.settle()) store(trial);
            }
            other() = program;
            otherIsDamaged = false;
            ++sequence;
            crashed = false;
        }
    };

    constexpr Program kOld{0x209, false, 0};
    constexpr Program kGood{0x210, true, 0};
    constexpr Program kNewer{0x211, true, 0};
    constexpr Program kCrashes{0x666, true, 1};
    constexpr Program kCrashesLater{0x667, true, 90};
}  // namespace

void setUp() {}
void tearDown() {}

void test_the_first_version_with_this_goes_back_to_one_without() {
    Box box;
    box.byCable(kOld);
    box.update(kCrashes);
    box.crashLoop(3);
    TEST_ASSERT_EQUAL_UINT64(kCrashes.id, box.running().id);
    box.run(3600);  // counts the third crash and goes back
    TEST_ASSERT_EQUAL_UINT64(kOld.id, box.running().id);
    TEST_ASSERT_EQUAL_INT(4, box.starts);
    box.crashLoop(3);
    TEST_ASSERT_EQUAL_UINT64(kOld.id, box.running().id);
}

void test_a_version_that_comes_back_is_not_on_trial_itself() {
    Box box;
    box.byCable(kOld);
    box.update(kGood);
    TEST_ASSERT_FALSE(box.run(120));
    box.update(kCrashesLater);
    TEST_ASSERT_TRUE(box.run(60));
    box.crashLoop(4);
    TEST_ASSERT_EQUAL_UINT64(kGood.id, box.running().id);
    // Whatever it does now, it never starts the bad one again.
    box.slots[0].crashAfterSeconds = box.slots[1].crashAfterSeconds = 1;
    const int stores = box.stores;
    box.crashLoop(20);
    TEST_ASSERT_EQUAL_UINT64(kGood.id, box.running().id);
    TEST_ASSERT_EQUAL_INT(stores, box.stores);
}

void test_a_good_version_stays_and_then_writes_nothing() {
    Box box;
    box.byCable(kOld);
    box.update(kGood);
    TEST_ASSERT_TRUE(box.run(119));
    TEST_ASSERT_EQUAL_INT(1, box.stores);
    TEST_ASSERT_FALSE(box.run(120));
    TEST_ASSERT_EQUAL_INT(2, box.stores);
    box.slots[1].crashAfterSeconds = 1;  // for a reason that is not its own
    box.crashLoop(20);
    TEST_ASSERT_EQUAL_UINT64(kGood.id, box.running().id);
    TEST_ASSERT_EQUAL_INT(2, box.stores);
}

void test_only_crashes_count() {
    Box box;
    box.byCable(kOld);
    box.update(kGood);
    // Pulled plugs, an empty battery, sleep.
    for (int i = 0; i < 50; ++i) TEST_ASSERT_TRUE(box.run(5));
    TEST_ASSERT_EQUAL_UINT64(kGood.id, box.running().id);
    TEST_ASSERT_EQUAL_INT(1, box.stores);
}

void test_crashes_add_up_over_starts_that_end_otherwise() {
    Box box;
    box.byCable(kOld);
    box.update(kCrashesLater);
    for (int i = 0; i < 3; ++i) {
        TEST_ASSERT_EQUAL_UINT64(kCrashesLater.id, box.running().id);
        box.run(3600);  // crashes after 90 s
        box.run(30);    // switched off
    }
    TEST_ASSERT_EQUAL_UINT64(kOld.id, box.running().id);
}

void test_a_crash_after_the_trial_changes_nothing() {
    Box box;
    box.byCable(kOld);
    Program program = kGood;
    program.crashAfterSeconds = 121;
    box.update(program);
    box.crashLoop(20);
    TEST_ASSERT_EQUAL_UINT64(program.id, box.running().id);
}

void test_a_version_written_by_cable_never_goes_to_the_other_slot() {
    Box box;
    box.slots[1] = kOld;  // left from years ago
    box.byCable(kCrashes);
    box.crashLoop(20);
    TEST_ASSERT_EQUAL_UINT64(kCrashes.id, box.running().id);
    TEST_ASSERT_EQUAL_INT(0, box.stores);
}

void test_a_damaged_version_before_is_tried_once() {
    Box box;
    box.byCable(kOld);
    box.update(kCrashes);
    box.otherIsDamaged = true;
    box.crashLoop(4);
    TEST_ASSERT_EQUAL_UINT64(kCrashes.id, box.running().id);
    const int stores = box.stores;
    box.crashLoop(20);
    TEST_ASSERT_EQUAL_UINT64(kCrashes.id, box.running().id);
    TEST_ASSERT_EQUAL_INT(stores, box.stores);
}

void test_the_same_version_installed_again_gets_a_new_trial() {
    for (const Program& before : {kOld, kGood}) {
        Box box;
        box.byCable(before);
        box.update(kCrashes);
        box.crashLoop(4);
        TEST_ASSERT_EQUAL_UINT64(before.id, box.running().id);
        box.update(kCrashes);
        box.crashLoop(3);
        TEST_ASSERT_EQUAL_UINT64(kCrashes.id, box.running().id);
        box.run(3600);
        TEST_ASSERT_EQUAL_UINT64(before.id, box.running().id);
    }
}

void test_a_version_that_installs_the_next_one_at_once_is_the_way_back() {
    Box box;
    box.byCable(kOld);
    box.update(kGood);
    TEST_ASSERT_TRUE(box.run(20));
    box.update(kCrashes);
    box.crashLoop(4);
    TEST_ASSERT_EQUAL_UINT64(kGood.id, box.running().id);
    // It has come through its trial with that.
    TEST_ASSERT_FALSE(box.run(5));
}

void test_an_older_version_sent_from_the_admin_page_is_on_trial_too() {
    Box box;
    box.byCable(kOld);
    box.update(kNewer);
    box.run(300);
    Program older = kGood;
    older.crashAfterSeconds = 10;
    box.update(older);
    box.crashLoop(4);
    TEST_ASSERT_EQUAL_UINT64(kNewer.id, box.running().id);
}

void test_without_room_for_the_note_the_box_stays_where_it_is() {
    Box box;
    box.byCable(kOld);
    box.update(kCrashes);
    box.canStore = false;
    box.crashLoop(20);
    TEST_ASSERT_EQUAL_UINT64(kCrashes.id, box.running().id);
    // Room for the crashes, none for the note that sends it back.
    box.canStore = true;
    box.crashLoop(3);
    box.canStore = false;
    box.crashLoop(20);
    TEST_ASSERT_EQUAL_UINT64(kCrashes.id, box.running().id);
    box.canStore = true;
    box.run(3600);
    TEST_ASSERT_EQUAL_UINT64(kOld.id, box.running().id);
}

void test_the_power_may_go_at_every_write() {
    for (int at = 0; at < 4; ++at) {
        Box box;
        box.byCable(kOld);
        box.update(kCrashes);
        box.storesLeft = at;
        try {
            box.crashLoop(4);
        } catch (const Box::PowerGone&) {
        }
        box.storesLeft = -1;
        box.crashed = false;
        // One start more than without it, or a whole new trial at the most.
        int starts = 0;
        while (box.running().id != kOld.id && starts < 20) {
            box.run(3600);
            ++starts;
        }
        TEST_ASSERT_LESS_OR_EQUAL_INT(4, starts);
        TEST_ASSERT_EQUAL_UINT64(kOld.id, box.running().id);
    }
}

void test_a_start_that_fails_without_a_crash_counts() {
    Box box;
    box.byCable(kOld);
    box.update(kGood);
    for (uint32_t i = 0; i < VersionTrial::kCrashes; ++i) {
        VersionTrial trial(box.flash);
        TEST_ASSERT_TRUE(Act::GO_BACK != trial.begin(box.start()));
        TEST_ASSERT_TRUE(trial.startFailed());
        box.store(trial);
    }
    box.run(5);
    TEST_ASSERT_EQUAL_UINT64(kOld.id, box.running().id);

    Box settled;
    settled.byCable(kGood);
    VersionTrial trial(settled.flash);
    trial.begin(settled.start());
    TEST_ASSERT_FALSE(trial.startFailed());
}

void test_one_slot_or_the_same_version_twice_has_no_way_back() {
    for (const uint64_t other : {uint64_t{0}, kCrashes.id}) {
        Box box;
        box.byCable(kOld);
        box.update(kCrashes);
        box.other().id = other;
        box.crashLoop(20);
        TEST_ASSERT_EQUAL_UINT64(kCrashes.id, box.running().id);
    }
}

// Any order of updates, crashes, pulled plugs and full flash: a box that has a
// version that runs never ends in one that doesn't, and it never takes turns.
void test_any_order_ends_in_a_version_that_runs() {
    std::mt19937 random(4121);
    const auto one = [&random](int in) {
        return static_cast<int>(random() % static_cast<unsigned>(in)) == 0;
    };
    for (int round = 0; round < 20000; ++round) {
        Box box;
        Program first = one(2) ? kOld : kGood;
        box.byCable(first);
        uint64_t next = 0x1000;
        for (int step = 0; step < 12; ++step) {
            box.canStore = !one(10);
            if (box.running().crashAfterSeconds == 0 && one(3)) {
                Program program;
                program.id = one(4) && box.other().id != 0 ? box.other().id : next++;
                program.hasTrial = true;
                program.crashAfterSeconds =
                    program.id == box.other().id
                        ? box.other().crashAfterSeconds
                        : (one(2) ? 1 + static_cast<int>(random() % 119) : 0);
                box.update(program);
            } else {
                box.run(one(2) ? 3600 : 1 + static_cast<int>(random() % 119));
            }
        }
        box.canStore = true;
        for (int i = 0; i < 5; ++i) box.run(3600);
        TEST_ASSERT_EQUAL_INT(0, box.running().crashAfterSeconds);
        const uint64_t ends = box.running().id;
        const int stores = box.stores;
        for (int i = 0; i < 10; ++i) box.run(3600);
        TEST_ASSERT_EQUAL_UINT64(ends, box.running().id);
        TEST_ASSERT_EQUAL_INT(stores, box.stores);
    }
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_the_first_version_with_this_goes_back_to_one_without);
    RUN_TEST(test_a_version_that_comes_back_is_not_on_trial_itself);
    RUN_TEST(test_a_good_version_stays_and_then_writes_nothing);
    RUN_TEST(test_only_crashes_count);
    RUN_TEST(test_crashes_add_up_over_starts_that_end_otherwise);
    RUN_TEST(test_a_crash_after_the_trial_changes_nothing);
    RUN_TEST(test_a_version_written_by_cable_never_goes_to_the_other_slot);
    RUN_TEST(test_a_damaged_version_before_is_tried_once);
    RUN_TEST(test_the_same_version_installed_again_gets_a_new_trial);
    RUN_TEST(test_a_version_that_installs_the_next_one_at_once_is_the_way_back);
    RUN_TEST(test_an_older_version_sent_from_the_admin_page_is_on_trial_too);
    RUN_TEST(test_without_room_for_the_note_the_box_stays_where_it_is);
    RUN_TEST(test_the_power_may_go_at_every_write);
    RUN_TEST(test_a_start_that_fails_without_a_crash_counts);
    RUN_TEST(test_one_slot_or_the_same_version_twice_has_no_way_back);
    RUN_TEST(test_any_order_ends_in_a_version_that_runs);
    return UNITY_END();
}

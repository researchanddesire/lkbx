#include <ArduinoJson.h>
#include <LockboxEventLog.h>
#include <unity.h>

#include <cstdint>
#include <cstring>
#include <map>
#include <string>

using namespace lockbox::events;

namespace {

// NVS as the log sees it: u64 values by key, a missing key reads as 0.
class FakeStore : public Store {
 public:
    bool read(const char* key, std::uint64_t& value) override {
        ++reads;
        if (failReads) return false;
        const auto found = values.find(key);
        value = found == values.end() ? 0 : found->second;
        return true;
    }
    bool write(const char* key, std::uint64_t value) override {
        if (failWritesTo == key || failAllWrites) return false;
        ++writes;
        values[key] = value;
        return true;
    }

    std::map<std::string, std::uint64_t> values;
    std::string failWritesTo;
    bool failAllWrites = false;
    bool failReads = false;
    int reads = 0;
    int writes = 0;
};

constexpr std::uint32_t kTime = 1764950400;  // 2025-12-05T16:00:00Z

EventLog loaded(FakeStore& store, std::uint16_t id = 0x1234) {
    EventLog log;
    TEST_ASSERT_TRUE(log.load(store, id));
    return log;
}

Outcome observe(EventLog& log, FakeStore& store, Observation observation,
                EventSource source = EventSource::button, std::uint32_t time = kTime,
                bool synced = true, Event* event = nullptr) {
    return log.observe(store, observation, source, time, synced, event);
}

std::string page(EventLog& log, FakeStore& store, std::uint32_t after = 0,
                 std::size_t limit = kPageMaxEvents, std::size_t size = kPageBytes) {
    char out[1024];
    TEST_ASSERT_TRUE(size <= sizeof(out));
    const std::size_t length = log.page(store, after, limit, out, size);
    TEST_ASSERT_EQUAL_size_t(std::strlen(out), length);
    return out;
}

}  // namespace

void setUp() {}
void tearDown() {}

// --- Encoding ---------------------------------------------------------------

void test_a_slot_keeps_every_field() {
    Event event;
    event.seq = 0x01ABCDEF;
    event.time = 0xFFFFFFFF;
    event.type = EventType::breakEnd;
    event.source = EventSource::timer;
    event.clockSynced = true;
    Event out;
    TEST_ASSERT_TRUE(decodeSlot(encodeSlot(event), event.seq, out));
    TEST_ASSERT_EQUAL_UINT32(event.seq, out.seq);
    TEST_ASSERT_EQUAL_UINT32(event.time, out.time);
    TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(EventType::breakEnd),
                            static_cast<std::uint8_t>(out.type));
    TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(EventSource::timer),
                            static_cast<std::uint8_t>(out.source));
    TEST_ASSERT_TRUE(out.clockSynced);

    event.clockSynced = false;
    event.time = 0;
    event.source = EventSource::unknown;
    event.type = EventType::lock;
    TEST_ASSERT_TRUE(decodeSlot(encodeSlot(event), event.seq, out));
    TEST_ASSERT_FALSE(out.clockSynced);
    TEST_ASSERT_EQUAL_UINT32(0, out.time);
}

// A slot read for event 40 still holds event 8 from the lap before: that is
// not event 40.
void test_a_slot_from_the_lap_before_is_not_the_event_asked_for() {
    Event event;
    event.seq = 8;
    event.type = EventType::unlock;
    const std::uint64_t raw = encodeSlot(event);
    Event out;
    TEST_ASSERT_TRUE(decodeSlot(raw, 8, out));
    TEST_ASSERT_FALSE(decodeSlot(raw, 8 + kCapacity, out));
    TEST_ASSERT_FALSE(decodeSlot(0, 8, out));
    TEST_ASSERT_FALSE(decodeSlot(raw, 0, out));
}

void test_a_damaged_slot_is_refused() {
    Event event;
    event.seq = 3;
    const std::uint64_t raw = encodeSlot(event);
    Event out;
    // Type 0 and types past the last one.
    TEST_ASSERT_FALSE(decodeSlot(raw & ~(0xFULL << 56), 3, out));
    TEST_ASSERT_FALSE(decodeSlot((raw & ~(0xFULL << 56)) | (7ULL << 56), 3, out));
    // Sources past the last one.
    TEST_ASSERT_FALSE(decodeSlot(raw | (5ULL << 60), 3, out));
}

void test_the_head_keeps_every_field_and_refuses_another_format() {
    Head head;
    head.newest = 0xFFFFFFFF;
    head.logId = 0xBEEF;
    head.phase = Phase::onBreak;
    Head out;
    TEST_ASSERT_TRUE(decodeHead(encodeHead(head), out));
    TEST_ASSERT_EQUAL_UINT32(head.newest, out.newest);
    TEST_ASSERT_EQUAL_UINT16(head.logId, out.logId);
    TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(Phase::onBreak),
                            static_cast<std::uint8_t>(out.phase));

    TEST_ASSERT_FALSE(decodeHead(0, out));
    const std::uint64_t raw = encodeHead(head);
    TEST_ASSERT_FALSE(decodeHead((raw & ~(0xFFULL << 56)) | (2ULL << 56), out));
    TEST_ASSERT_FALSE(decodeHead((raw & ~(0xFFULL << 48)) | (4ULL << 48), out));
    TEST_ASSERT_FALSE(decodeHead(raw & ~(0xFFFFULL << 32), out));
}

void test_slot_keys_cover_the_ring() {
    char key[4];
    slotKey(0, key);
    TEST_ASSERT_EQUAL_STRING("e00", key);
    slotKey(7, key);
    TEST_ASSERT_EQUAL_STRING("e07", key);
    slotKey(kCapacity - 1, key);
    TEST_ASSERT_EQUAL_STRING("e31", key);
    slotKey(kCapacity, key);
    TEST_ASSERT_EQUAL_STRING("e00", key);
    slotKey(UINT32_MAX, key);
    TEST_ASSERT_EQUAL_STRING("e31", key);
}

void test_names_on_the_wire() {
    TEST_ASSERT_EQUAL_STRING("lock", typeName(EventType::lock));
    TEST_ASSERT_EQUAL_STRING("timer_lock", typeName(EventType::timerLock));
    TEST_ASSERT_EQUAL_STRING("unlock", typeName(EventType::unlock));
    TEST_ASSERT_EQUAL_STRING("emergency", typeName(EventType::emergency));
    TEST_ASSERT_EQUAL_STRING("break_start", typeName(EventType::breakStart));
    TEST_ASSERT_EQUAL_STRING("break_end", typeName(EventType::breakEnd));
    TEST_ASSERT_EQUAL_STRING("unknown", sourceName(EventSource::unknown));
    TEST_ASSERT_EQUAL_STRING("button", sourceName(EventSource::button));
    TEST_ASSERT_EQUAL_STRING("ble", sourceName(EventSource::bluetooth));
    TEST_ASSERT_EQUAL_STRING("cloud", sourceName(EventSource::cloud));
    TEST_ASSERT_EQUAL_STRING("timer", sourceName(EventSource::timer));
}

// --- Decisions --------------------------------------------------------------

void test_moving_between_phases_is_an_event() {
    Decision d = decide(Phase::open, Observation::locked);
    TEST_ASSERT_TRUE(d.record);
    TEST_ASSERT_TRUE(d.type == EventType::lock);
    TEST_ASSERT_TRUE(d.next == Phase::locked);

    d = decide(Phase::open, Observation::timerLocked);
    TEST_ASSERT_TRUE(d.record);
    TEST_ASSERT_TRUE(d.type == EventType::timerLock);

    d = decide(Phase::locked, Observation::open);
    TEST_ASSERT_TRUE(d.record);
    TEST_ASSERT_TRUE(d.type == EventType::unlock);
    TEST_ASSERT_TRUE(d.next == Phase::open);

    d = decide(Phase::locked, Observation::breakStarted);
    TEST_ASSERT_TRUE(d.record);
    TEST_ASSERT_TRUE(d.type == EventType::breakStart);
    TEST_ASSERT_TRUE(d.next == Phase::onBreak);

    // Closed again after a break, timed session or not.
    d = decide(Phase::onBreak, Observation::timerLocked);
    TEST_ASSERT_TRUE(d.record);
    TEST_ASSERT_TRUE(d.type == EventType::breakEnd);
    TEST_ASSERT_TRUE(d.next == Phase::locked);

    // The session ended during a break.
    d = decide(Phase::onBreak, Observation::open);
    TEST_ASSERT_TRUE(d.record);
    TEST_ASSERT_TRUE(d.type == EventType::unlock);
}

// A restart, a wake or the dashboard's answer repeat the check of a lock the
// box holds: no new event.
void test_the_same_phase_again_is_no_event() {
    TEST_ASSERT_FALSE(decide(Phase::locked, Observation::locked).record);
    TEST_ASSERT_FALSE(decide(Phase::locked, Observation::timerLocked).record);
    TEST_ASSERT_FALSE(decide(Phase::open, Observation::open).record);
    TEST_ASSERT_FALSE(decide(Phase::onBreak, Observation::breakStarted).record);
}

void test_a_new_log_takes_its_first_phase_without_an_event() {
    const Observation all[] = {Observation::locked, Observation::timerLocked,
                               Observation::open, Observation::breakStarted};
    for (const Observation observation : all) {
        const Decision d = decide(Phase::unknown, observation);
        TEST_ASSERT_FALSE(d.record);
        TEST_ASSERT_TRUE(d.next != Phase::unknown);
    }
}

void test_the_emergency_unlock_is_always_an_event() {
    const Phase all[] = {Phase::unknown, Phase::locked, Phase::open, Phase::onBreak};
    for (const Phase phase : all) {
        const Decision d = decide(phase, Observation::emergency);
        TEST_ASSERT_TRUE(d.record);
        TEST_ASSERT_TRUE(d.type == EventType::emergency);
        TEST_ASSERT_TRUE(d.next == Phase::open);
    }
}

// --- Sources ----------------------------------------------------------------

void test_the_check_takes_the_source_that_moved_the_motor() {
    PendingSource pending;
    pending.note(EventSource::bluetooth, 1000);
    TEST_ASSERT_TRUE(pending.take(EventSource::unknown, 3500) == EventSource::bluetooth);
    // Used up.
    TEST_ASSERT_TRUE(pending.take(EventSource::unknown, 3600) == EventSource::unknown);
}

void test_a_task_with_its_own_source_wins_and_uses_up_the_note() {
    PendingSource pending;
    pending.note(EventSource::cloud, 1000);
    TEST_ASSERT_TRUE(pending.take(EventSource::button, 1100) == EventSource::button);
    TEST_ASSERT_TRUE(pending.take(EventSource::unknown, 1200) == EventSource::unknown);
}

void test_an_old_or_unknown_note_is_not_used() {
    PendingSource pending;
    pending.note(EventSource::timer, 1000);
    TEST_ASSERT_TRUE(pending.take(EventSource::unknown, 1000 + PendingSource::kFreshMs + 1) ==
                     EventSource::unknown);
    pending.note(EventSource::timer, 1000);
    pending.note(EventSource::unknown, 1500);  // a movement nobody asked for
    TEST_ASSERT_TRUE(pending.take(EventSource::unknown, 1600) == EventSource::unknown);
    // millis() wraps.
    pending.note(EventSource::button, 0xFFFFFF00U);
    TEST_ASSERT_TRUE(pending.take(EventSource::unknown, 0x100U) == EventSource::button);
}

// --- The log ----------------------------------------------------------------

void test_a_new_log_writes_its_head_and_starts_empty() {
    FakeStore store;
    EventLog log = loaded(store, 0xABCD);
    TEST_ASSERT_EQUAL_UINT16(0xABCD, log.logId());
    TEST_ASSERT_EQUAL_UINT32(0, log.newest());
    TEST_ASSERT_EQUAL_UINT32(0, log.oldest());
    TEST_ASSERT_TRUE(log.phase() == Phase::unknown);
    Head head;
    TEST_ASSERT_TRUE(decodeHead(store.values[kHeadKey], head));
    TEST_ASSERT_EQUAL_UINT16(0xABCD, head.logId);
    TEST_ASSERT_EQUAL_STRING(
        "{\"log\":43981,\"oldest\":0,\"newest\":0,\"events\":[],\"more\":false}",
        page(log, store).c_str());
}

void test_a_log_id_of_zero_is_never_used() {
    FakeStore store;
    EventLog log = loaded(store, 0);
    TEST_ASSERT_NOT_EQUAL(0, log.logId());
}

void test_a_session_is_recorded_once_whatever_repeats_it() {
    FakeStore store;
    EventLog log = loaded(store);
    // The first boot after an update sees a box that is open: no event.
    TEST_ASSERT_TRUE(observe(log, store, Observation::open) == Outcome::adopted);
    TEST_ASSERT_TRUE(observe(log, store, Observation::open) == Outcome::unchanged);

    Event event;
    TEST_ASSERT_TRUE(observe(log, store, Observation::timerLocked, EventSource::bluetooth,
                             kTime, true, &event) == Outcome::recorded);
    TEST_ASSERT_EQUAL_UINT32(1, event.seq);
    TEST_ASSERT_TRUE(event.type == EventType::timerLock);
    // Restarts and the dashboard's answers check the lock again.
    TEST_ASSERT_TRUE(observe(log, store, Observation::locked) == Outcome::unchanged);
    TEST_ASSERT_TRUE(observe(log, store, Observation::timerLocked) == Outcome::unchanged);

    TEST_ASSERT_TRUE(observe(log, store, Observation::breakStarted, EventSource::cloud) ==
                     Outcome::recorded);
    TEST_ASSERT_TRUE(observe(log, store, Observation::breakStarted) == Outcome::unchanged);
    TEST_ASSERT_TRUE(observe(log, store, Observation::timerLocked, EventSource::timer) ==
                     Outcome::recorded);
    TEST_ASSERT_TRUE(observe(log, store, Observation::open, EventSource::timer, kTime + 60) ==
                     Outcome::recorded);
    TEST_ASSERT_TRUE(observe(log, store, Observation::open) == Outcome::unchanged);
    TEST_ASSERT_EQUAL_UINT32(4, log.newest());
    TEST_ASSERT_EQUAL_STRING(
        "{\"log\":4660,\"oldest\":1,\"newest\":4,\"events\":["
        "[1,1764950400,\"timer_lock\",\"ble\",true],"
        "[2,1764950400,\"break_start\",\"cloud\",true],"
        "[3,1764950400,\"break_end\",\"timer\",true],"
        "[4,1764950460,\"unlock\",\"timer\",true]],\"more\":false}",
        page(log, store).c_str());
}

// Unchanged observations cost no flash write.
void test_a_repeated_phase_writes_nothing() {
    FakeStore store;
    EventLog log = loaded(store);
    observe(log, store, Observation::locked);
    const int writes = store.writes;
    for (int index = 0; index < 100; ++index) observe(log, store, Observation::locked);
    TEST_ASSERT_EQUAL_INT(writes, store.writes);
}

// One event: one slot and the head, nothing else.
void test_an_event_writes_one_slot_and_the_head() {
    FakeStore store;
    EventLog log = loaded(store);
    observe(log, store, Observation::open);
    const int writes = store.writes;
    observe(log, store, Observation::locked);
    TEST_ASSERT_EQUAL_INT(writes + 2, store.writes);
    observe(log, store, Observation::emergency);
    TEST_ASSERT_EQUAL_INT(writes + 4, store.writes);
}

void test_an_unset_clock_is_never_called_synced() {
    FakeStore store;
    EventLog log = loaded(store);
    observe(log, store, Observation::open);
    Event event;
    observe(log, store, Observation::locked, EventSource::button, 0, true, &event);
    TEST_ASSERT_FALSE(event.clockSynced);
    observe(log, store, Observation::open, EventSource::button, kTime, false, &event);
    TEST_ASSERT_FALSE(event.clockSynced);
    TEST_ASSERT_EQUAL_STRING(
        "{\"log\":4660,\"oldest\":1,\"newest\":2,\"events\":["
        "[1,0,\"lock\",\"button\",false],"
        "[2,1764950400,\"unlock\",\"button\",false]],\"more\":false}",
        page(log, store).c_str());
}

void test_the_log_survives_a_restart() {
    FakeStore store;
    {
        EventLog log = loaded(store, 0x0101);
        observe(log, store, Observation::open);
        observe(log, store, Observation::locked);
        observe(log, store, Observation::emergency);
    }
    EventLog log = loaded(store, 0x9999);  // the fresh id is not used
    TEST_ASSERT_EQUAL_UINT16(0x0101, log.logId());
    TEST_ASSERT_EQUAL_UINT32(2, log.newest());
    TEST_ASSERT_TRUE(log.phase() == Phase::open);
    // The box comes up open after the emergency unlock: nothing new.
    TEST_ASSERT_TRUE(observe(log, store, Observation::open) == Outcome::unchanged);
    TEST_ASSERT_TRUE(observe(log, store, Observation::locked) == Outcome::recorded);
    TEST_ASSERT_EQUAL_UINT32(3, log.newest());
}

// A restart between the slot and the head loses nothing.
void test_a_slot_written_without_its_head_is_taken_back() {
    FakeStore store;
    {
        EventLog log = loaded(store);
        observe(log, store, Observation::open);
        observe(log, store, Observation::locked);
        store.failWritesTo = kHeadKey;
        TEST_ASSERT_TRUE(observe(log, store, Observation::breakStarted) == Outcome::recorded);
        TEST_ASSERT_TRUE(observe(log, store, Observation::locked) == Outcome::recorded);
        store.failWritesTo.clear();
    }
    Head stored;
    TEST_ASSERT_TRUE(decodeHead(store.values[kHeadKey], stored));
    TEST_ASSERT_EQUAL_UINT32(1, stored.newest);

    EventLog log = loaded(store);
    TEST_ASSERT_EQUAL_UINT32(3, log.newest());
    TEST_ASSERT_TRUE(log.phase() == Phase::locked);
    TEST_ASSERT_TRUE(decodeHead(store.values[kHeadKey], stored));
    TEST_ASSERT_EQUAL_UINT32(3, stored.newest);
    TEST_ASSERT_TRUE(observe(log, store, Observation::locked) == Outcome::unchanged);
}

// The slot could not be written: nothing changes, and the next observation
// of the new phase records it.
void test_an_event_that_cannot_be_stored_is_recorded_later() {
    FakeStore store;
    EventLog log = loaded(store);
    observe(log, store, Observation::open);
    store.failWritesTo = "e01";
    TEST_ASSERT_TRUE(observe(log, store, Observation::locked) == Outcome::failed);
    TEST_ASSERT_EQUAL_UINT32(0, log.newest());
    TEST_ASSERT_TRUE(log.phase() == Phase::open);
    store.failWritesTo.clear();
    TEST_ASSERT_TRUE(observe(log, store, Observation::locked) == Outcome::recorded);
    TEST_ASSERT_EQUAL_UINT32(1, log.newest());
}

void test_nothing_is_recorded_before_the_log_is_loaded() {
    FakeStore store;
    EventLog log;
    TEST_ASSERT_TRUE(log.observe(store, Observation::emergency, EventSource::button, kTime, true) ==
                     Outcome::failed);
    TEST_ASSERT_EQUAL_INT(0, store.writes);
    store.failReads = true;
    TEST_ASSERT_FALSE(log.load(store, 1));
    TEST_ASSERT_FALSE(log.loaded());
}

// An erased or unreadable head starts a new log; what an older log left in
// the slots is cleared so it can never be read as this log's.
void test_a_new_log_never_shows_an_older_logs_events() {
    FakeStore store;
    {
        EventLog log = loaded(store, 0x0001);
        observe(log, store, Observation::open);
        for (int index = 0; index < 5; ++index) {
            observe(log, store, Observation::locked);
            observe(log, store, Observation::open);
        }
        TEST_ASSERT_EQUAL_UINT32(10, log.newest());
    }
    store.values[kHeadKey] = 0;
    EventLog log = loaded(store, 0x0002);
    TEST_ASSERT_EQUAL_UINT16(0x0002, log.logId());
    TEST_ASSERT_EQUAL_UINT32(0, log.newest());
    observe(log, store, Observation::open);
    observe(log, store, Observation::locked);
    // A restart must not take events 2.. of the old log back.
    EventLog again = loaded(store, 0x0003);
    TEST_ASSERT_EQUAL_UINT32(1, again.newest());
    TEST_ASSERT_EQUAL_STRING(
        "{\"log\":2,\"oldest\":1,\"newest\":1,\"events\":["
        "[1,1764950400,\"lock\",\"button\",true]],\"more\":false}",
        page(again, store).c_str());
}

void test_the_ring_keeps_the_newest_events() {
    FakeStore store;
    EventLog log = loaded(store);
    observe(log, store, Observation::open);
    const std::uint32_t total = kCapacity + 9;
    for (std::uint32_t seq = 1; seq <= total; ++seq) {
        observe(log, store, seq % 2 == 1 ? Observation::locked : Observation::open,
                EventSource::button, kTime + seq);
    }
    TEST_ASSERT_EQUAL_UINT32(total, log.newest());
    TEST_ASSERT_EQUAL_UINT32(total - kCapacity + 1, log.oldest());
    // A client that last saw event 3 has missed some: it gets the oldest kept.
    JsonDocument document;
    TEST_ASSERT_FALSE(deserializeJson(document, page(log, store, 3, 1)));
    TEST_ASSERT_EQUAL_UINT32(10, document["oldest"].as<std::uint32_t>());
    TEST_ASSERT_EQUAL_UINT32(10, document["events"][0][0].as<std::uint32_t>());
    TEST_ASSERT_EQUAL_UINT32(kTime + 10, document["events"][0][1].as<std::uint32_t>());
    TEST_ASSERT_TRUE(document["more"].as<bool>());

    // Reading page by page from the start returns every kept event once.
    std::uint32_t after = 0;
    std::uint32_t expected = log.oldest();
    for (int pages = 0; pages < 20; ++pages) {
        document.clear();
        TEST_ASSERT_FALSE(deserializeJson(document, page(log, store, after)));
        for (JsonArrayConst row : document["events"].as<JsonArrayConst>()) {
            TEST_ASSERT_EQUAL_UINT32(expected, row[0].as<std::uint32_t>());
            after = row[0].as<std::uint32_t>();
            ++expected;
        }
        if (!document["more"].as<bool>()) break;
    }
    TEST_ASSERT_EQUAL_UINT32(total + 1, expected);
}

void test_a_page_starts_after_the_cursor_and_stops_at_the_limit() {
    FakeStore store;
    EventLog log = loaded(store);
    observe(log, store, Observation::open);
    for (int index = 0; index < 5; ++index) {
        observe(log, store, index % 2 == 0 ? Observation::locked : Observation::open);
    }
    TEST_ASSERT_EQUAL_STRING(
        "{\"log\":4660,\"oldest\":1,\"newest\":5,\"events\":["
        "[3,1764950400,\"lock\",\"button\",true],"
        "[4,1764950400,\"unlock\",\"button\",true]],\"more\":true}",
        page(log, store, 2, 2).c_str());
    TEST_ASSERT_EQUAL_STRING(
        "{\"log\":4660,\"oldest\":1,\"newest\":5,\"events\":["
        "[5,1764950400,\"lock\",\"button\",true]],\"more\":false}",
        page(log, store, 4, 2).c_str());
    // Up to date, or ahead of a log that started again.
    TEST_ASSERT_EQUAL_STRING(
        "{\"log\":4660,\"oldest\":1,\"newest\":5,\"events\":[],\"more\":false}",
        page(log, store, 5).c_str());
    TEST_ASSERT_EQUAL_STRING(
        "{\"log\":4660,\"oldest\":1,\"newest\":5,\"events\":[],\"more\":false}",
        page(log, store, UINT32_MAX).c_str());
    // A limit of 0 or past the most a page holds is the most a page holds.
    JsonDocument document;
    TEST_ASSERT_FALSE(deserializeJson(document, page(log, store, 0, 0)));
    TEST_ASSERT_EQUAL_size_t(5, document["events"].size());
    TEST_ASSERT_FALSE(deserializeJson(document, page(log, store, 0, 99)));
    TEST_ASSERT_EQUAL_size_t(5, document["events"].size());
}

void test_a_slot_that_cannot_be_read_is_left_out() {
    FakeStore store;
    EventLog log = loaded(store);
    observe(log, store, Observation::open);
    observe(log, store, Observation::locked);
    observe(log, store, Observation::open);
    observe(log, store, Observation::locked);
    store.values["e02"] = 0xDEADBEEF;
    TEST_ASSERT_EQUAL_STRING(
        "{\"log\":4660,\"oldest\":1,\"newest\":3,\"events\":["
        "[1,1764950400,\"lock\",\"button\",true],"
        "[3,1764950400,\"lock\",\"button\",true]],\"more\":false}",
        page(log, store).c_str());
}

// The largest values a page can hold still fit the rad-ble budget, with room
// for at least one event, and the JSON parses.
void test_a_full_page_of_the_largest_events_fits_its_budget() {
    FakeStore store;
    Head head;
    head.newest = UINT32_MAX - 1;
    head.logId = 0xFFFF;
    head.phase = Phase::locked;
    store.values[kHeadKey] = encodeHead(head);
    EventLog log;
    TEST_ASSERT_TRUE(log.load(store, 1));
    for (std::uint32_t seq = log.oldest(); seq <= log.newest(); ++seq) {
        Event event;
        event.seq = seq;
        event.time = UINT32_MAX;
        event.type = EventType::breakStart;
        event.source = EventSource::unknown;
        char key[4];
        slotKey(seq, key);
        store.values[key] = encodeSlot(event);
    }
    const std::string json = page(log, store, 0);
    TEST_ASSERT_TRUE(json.size() < kPageBytes);
    JsonDocument document;
    TEST_ASSERT_FALSE(deserializeJson(document, json));
    TEST_ASSERT_TRUE(document["events"].size() >= 4);
    TEST_ASSERT_TRUE(document["more"].as<bool>());
    TEST_ASSERT_EQUAL_UINT32(4294967294UL, document["newest"].as<std::uint32_t>());
    // The newest event is still reached, and the sequence ends there.
    TEST_ASSERT_FALSE(deserializeJson(document, page(log, store, UINT32_MAX - 2)));
    TEST_ASSERT_EQUAL_size_t(1, document["events"].size());
    TEST_ASSERT_FALSE(document["more"].as<bool>());
}

void test_a_buffer_too_small_for_the_frame_gets_nothing() {
    FakeStore store;
    EventLog log = loaded(store);
    char out[32];
    TEST_ASSERT_EQUAL_size_t(0, log.page(store, 0, 8, out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("", out);
    TEST_ASSERT_EQUAL_size_t(0, log.page(store, 0, 8, nullptr, 0));
}

int runUnityTests() {
    UNITY_BEGIN();
    RUN_TEST(test_a_slot_keeps_every_field);
    RUN_TEST(test_a_slot_from_the_lap_before_is_not_the_event_asked_for);
    RUN_TEST(test_a_damaged_slot_is_refused);
    RUN_TEST(test_the_head_keeps_every_field_and_refuses_another_format);
    RUN_TEST(test_slot_keys_cover_the_ring);
    RUN_TEST(test_names_on_the_wire);
    RUN_TEST(test_moving_between_phases_is_an_event);
    RUN_TEST(test_the_same_phase_again_is_no_event);
    RUN_TEST(test_a_new_log_takes_its_first_phase_without_an_event);
    RUN_TEST(test_the_emergency_unlock_is_always_an_event);
    RUN_TEST(test_the_check_takes_the_source_that_moved_the_motor);
    RUN_TEST(test_a_task_with_its_own_source_wins_and_uses_up_the_note);
    RUN_TEST(test_an_old_or_unknown_note_is_not_used);
    RUN_TEST(test_a_new_log_writes_its_head_and_starts_empty);
    RUN_TEST(test_a_log_id_of_zero_is_never_used);
    RUN_TEST(test_a_session_is_recorded_once_whatever_repeats_it);
    RUN_TEST(test_a_repeated_phase_writes_nothing);
    RUN_TEST(test_an_event_writes_one_slot_and_the_head);
    RUN_TEST(test_an_unset_clock_is_never_called_synced);
    RUN_TEST(test_the_log_survives_a_restart);
    RUN_TEST(test_a_slot_written_without_its_head_is_taken_back);
    RUN_TEST(test_an_event_that_cannot_be_stored_is_recorded_later);
    RUN_TEST(test_nothing_is_recorded_before_the_log_is_loaded);
    RUN_TEST(test_a_new_log_never_shows_an_older_logs_events);
    RUN_TEST(test_the_ring_keeps_the_newest_events);
    RUN_TEST(test_a_page_starts_after_the_cursor_and_stops_at_the_limit);
    RUN_TEST(test_a_slot_that_cannot_be_read_is_left_out);
    RUN_TEST(test_a_full_page_of_the_largest_events_fits_its_budget);
    RUN_TEST(test_a_buffer_too_small_for_the_frame_gets_nothing);
    return UNITY_END();
}

int main(void) { return runUnityTests(); }

#pragma once

// The Lockbox event log: the box's own record of when it locked, opened, took
// a break or was opened with the emergency unlock, kept in NVS so that a
// Bluetooth client that was out of range can catch up. See ../README.md.
//
// This header is pure (no Arduino, no NVS). services/eventLog binds it to the
// firmware's preferences; test/test_event_log runs it on the host.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace lockbox::events {

// Stored as four bits: never renumber a value, only add new ones.
enum class EventType : std::uint8_t {
    lock = 1,        // closed and confirmed, a session without an end
    timerLock = 2,   // closed and confirmed, a session with an end
    unlock = 3,      // open again, the session is over
    emergency = 4,   // the wearer used the emergency unlock
    breakStart = 5,  // open for a break, the session goes on
    breakEnd = 6,    // closed and confirmed again after a break
};

// Stored as three bits: never renumber a value, only add new ones.
enum class EventSource : std::uint8_t {
    unknown = 0,    // nothing that asked for it was seen (a restart, say)
    button = 1,     // the box's own buttons
    bluetooth = 2,  // a command over the RAD BLE service
    cloud = 3,      // the dashboard: MQTT, the HTTPS state, or its answer
    timer = 4,      // the box's own countdown or break timer
};

// Where the box last settled, as the log has seen it.
enum class Phase : std::uint8_t { unknown = 0, locked = 1, open = 2, onBreak = 3 };

// What the firmware has seen the box do.
enum class Observation : std::uint8_t {
    locked,        // the check after a movement confirmed the box closed
    timerLocked,   // the same, for a session with an end
    open,          // the box is open with no session
    breakStarted,  // the box opened for a break
    emergency,     // the emergency unlock was used
};

struct Event {
    std::uint32_t seq = 0;
    // UTC, seconds since 1970. 0 when the box's clock was not set at all.
    std::uint32_t time = 0;
    EventType type = EventType::lock;
    EventSource source = EventSource::unknown;
    // The box trusted its clock (isTimeSynced) when it wrote the event.
    bool clockSynced = false;
};

// Events kept. A new event replaces the oldest once the ring is full.
constexpr std::size_t kCapacity = 32;
// The most events one Bluetooth read returns.
constexpr std::size_t kPageMaxEvents = 8;
// The most bytes of JSON one page may take. The rad-ble response wraps it in
// an envelope of up to about 170 bytes (two state names), and the whole
// response has to fit in one 509-byte ATT value.
constexpr std::size_t kPageBytes = 300;
constexpr std::uint8_t kFormatVersion = 1;
constexpr char kHeadKey[] = "head";

inline const char* typeName(EventType type) {
    switch (type) {
        case EventType::lock: return "lock";
        case EventType::timerLock: return "timer_lock";
        case EventType::unlock: return "unlock";
        case EventType::emergency: return "emergency";
        case EventType::breakStart: return "break_start";
        case EventType::breakEnd: return "break_end";
    }
    return "unknown";
}

inline const char* sourceName(EventSource source) {
    switch (source) {
        case EventSource::button: return "button";
        case EventSource::bluetooth: return "ble";
        case EventSource::cloud: return "cloud";
        case EventSource::timer: return "timer";
        case EventSource::unknown: break;
    }
    return "unknown";
}

inline bool validType(std::uint8_t value) { return value >= 1 && value <= 6; }
inline bool validSource(std::uint8_t value) { return value <= 4; }

// One event in one NVS u64, so a new event costs a single 32-byte entry:
//   bit  63      clock synced
//   bits 62..60  source
//   bits 59..56  type
//   bits 55..32  low 24 bits of the sequence number
//   bits 31..0   time
// The sequence bits tell a slot's current event from the one it held a lap
// (kCapacity events) earlier, and from a slot written for another log.
inline std::uint64_t encodeSlot(const Event& event) {
    return (event.clockSynced ? (1ULL << 63) : 0ULL) |
           (static_cast<std::uint64_t>(static_cast<std::uint8_t>(event.source) & 0x7U) << 60) |
           (static_cast<std::uint64_t>(static_cast<std::uint8_t>(event.type) & 0xFU) << 56) |
           (static_cast<std::uint64_t>(event.seq & 0xFFFFFFU) << 32) |
           static_cast<std::uint64_t>(event.time);
}

// False when the slot does not hold event `seq` (empty, older, or damaged).
inline bool decodeSlot(std::uint64_t raw, std::uint32_t seq, Event& out) {
    const auto type = static_cast<std::uint8_t>((raw >> 56) & 0xFU);
    const auto source = static_cast<std::uint8_t>((raw >> 60) & 0x7U);
    if (raw == 0 || seq == 0 || ((raw >> 32) & 0xFFFFFFU) != (seq & 0xFFFFFFU) ||
        !validType(type) || !validSource(source)) {
        return false;
    }
    out.seq = seq;
    out.time = static_cast<std::uint32_t>(raw & 0xFFFFFFFFU);
    out.type = static_cast<EventType>(type);
    out.source = static_cast<EventSource>(source);
    out.clockSynced = (raw >> 63) != 0;
    return true;
}

// Where the log stands, also in one u64:
//   bits 63..56  format version
//   bits 55..48  phase
//   bits 47..32  log id
//   bits 31..0   newest sequence number (0: no event yet)
struct Head {
    std::uint32_t newest = 0;
    // Random when the log is made. A client that sees another id knows the
    // log started again (an NVS erase) and reads it from the start.
    std::uint16_t logId = 0;
    Phase phase = Phase::unknown;
};

inline std::uint64_t encodeHead(const Head& head) {
    return (static_cast<std::uint64_t>(kFormatVersion) << 56) |
           (static_cast<std::uint64_t>(static_cast<std::uint8_t>(head.phase)) << 48) |
           (static_cast<std::uint64_t>(head.logId) << 32) |
           static_cast<std::uint64_t>(head.newest);
}

inline bool decodeHead(std::uint64_t raw, Head& out) {
    const auto version = static_cast<std::uint8_t>(raw >> 56);
    const auto phase = static_cast<std::uint8_t>((raw >> 48) & 0xFFU);
    const auto logId = static_cast<std::uint16_t>((raw >> 32) & 0xFFFFU);
    if (version != kFormatVersion || phase > 3 || logId == 0) return false;
    out.newest = static_cast<std::uint32_t>(raw & 0xFFFFFFFFU);
    out.logId = logId;
    out.phase = static_cast<Phase>(phase);
    return true;
}

// The NVS key of the slot that holds event `seq`: "e00" to "e31".
inline void slotKey(std::uint32_t seq, char (&key)[4]) {
    const auto slot = static_cast<unsigned>(seq % kCapacity);
    key[0] = 'e';
    key[1] = static_cast<char>('0' + slot / 10);
    key[2] = static_cast<char>('0' + slot % 10);
    key[3] = '\0';
}

inline Phase phaseAfter(EventType type) {
    switch (type) {
        case EventType::lock:
        case EventType::timerLock:
        case EventType::breakEnd:
            return Phase::locked;
        case EventType::breakStart:
            return Phase::onBreak;
        case EventType::unlock:
        case EventType::emergency:
            return Phase::open;
    }
    return Phase::unknown;
}

struct Decision {
    bool record = false;
    EventType type = EventType::lock;
    Phase next = Phase::unknown;
};

// An event is written only when the box moves from one phase to another, so
// the checks that repeat a state (a restart, a wake, the dashboard's answer
// sending the box through its locking pages again) write nothing. The first
// phase a new log sees is taken without an event: the log does not know what
// came before it. The emergency unlock is always an event.
inline Decision decide(Phase current, Observation observation) {
    Decision decision;
    const bool known = current != Phase::unknown;
    switch (observation) {
        case Observation::locked:
        case Observation::timerLocked:
            decision.next = Phase::locked;
            decision.record = known && current != Phase::locked;
            decision.type = current == Phase::onBreak
                                ? EventType::breakEnd
                                : (observation == Observation::timerLocked ? EventType::timerLock
                                                                           : EventType::lock);
            break;
        case Observation::open:
            decision.next = Phase::open;
            decision.record = known && current != Phase::open;
            decision.type = EventType::unlock;
            break;
        case Observation::breakStarted:
            decision.next = Phase::onBreak;
            decision.record = known && current != Phase::onBreak;
            decision.type = EventType::breakStart;
            break;
        case Observation::emergency:
            decision.next = Phase::open;
            decision.record = true;
            decision.type = EventType::emergency;
            break;
    }
    return decision;
}

// Where the log keeps its words. The firmware's store is NVS (one namespace,
// u64 values). A key that is not there reads as 0.
class Store {
 public:
    virtual ~Store() = default;
    virtual bool read(const char* key, std::uint64_t& value) = 0;
    virtual bool write(const char* key, std::uint64_t value) = 0;
};

// Who asked for a movement whose outcome is only seen later. The check that
// confirms a lock or an unlock runs on the delay task, seconds after the
// button, the Bluetooth command, the dashboard or the timer asked for it; the
// state machine notes that source as the box enters its locking pages, and
// the check takes it. A note older than kFreshMs is not used.
class PendingSource {
 public:
    static constexpr std::uint32_t kFreshMs = 60000;

    void note(EventSource source, std::uint32_t nowMs) {
        source_ = source;
        notedMs_ = nowMs;
    }

    // The source of an observation made now on a task acting for `current`.
    // A task with a known source wins; otherwise a fresh note is used. The
    // note is used up either way.
    EventSource take(EventSource current, std::uint32_t nowMs) {
        EventSource result = current;
        if (result == EventSource::unknown && source_ != EventSource::unknown &&
            static_cast<std::uint32_t>(nowMs - notedMs_) <= kFreshMs) {
            result = source_;
        }
        source_ = EventSource::unknown;
        return result;
    }

 private:
    EventSource source_ = EventSource::unknown;
    std::uint32_t notedMs_ = 0;
};

enum class Outcome : std::uint8_t {
    recorded,   // a new event was written
    unchanged,  // the box was already in that phase
    adopted,    // a new log took its first phase, with no event
    failed,     // not loaded, or the event could not be stored
};

class EventLog {
 public:
    // Reads the head. A slot written just before a restart, whose head never
    // was, is taken back. With no head (a new box, or an erased NVS) a new
    // log starts with `freshLogId`, and any slot left from an older log is
    // cleared so that it can never be read as part of this one.
    bool load(Store& store, std::uint16_t freshLogId) {
        std::uint64_t raw = 0;
        if (!store.read(kHeadKey, raw)) return false;
        Head head;
        if (!decodeHead(raw, head)) {
            head = Head{};
            head.logId = freshLogId != 0 ? freshLogId : 1;
            for (std::uint32_t seq = 0; seq < kCapacity; ++seq) {
                char key[4];
                slotKey(seq, key);
                std::uint64_t slot = 0;
                if (!store.read(key, slot)) return false;
                if (slot != 0 && !store.write(key, 0)) return false;
            }
            if (!store.write(kHeadKey, encodeHead(head))) return false;
            head_ = head;
            loaded_ = true;
            return true;
        }
        bool repaired = false;
        for (std::size_t step = 0; step < kCapacity && head.newest != UINT32_MAX; ++step) {
            const std::uint32_t next = head.newest + 1;
            char key[4];
            slotKey(next, key);
            std::uint64_t slot = 0;
            Event event;
            if (!store.read(key, slot) || !decodeSlot(slot, next, event)) break;
            head.newest = next;
            head.phase = phaseAfter(event.type);
            repaired = true;
        }
        // A head that still cannot be written is repaired again next time.
        if (repaired) store.write(kHeadKey, encodeHead(head));
        head_ = head;
        loaded_ = true;
        return true;
    }

    bool loaded() const { return loaded_; }
    std::uint32_t newest() const { return head_.newest; }
    std::uint32_t oldest() const {
        if (head_.newest == 0) return 0;
        return head_.newest > kCapacity ? head_.newest - kCapacity + 1 : 1;
    }
    std::uint16_t logId() const { return head_.logId; }
    Phase phase() const { return head_.phase; }

    // The slot is written before the head: a restart between the two loses
    // nothing (load takes the slot back). A slot that cannot be written
    // leaves the log as it was, so the next observation of the same phase
    // records it then.
    Outcome observe(Store& store, Observation observation, EventSource source,
                    std::uint32_t time, bool clockSynced, Event* recorded = nullptr) {
        if (!loaded_) return Outcome::failed;
        const Decision decision = decide(head_.phase, observation);
        if (!decision.record) {
            if (decision.next == head_.phase) return Outcome::unchanged;
            Head next = head_;
            next.phase = decision.next;
            store.write(kHeadKey, encodeHead(next));
            head_ = next;
            return Outcome::adopted;
        }
        if (head_.newest == UINT32_MAX) return Outcome::failed;
        Event event;
        event.seq = head_.newest + 1;
        event.time = time;
        event.type = decision.type;
        event.source = source;
        event.clockSynced = clockSynced && time != 0;
        char key[4];
        slotKey(event.seq, key);
        if (!store.write(key, encodeSlot(event))) return Outcome::failed;
        Head next = head_;
        next.newest = event.seq;
        next.phase = decision.next;
        store.write(kHeadKey, encodeHead(next));
        head_ = next;
        if (recorded != nullptr) *recorded = event;
        return Outcome::recorded;
    }

    // One page of the log as JSON, NUL-terminated, in `out`:
    //   {"log":<id>,"oldest":<seq>,"newest":<seq>,
    //    "events":[[seq,time,"type","source",clockSynced],...],"more":<bool>}
    // The events are those after `after`, oldest first, at most `limit` of
    // them (0 or more than kPageMaxEvents: kPageMaxEvents), and as many as fit
    // in `size` bytes. `more` says that newer events are left: read again
    // after the last one returned. A slot that cannot be read is left out.
    // Returns the length, or 0 when `out` cannot hold even the frame.
    std::size_t page(Store& store, std::uint32_t after, std::size_t limit, char* out,
                     std::size_t size) const {
        if (out == nullptr || size == 0) return 0;
        out[0] = '\0';
        if (limit == 0 || limit > kPageMaxEvents) limit = kPageMaxEvents;
        static constexpr char kTail[] = "],\"more\":false}";
        int written = std::snprintf(out, size, "{\"log\":%u,\"oldest\":%lu,\"newest\":%lu,\"events\":[",
                                    static_cast<unsigned>(head_.logId),
                                    static_cast<unsigned long>(oldest()),
                                    static_cast<unsigned long>(head_.newest));
        if (written < 0 || static_cast<std::size_t>(written) + sizeof(kTail) > size) {
            out[0] = '\0';
            return 0;
        }
        std::size_t used = static_cast<std::size_t>(written);
        const std::uint32_t first = oldest();
        std::uint32_t seq = after >= first ? after + 1 : first;
        std::size_t count = 0;
        bool more = false;
        while (first != 0 && seq != 0 && seq <= head_.newest) {
            if (count == limit) {
                more = true;
                break;
            }
            char key[4];
            slotKey(seq, key);
            std::uint64_t raw = 0;
            Event event;
            if (store.read(key, raw) && decodeSlot(raw, seq, event)) {
                char item[64];
                const int length = std::snprintf(
                    item, sizeof(item), "%s[%lu,%lu,\"%s\",\"%s\",%s]", count == 0 ? "" : ",",
                    static_cast<unsigned long>(event.seq), static_cast<unsigned long>(event.time),
                    typeName(event.type), sourceName(event.source),
                    event.clockSynced ? "true" : "false");
                if (length < 0 || static_cast<std::size_t>(length) >= sizeof(item) ||
                    used + static_cast<std::size_t>(length) + sizeof(kTail) > size) {
                    more = true;
                    break;
                }
                std::memcpy(out + used, item, static_cast<std::size_t>(length));
                used += static_cast<std::size_t>(length);
                ++count;
            }
            if (seq == UINT32_MAX) break;
            ++seq;
        }
        written = std::snprintf(out + used, size - used, "],\"more\":%s}", more ? "true" : "false");
        if (written < 0) {
            out[0] = '\0';
            return 0;
        }
        return used + static_cast<std::size_t>(written);
    }

 private:
    Head head_{};
    bool loaded_ = false;
};

}  // namespace lockbox::events

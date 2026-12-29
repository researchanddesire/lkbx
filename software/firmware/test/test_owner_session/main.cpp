#include <ArduinoJson.h>
#include <unity.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#include "../../src/utils/ownerSession.h"
#include "../../src/utils/ownerSessionRequest.h"

using namespace ownerSession;

namespace {

// The contract the app is written against, as in test_owner_key: without the
// file nothing here can say whether the box still speaks the protocol.
constexpr char kProtocolPath[] =
    ".pio/libdeps/test/RadBLE/protocol/lkbx-owner-v1.json";

JsonDocument protocol;

constexpr char kId[] = "018f3c1e-7a52-7c1a-9d3e-5b1f0c2d4e6a";
constexpr std::uint64_t kHour = 60 * kMinuteMs;
// 2026-12-22, and a clock that was never set.
constexpr std::uint64_t kNow = 1797940800000ULL;
constexpr std::uint64_t kUnset = 5 * kSecondMs;

// parse() of a JSON text. The request ends up in `request`.
const char* parseText(const std::string& text, Request& request) {
    static JsonDocument document;
    TEST_ASSERT_TRUE_MESSAGE(
        deserializeJson(document, text) == DeserializationError::Ok,
        text.c_str());
    return parse(document.as<JsonObjectConst>(), request);
}

void assertTaken(const std::string& text) {
    Request request;
    const char* problem = parseText(text, request);
    TEST_ASSERT_NULL_MESSAGE(problem, (text + ": " + (problem ? problem : ""))
                                          .c_str());
}

void assertRefused(const std::string& text) {
    Request request;
    TEST_ASSERT_NOT_NULL_MESSAGE(parseText(text, request), text.c_str());
}

// An offer with `more` after the fields every offer has.
std::string offerWith(const std::string& more) {
    return std::string("{\"action\":\"offer\",\"sessionId\":\"a\","
                       "\"duration\":60000,\"emergencyUnlock\":true") +
           more + "}";
}

Request requestFor(Action action, const char* id = kId,
                   std::uint64_t duration = kHour,
                   bool emergencyUnlock = false) {
    Request request;
    request.action = action;
    std::strcpy(request.id, id);
    request.duration = duration;
    request.emergencyUnlock = emergencyUnlock;
    return request;
}

Stored openBox() {
    Stored box;
    box.read = true;
    box.hasOwner = true;
    return box;
}

// The owner's session, accepted an hour ago and with an hour to go.
Stored ownersBox() {
    Stored box = openBox();
    box.locked = true;
    box.byOwner = true;
    box.phase = Phase::RUNNING;
    std::strcpy(box.id, kId);
    box.duration = 2 * kHour;
    box.lockEnd = kNow + kHour;
    return box;
}

Stored offeredBox() {
    Stored box = openBox();
    box.byOwner = true;
    box.phase = Phase::OFFERED;
    std::strcpy(box.id, kId);
    box.duration = 2 * kHour;
    return box;
}

// After the owner's session: the session is still stored as finished until
// the box has cleaned it up.
Stored endedBox(End end) {
    Stored box = openBox();
    box.byOwner = true;
    box.phase = Phase::ENDED;
    std::strcpy(box.id, kId);
    std::strcpy(box.lastId, kId);
    box.lastEnd = end;
    return box;
}

Stored dashboardBox(Phase phase = Phase::RUNNING) {
    Stored box = openBox();
    box.locked = phase == Phase::RUNNING;
    box.phase = phase;
    std::strcpy(box.id, "dashboard-session");
    box.lockEnd = kNow + kHour;
    return box;
}

Stored wearersBox() {
    Stored box = openBox();
    box.locked = true;
    box.localPlay = true;
    box.lockEnd = kNow + kHour;
    return box;
}

Now at(std::uint64_t ms = kNow) {
    Now now;
    now.ms = ms;
    return now;
}

void assertVerdict(Verdict expected, const Request& request,
                   const Stored& box, const Now& now = at()) {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(expected),
                          static_cast<int>(decide(request, box, now)));
}

constexpr Action kActions[] = {Action::OFFER, Action::SET_TIME, Action::BREAK,
                               Action::BREAK_END, Action::UNLOCK};

std::string statusOf(const Stored& box, const Sensors& sensors = Sensors{},
                     std::uint32_t event = 1, std::uint64_t nowMs = kNow) {
    char text[kStatusTextBytes];
    const std::size_t length =
        writeStatus(box, nowMs, sensors, event, text, sizeof(text));
    TEST_ASSERT_GREATER_THAN(0, length);
    TEST_ASSERT_EQUAL(std::strlen(text), length);
    return text;
}

JsonDocument readStatus(const Stored& box, std::uint64_t nowMs = kNow) {
    JsonDocument document;
    TEST_ASSERT_TRUE(
        deserializeJson(document, statusOf(box, Sensors{}, 1, nowMs)) ==
        DeserializationError::Ok);
    return document;
}

}  // namespace

void setUp() {}
void tearDown() {}

// --- Reading a command ---

void test_the_limits_are_those_of_the_contract() {
    JsonObjectConst limits = protocol["limits"];
    TEST_ASSERT_TRUE(kIdChars == limits["sessionIdMaxChars"]);
    TEST_ASSERT_TRUE(kNameBytes == limits["nameMaxBytes"]);
    TEST_ASSERT_TRUE(kDurationMinMs == limits["durationMinMs"]);
    TEST_ASSERT_TRUE(kDurationMaxMs == limits["durationMaxMs"]);
    TEST_ASSERT_TRUE(kLockedInMaxMs == limits["lockedInDurationMaxMs"]);
    TEST_ASSERT_TRUE(kBreakMinMs == limits["breakMinMs"]);
    TEST_ASSERT_TRUE(kBreakMaxMs == limits["breakMaxMs"]);
    TEST_ASSERT_TRUE(kBreakRegularityMaxMs == limits["breakRegularityMaxMs"]);
}

void test_the_commands_of_the_contract_are_taken() {
    int sessions = 0;
    for (JsonObjectConst command :
         protocol["vectors"]["commands"].as<JsonArrayConst>()) {
        JsonDocument message;
        TEST_ASSERT_TRUE(
            deserializeJson(message, command["request"].as<const char*>()) ==
            DeserializationError::Ok);
        if (message["path"] != "owner.session") continue;
        Request request;
        TEST_ASSERT_NULL_MESSAGE(parse(message["args"], request),
                                 command["name"]);
        TEST_ASSERT_EQUAL_STRING(kId, request.id);
        ++sessions;
    }
    TEST_ASSERT_GREATER_OR_EQUAL(4, sessions);
}

// Every field the contract lists for an action is taken for that action, and
// for no other.
void test_each_action_takes_its_own_fields() {
    const char* values[][2] = {
        {"duration", "60000"},         {"emergencyUnlock", "true"},
        {"breakEnabled", "false"},     {"breakMax", "60000"},
        {"breakRegularity", "0"},      {"breakKeyholderOnly", "true"},
        {"timeDisplay", "false"},      {"displayElapsedTime", "true"},
        {"lockName", "\"Weekend\""},   {"requestedBy", "\"Sam\""},
    };
    JsonObjectConst actions = protocol["session"]["actions"];
    TEST_ASSERT_EQUAL(5, actions.size());
    TEST_ASSERT_EQUAL(10, actions["offer"]["fields"].size());
    for (JsonPairConst action : actions) {
        JsonObjectConst fields = action.value()["fields"];
        std::string required = std::string("{\"action\":\"") +
                               action.key().c_str() +
                               "\",\"sessionId\":\"a\"";
        for (const auto& value : values) {
            if (fields[value[0]]["required"] | false) {
                required += std::string(",\"") + value[0] + "\":" + value[1];
            }
        }
        assertTaken(required + "}");
        for (const auto& value : values) {
            const std::string text =
                required + ",\"" + value[0] + "\":" + value[1] + "}";
            if (fields[value[0]].isNull()) assertRefused(text);
            else assertTaken(text);
        }
    }
}

void test_a_short_offer_has_the_defaults_of_the_contract() {
    Request request;
    TEST_ASSERT_NULL(parseText(offerWith(""), request));
    JsonObjectConst fields = protocol["session"]["actions"]["offer"]["fields"];
    TEST_ASSERT_TRUE(request.action == Action::OFFER);
    TEST_ASSERT_EQUAL_STRING("a", request.id);
    TEST_ASSERT_TRUE(request.duration == 60000);
    TEST_ASSERT_TRUE(request.emergencyUnlock);
    TEST_ASSERT_TRUE(request.breakEnabled == fields["breakEnabled"]["default"]);
    TEST_ASSERT_TRUE(request.breakRegularity ==
                     fields["breakRegularity"]["default"]);
    TEST_ASSERT_TRUE(request.breakKeyholderOnly ==
                     fields["breakKeyholderOnly"]["default"]);
    TEST_ASSERT_TRUE(request.timeDisplay == fields["timeDisplay"]["default"]);
    TEST_ASSERT_TRUE(request.displayElapsedTime ==
                     fields["displayElapsedTime"]["default"]);
    TEST_ASSERT_EQUAL_STRING(fields["lockName"]["default"], request.lockName);
    TEST_ASSERT_EQUAL_STRING(fields["requestedBy"]["default"],
                             request.requestedBy);
    // A break needs a length, also one the owner starts in a session without
    // breaks for the wearer: the page of a break without one ends at once.
    TEST_ASSERT_TRUE(request.breakMax == fields["breakMax"]["default"]);
}

void test_a_full_offer_is_read() {
    Request request;
    TEST_ASSERT_NULL(parseText(
        "{\"requestedBy\":\"Sam\",\"lockName\":\"Weekend\",\"timeDisplay\":"
        "false,\"displayElapsedTime\":true,\"breakKeyholderOnly\":true,"
        "\"breakRegularity\":7200000,\"breakMax\":900000,\"breakEnabled\":true,"
        "\"emergencyUnlock\":false,\"duration\":604800000,\"sessionId\":\"B-2\","
        "\"action\":\"offer\"}",
        request));
    TEST_ASSERT_EQUAL_STRING("B-2", request.id);
    TEST_ASSERT_TRUE(request.duration == kLockedInMaxMs);
    TEST_ASSERT_FALSE(request.emergencyUnlock);
    TEST_ASSERT_TRUE(request.breakEnabled);
    TEST_ASSERT_TRUE(request.breakMax == 15 * kMinuteMs);
    TEST_ASSERT_TRUE(request.breakRegularity == 2 * kHour);
    TEST_ASSERT_TRUE(request.breakKeyholderOnly);
    TEST_ASSERT_FALSE(request.timeDisplay);
    TEST_ASSERT_TRUE(request.displayElapsedTime);
    TEST_ASSERT_EQUAL_STRING("Weekend", request.lockName);
    TEST_ASSERT_EQUAL_STRING("Sam", request.requestedBy);
}

void test_numbers_out_of_range_are_refused() {
    struct Range {
        const char* before;
        std::uint64_t least;
        std::uint64_t most;
    };
    const Range ranges[] = {
        {"{\"action\":\"offer\",\"sessionId\":\"a\",\"emergencyUnlock\":true,"
         "\"duration\":",
         kDurationMinMs, kDurationMaxMs},
        {"{\"action\":\"setTime\",\"sessionId\":\"a\",\"duration\":",
         kDurationMinMs, kDurationMaxMs},
        {"{\"action\":\"offer\",\"sessionId\":\"a\",\"emergencyUnlock\":true,"
         "\"duration\":60000,\"breakEnabled\":true,\"breakMax\":",
         kBreakMinMs, kBreakMaxMs},
        {"{\"action\":\"offer\",\"sessionId\":\"a\",\"emergencyUnlock\":true,"
         "\"duration\":60000,\"breakRegularity\":",
         0, kBreakRegularityMaxMs},
    };
    for (const Range& range : ranges) {
        const std::string before = range.before;
        assertTaken(before + std::to_string(range.least) + "}");
        assertTaken(before + std::to_string(range.most) + "}");
        assertRefused(before + std::to_string(range.most + 1) + "}");
        if (range.least > 0) {
            assertRefused(before + std::to_string(range.least - 1) + "}");
        }
        for (const char* wrong :
             {"-60000", "90000.5", "\"90000\"", "true", "null", "[90000]",
              "99999999999999999999999"}) {
            assertRefused(before + wrong + "}");
        }
    }
}

void test_switches_are_true_or_false() {
    for (const char* field : {"emergencyUnlock", "breakEnabled",
                              "breakKeyholderOnly", "timeDisplay",
                              "displayElapsedTime"}) {
        for (const char* wrong : {"1", "0", "\"true\"", "null", "{}"}) {
            assertRefused(offerWith(std::string(",\"") + field +
                                    "\":" + wrong));
        }
    }
}

void test_a_session_id_has_letters_digits_and_dashes() {
    const std::string before = "{\"action\":\"unlock\",\"sessionId\":";
    const std::string longest(kIdChars, 'Z');
    assertTaken(before + "\"" + longest + "\"}");
    assertTaken(before + "\"0-a\"}");
    assertRefused(before + "\"" + longest + "Z\"}");
    for (const char* wrong :
         {"\"\"", "\"a b\"", "\"a_b\"", "\"a\\\"b\"", "\"a\\u0000\"",
          "\"\\u00e9\"", "7", "null", "[\"a\"]"}) {
        assertRefused(before + wrong + "}");
    }
    assertRefused("{\"action\":\"unlock\"}");
}

void test_names_have_at_most_32_bytes() {
    for (const char* field : {"lockName", "requestedBy"}) {
        const std::string before = std::string(",\"") + field + "\":\"";
        assertTaken(offerWith(before + "\""));
        assertTaken(offerWith(before + std::string(kNameBytes, 'x') + "\""));
        assertRefused(
            offerWith(before + std::string(kNameBytes + 1, 'x') + "\""));
        assertRefused(offerWith(before + "a\\u0000b\""));
        assertRefused(offerWith(std::string(",\"") + field + "\":12"));
    }
}

void test_a_command_that_is_not_whole_is_refused() {
    for (const char* text :
         {"{}", "{\"sessionId\":\"a\"}",
          "{\"action\":\"lock\",\"sessionId\":\"a\"}",
          "{\"action\":\"Offer\",\"sessionId\":\"a\"}",
          "{\"action\":1,\"sessionId\":\"a\"}",
          "{\"action\":\"offer\",\"sessionId\":\"a\",\"duration\":60000}",
          "{\"action\":\"offer\",\"sessionId\":\"a\","
          "\"emergencyUnlock\":true}",
          "{\"action\":\"setTime\",\"sessionId\":\"a\"}",
          "{\"action\":\"setTime\",\"sessionId\":\"a\","
          "\"emergencyUnlock\":true}"}) {
        assertRefused(text);
    }
    assertRefused(offerWith(",\"lockEnd\":1797940800000"));
    Request request;
    TEST_ASSERT_NOT_NULL(parse(JsonObjectConst(), request));
}

void test_no_more_than_seven_days_without_emergency_unlock() {
    const auto offer = [](std::uint64_t duration, const char* emergency) {
        return "{\"action\":\"offer\",\"sessionId\":\"a\",\"duration\":" +
               std::to_string(duration) + ",\"emergencyUnlock\":" + emergency +
               "}";
    };
    assertTaken(offer(kLockedInMaxMs, "false"));
    assertRefused(offer(kLockedInMaxMs + 1, "false"));
    assertTaken(offer(kLockedInMaxMs + 1, "true"));
}

void test_emergency_unlock_is_never_switched_off_during_a_session() {
    assertTaken(
        "{\"action\":\"setTime\",\"sessionId\":\"a\",\"duration\":60000,"
        "\"emergencyUnlock\":true}");
    assertRefused(
        "{\"action\":\"setTime\",\"sessionId\":\"a\",\"duration\":60000,"
        "\"emergencyUnlock\":false}");
}

// A refused command leaves nothing of itself for the next one.
void test_the_next_command_starts_fresh() {
    Request request;
    TEST_ASSERT_NOT_NULL(parseText(
        offerWith(",\"timeDisplay\":false,\"lockName\":\"x\",\"more\":1"),
        request));
    TEST_ASSERT_NULL(parseText(offerWith(""), request));
    TEST_ASSERT_TRUE(request.timeDisplay);
    TEST_ASSERT_EQUAL_STRING("", request.lockName);
}

// --- Who is in charge ---

void test_a_stored_state_has_a_phase() {
    const struct {
        const char* state;
        Phase phase;
    } states[] = {
        {"pending", Phase::OFFERED},     {"locked", Phase::RUNNING},
        {"break", Phase::RUNNING},       {"break_ending", Phase::RUNNING},
        {"abandoned", Phase::ENDED},     {"completed", Phase::ENDED},
        {"", Phase::NONE},               {"unlocked", Phase::NONE},
        {nullptr, Phase::NONE},
    };
    for (const auto& state : states) {
        TEST_ASSERT_TRUE_MESSAGE(phaseOf(state.state) == state.phase,
                                 state.state ? state.state : "null");
    }
}

void test_the_holder_is_who_started_the_session() {
    TEST_ASSERT_TRUE(holderOf(openBox()) == Holder::NOBODY);
    TEST_ASSERT_TRUE(holderOf(offeredBox()) == Holder::OWNER);
    TEST_ASSERT_TRUE(holderOf(ownersBox()) == Holder::OWNER);
    TEST_ASSERT_TRUE(holderOf(endedBox(End::TIMER)) == Holder::NOBODY);
    TEST_ASSERT_TRUE(holderOf(wearersBox()) == Holder::WEARER);
    TEST_ASSERT_TRUE(holderOf(dashboardBox()) == Holder::DASHBOARD);
    TEST_ASSERT_TRUE(holderOf(dashboardBox(Phase::OFFERED)) ==
                     Holder::DASHBOARD);
    // A session that ended on the box, or no session at all.
    TEST_ASSERT_TRUE(holderOf(dashboardBox(Phase::ENDED)) == Holder::NOBODY);
    TEST_ASSERT_TRUE(holderOf(dashboardBox(Phase::NONE)) == Holder::NOBODY);
}

void test_a_locked_box_always_has_a_holder() {
    // Between the press on Accept and the motor's move the box is not stored
    // as locked yet, and it is the owner's already.
    Stored box = ownersBox();
    box.locked = false;
    TEST_ASSERT_TRUE(holderOf(box) == Holder::OWNER);
    // The paddle did not open at the end: still the owner's to unlock.
    box = endedBox(End::TIMER);
    box.locked = true;
    TEST_ASSERT_TRUE(holderOf(box) == Holder::OWNER);
    // A lock from before without a session on record.
    box = openBox();
    box.locked = true;
    TEST_ASSERT_TRUE(holderOf(box) == Holder::DASHBOARD);
    // What is left of an owner's session does not make a wearer's own lock
    // the owner's.
    box = wearersBox();
    box.byOwner = true;
    box.phase = Phase::RUNNING;
    TEST_ASSERT_TRUE(holderOf(box) == Holder::WEARER);
}

// The box is stored as the wearer's a moment before it is stored as locked.
void test_the_wearers_lock_is_theirs_from_the_press() {
    Stored box = wearersBox();
    box.locked = false;
    TEST_ASSERT_TRUE(holderOf(box) == Holder::WEARER);
    assertVerdict(Verdict::HELD_BY_OTHER, requestFor(Action::OFFER), box);
    TEST_ASSERT_EQUAL_STRING("in_use", readStatus(box)["state"]);
}

// The wearer pressed Lock while the offer was being stored. The box shows the
// offer, so the owner may take it back, and the answer to it counts.
void test_an_offer_can_meet_the_wearers_own_lock() {
    Stored box = offeredBox();
    box.localPlay = true;
    for (bool locked : {false, true}) {
        box.locked = locked;
        TEST_ASSERT_TRUE(holderOf(box) == Holder::OWNER);
        // Not GO, which opens the box: the lock is the wearer's.
        assertVerdict(Verdict::WITHDRAWN, requestFor(Action::UNLOCK), box);
        assertVerdict(Verdict::DONE, requestFor(Action::OFFER), box);
        TEST_ASSERT_EQUAL_STRING("offered", readStatus(box)["state"]);
    }
    // Declined, the box goes on with the wearer's lock. How the offer ended
    // is told beside it.
    box.byOwner = false;
    box.phase = Phase::NONE;
    box.id[0] = '\0';
    std::strcpy(box.lastId, kId);
    box.lastEnd = End::DECLINED;
    TEST_ASSERT_TRUE(holderOf(box) == Holder::WEARER);
    const JsonDocument status = readStatus(box);
    TEST_ASSERT_EQUAL_STRING("in_use", status["state"]);
    TEST_ASSERT_EQUAL_STRING("declined", status["end"]);
}

void test_a_session_ended_by_emergency_unlock_holds_nothing() {
    Stored box = dashboardBox();
    box.locked = false;
    box.endedByEmergency = true;
    TEST_ASSERT_TRUE(holderOf(box) == Holder::NOBODY);
}

// --- What the owner may do ---

void test_nothing_is_done_when_the_lock_state_cannot_be_read() {
    for (Action action : kActions) {
        Stored box = ownersBox();
        box.read = false;
        assertVerdict(Verdict::STORAGE_BUSY, requestFor(action), box);
    }
}

// What is stored without an owner is somebody else's, or left over.
void test_a_box_without_an_owner_takes_no_commands() {
    for (Action action : kActions) {
        for (Stored box : {openBox(), ownersBox(), offeredBox(),
                           endedBox(End::TIMER), dashboardBox()}) {
            box.hasOwner = false;
            assertVerdict(Verdict::NO_OWNER, requestFor(action), box);
        }
    }
    TEST_ASSERT_EQUAL_STRING("invalid_state", code(Verdict::NO_OWNER));
}

void test_the_first_session_wins() {
    for (Action action : kActions) {
        for (const Stored& box :
             {dashboardBox(), dashboardBox(Phase::OFFERED), wearersBox()}) {
            assertVerdict(Verdict::HELD_BY_OTHER, requestFor(action), box);
            // Also when it names the session the box holds.
            assertVerdict(Verdict::HELD_BY_OTHER, requestFor(action, box.id),
                          box);
            // Or one of the owner's own from before.
            Stored later = box;
            std::strcpy(later.lastId, kId);
            assertVerdict(Verdict::HELD_BY_OTHER, requestFor(action), later);
        }
    }
}

void test_an_open_box_takes_an_offer_and_nothing_else() {
    for (Action action : kActions) {
        assertVerdict(action == Action::OFFER ? Verdict::GO
                                              : Verdict::NO_SESSION,
                      requestFor(action), openBox());
        assertVerdict(action == Action::OFFER ? Verdict::GO
                                              : Verdict::NO_SESSION,
                      requestFor(action, "new"), endedBox(End::OWNER));
    }
}

void test_the_same_offer_again_changes_nothing() {
    const Request offer = requestFor(Action::OFFER);
    assertVerdict(Verdict::DONE, offer, offeredBox());
    assertVerdict(Verdict::DONE, offer, ownersBox());
    // Nor once it has ended, whatever the box does since.
    assertVerdict(Verdict::DONE, offer, endedBox(End::DECLINED));
    Stored cleaned = openBox();
    std::strcpy(cleaned.lastId, kId);
    cleaned.lastEnd = End::EMERGENCY;
    cleaned.lockout = true;
    assertVerdict(Verdict::DONE, offer, cleaned);
}

void test_one_session_at_a_time() {
    const Request offer = requestFor(Action::OFFER, "another");
    assertVerdict(Verdict::SESSION_RUNS, offer, offeredBox());
    assertVerdict(Verdict::SESSION_RUNS, offer, ownersBox());
}

void test_no_offer_within_a_day_of_an_emergency_unlock() {
    Stored box = openBox();
    box.lockout = true;
    assertVerdict(Verdict::LOCKOUT, requestFor(Action::OFFER), box);
}

// The box repeats what the wearer decided until the dashboard has heard it,
// which can take for ever. The owner does not wait for that.
void test_an_offer_does_not_wait_for_the_dashboard() {
    assertVerdict(Verdict::GO, requestFor(Action::OFFER),
                  dashboardBox(Phase::ENDED));
    assertVerdict(Verdict::GO, requestFor(Action::OFFER, "another"),
                  endedBox(End::TIMER));
}

void test_the_dashboards_ended_session_is_set_aside_in_one_text() {
    Aside aside;
    aside.completed = true;
    aside.lockStart = kNow;
    aside.lockEnd = UINT64_MAX;
    std::strcpy(aside.id, "f0e1d2c3-0000-4000-8000-00000000abcd");
    char text[kAsideTextBytes];
    for (const bool completed : {true, false}) {
        aside.completed = completed;
        writeAside(aside, text);
        Aside back;
        back.completed = !completed;
        TEST_ASSERT_TRUE(readAside(text, back));
        TEST_ASSERT_EQUAL(completed, back.completed);
        TEST_ASSERT_TRUE(back.lockStart == aside.lockStart);
        TEST_ASSERT_TRUE(back.lockEnd == aside.lockEnd);
        TEST_ASSERT_EQUAL_STRING(aside.id, back.id);
    }
    // The longest text fits.
    aside.lockStart = UINT64_MAX;
    writeAside(aside, text);
    TEST_ASSERT_EQUAL_size_t(kAsideTextBytes - 1, std::strlen(text));

    for (const char* damaged :
         {static_cast<const char*>(nullptr), "", "c", "d1", "d1,2", "d1,2,",
          "x1,2,id", "1,2,id", "c,id", "c1;2;id"}) {
        Aside back;
        TEST_ASSERT_FALSE(readAside(damaged, back));
    }
}

void test_only_the_named_session_is_changed() {
    for (Action action :
         {Action::SET_TIME, Action::BREAK, Action::BREAK_END, Action::UNLOCK}) {
        assertVerdict(Verdict::NO_SESSION, requestFor(action, "another"),
                      ownersBox());
        assertVerdict(Verdict::NO_SESSION, requestFor(action, "another"),
                      offeredBox());
    }
}

void test_an_offer_can_only_be_withdrawn() {
    assertVerdict(Verdict::WITHDRAWN, requestFor(Action::UNLOCK),
                  offeredBox());
    for (Action action : {Action::SET_TIME, Action::BREAK, Action::BREAK_END}) {
        assertVerdict(Verdict::NOT_ACCEPTED, requestFor(action), offeredBox());
    }
}

void test_an_unlock_can_be_sent_again() {
    const Request unlock = requestFor(Action::UNLOCK);
    assertVerdict(Verdict::GO, unlock, ownersBox());
    assertVerdict(Verdict::DONE, unlock, endedBox(End::OWNER));
    assertVerdict(Verdict::DONE, unlock, endedBox(End::TIMER));
    // The paddle is stuck: the motor may try once more.
    Now now = at();
    now.paddleLocked = true;
    assertVerdict(Verdict::GO, unlock, endedBox(End::OWNER), now);
    // Not while the owner has a later session: that one has its own id.
    Stored box = ownersBox();
    std::strcpy(box.lastId, "earlier");
    assertVerdict(Verdict::DONE, requestFor(Action::UNLOCK, "earlier"), box,
                  now);
}

void test_the_time_is_limited_while_emergency_unlock_is_off() {
    Stored box = ownersBox();
    box.emergencyUnlock = false;
    const auto setTime = [](std::uint64_t duration, bool emergencyUnlock) {
        return requestFor(Action::SET_TIME, kId, duration, emergencyUnlock);
    };
    assertVerdict(Verdict::GO, setTime(kLockedInMaxMs, false), box);
    assertVerdict(Verdict::TOO_LONG, setTime(kLockedInMaxMs + 1, false), box);
    // Switching it on lifts the limit.
    assertVerdict(Verdict::GO, setTime(kLockedInMaxMs + 1, true), box);
    box.emergencyUnlock = true;
    assertVerdict(Verdict::GO, setTime(kDurationMaxMs, false), box);
}

void test_a_break_opens_the_box_until_the_time_is_up() {
    const Request start = requestFor(Action::BREAK);
    Stored box = ownersBox();
    assertVerdict(Verdict::GO, start, box, at(box.lockEnd - 1));
    assertVerdict(Verdict::TIME_IS_UP, start, box, at(box.lockEnd));
    // More time can still be set then.
    assertVerdict(Verdict::GO, requestFor(Action::SET_TIME), box,
                  at(box.lockEnd + kHour));
    box.onBreak = true;
    assertVerdict(Verdict::DONE, start, box);
    assertVerdict(Verdict::DONE, start, box, at(box.lockEnd));
}

void test_a_break_is_ended_once() {
    const Request end = requestFor(Action::BREAK_END);
    Stored box = ownersBox();
    assertVerdict(Verdict::NOT_ON_BREAK, end, box);
    box.onBreak = true;
    assertVerdict(Verdict::GO, end, box);
    box.breakEnding = true;
    assertVerdict(Verdict::DONE, end, box);
}

void test_every_refusal_has_a_code_of_the_contract() {
    JsonObjectConst errors = protocol["errors"];
    for (int value = 0; value <= static_cast<int>(Verdict::NOT_STORED);
         ++value) {
        const Verdict verdict = static_cast<Verdict>(value);
        if (succeeded(verdict)) {
            TEST_ASSERT_EQUAL_STRING("", code(verdict));
            TEST_ASSERT_EQUAL_STRING("", message(verdict));
            continue;
        }
        TEST_ASSERT_FALSE_MESSAGE(errors[code(verdict)].isNull(),
                                  code(verdict));
        TEST_ASSERT_GREATER_THAN(0, std::strlen(message(verdict)));
        TEST_ASSERT_TRUE(std::strcmp(message(verdict), "Refused") != 0);
        // It goes into a JSON answer as it is.
        TEST_ASSERT_NULL(std::strpbrk(message(verdict), "\"\\"));
    }
}

// --- The status ---

// Byte for byte: test_owner_key signs the same texts.
void test_the_status_is_written_as_in_the_contract() {
    int locked = 0;
    int ended = 0;
    for (JsonObjectConst vector :
         protocol["vectors"]["statuses"].as<JsonArrayConst>()) {
        const char* text = vector["status"];
        JsonDocument status;
        TEST_ASSERT_TRUE(deserializeJson(status, text) ==
                         DeserializationError::Ok);
        Stored box;
        if (status["state"] == "locked") {
            box = ownersBox();
            box.timeDisplay = !status["left"].isNull();
            box.lockEnd = kNow + (status["left"] | 5000ULL);
            box.emergencyUnlock = status["emergency"] == "on";
            ++locked;
        } else {
            TEST_ASSERT_EQUAL_STRING("lockout", status["state"]);
            box = endedBox(End::EMERGENCY);
            box.lockout = true;
            ++ended;
        }
        Sensors sensors;
        sensors.paddleLocked = status["paddle"];
        sensors.backplateClosed = status["backplate"];
        TEST_ASSERT_EQUAL_STRING(
            text, statusOf(box, sensors, status["event"]).c_str());
    }
    TEST_ASSERT_GREATER_THAN(0, locked);
    TEST_ASSERT_GREATER_THAN(0, ended);
}

void test_the_status_names_the_state_of_the_contract() {
    Stored onBreak = ownersBox();
    onBreak.onBreak = true;
    Stored timeUp = ownersBox();
    timeUp.lockEnd = kNow;
    Stored lockout = openBox();
    lockout.lockout = true;
    const struct {
        const char* state;
        Stored box;
    } states[] = {
        {"open", openBox()},           {"open", endedBox(End::OWNER)},
        {"offered", offeredBox()},     {"locked", ownersBox()},
        {"break", onBreak},            {"ready", timeUp},
        {"lockout", lockout},          {"in_use", wearersBox()},
        {"in_use", dashboardBox()},
        {"in_use", dashboardBox(Phase::OFFERED)},
    };
    JsonObjectConst names = protocol["status"]["fields"]["state"]["values"];
    TEST_ASSERT_EQUAL(7, names.size());
    for (const auto& state : states) {
        TEST_ASSERT_FALSE_MESSAGE(names[state.state].isNull(), state.state);
        TEST_ASSERT_EQUAL_STRING(state.state, readStatus(state.box)["state"]);
    }
}

void test_the_status_tells_how_the_last_session_ended() {
    JsonObjectConst names = protocol["status"]["fields"]["end"]["values"];
    TEST_ASSERT_EQUAL(6, names.size());
    for (int value = 0; value <= static_cast<int>(End::EMERGENCY); ++value) {
        const End end = static_cast<End>(value);
        const JsonDocument status = readStatus(endedBox(end));
        TEST_ASSERT_EQUAL_STRING(endText(end), status["end"]);
        TEST_ASSERT_FALSE_MESSAGE(names[endText(end)].isNull(), endText(end));
        TEST_ASSERT_EQUAL_STRING(kId, status["sessionId"]);
    }
    // While someone else uses the box as well.
    Stored box = dashboardBox();
    std::strcpy(box.lastId, kId);
    box.lastEnd = End::DECLINED;
    JsonDocument status = readStatus(box);
    TEST_ASSERT_EQUAL_STRING(kId, status["sessionId"]);
    TEST_ASSERT_EQUAL_STRING("declined", status["end"]);
    // A new session has not ended.
    box = offeredBox();
    std::strcpy(box.lastId, "earlier");
    box.lastEnd = End::DECLINED;
    status = readStatus(box);
    TEST_ASSERT_EQUAL_STRING(kId, status["sessionId"]);
    TEST_ASSERT_EQUAL_STRING("", status["end"]);
}

void test_the_status_never_tells_about_the_session_of_others() {
    for (const Stored& box :
         {dashboardBox(), dashboardBox(Phase::OFFERED), wearersBox()}) {
        const JsonDocument status = readStatus(box);
        TEST_ASSERT_EQUAL_STRING("", status["sessionId"]);
        TEST_ASSERT_TRUE(status["left"].isNull());
        TEST_ASSERT_TRUE(status["clock"]);
    }
}

void test_the_time_left_is_told_unless_the_session_hides_it() {
    TEST_ASSERT_TRUE(readStatus(offeredBox())["left"] == 2 * kHour);
    Stored box = ownersBox();
    TEST_ASSERT_TRUE(readStatus(box)["left"] == kHour);
    TEST_ASSERT_TRUE(readStatus(box, box.lockEnd - 1)["left"] == 1);
    TEST_ASSERT_TRUE(readStatus(box, box.lockEnd + kHour)["left"] == 0);
    TEST_ASSERT_TRUE(readStatus(openBox())["left"].isNull());

    box.timeDisplay = false;
    TEST_ASSERT_TRUE(readStatus(box)["left"].isNull());
    TEST_ASSERT_TRUE(readStatus(box, box.lockEnd)["left"].isNull());
    Stored offered = offeredBox();
    offered.timeDisplay = false;
    TEST_ASSERT_TRUE(readStatus(offered)["left"].isNull());
}

void test_the_status_says_whether_the_wearer_can_get_out() {
    Stored box = ownersBox();
    box.emergencyUnlock = false;
    TEST_ASSERT_EQUAL_STRING("off", readStatus(box)["emergency"]);
    box = offeredBox();
    box.emergencyUnlock = false;
    TEST_ASSERT_EQUAL_STRING("off", readStatus(box)["emergency"]);
    box = dashboardBox();
    box.emergencyUnlock = false;
    TEST_ASSERT_EQUAL_STRING("off", readStatus(box)["emergency"]);
    // The setting of a session that is over, or that the wearer's own lock
    // does not follow, says nothing.
    box = wearersBox();
    box.emergencyUnlock = false;
    TEST_ASSERT_EQUAL_STRING("on", readStatus(box)["emergency"]);
    box = endedBox(End::TIMER);
    box.emergencyUnlock = false;
    TEST_ASSERT_EQUAL_STRING("on", readStatus(box)["emergency"]);
}

// The answer around it has to fit one RAD BLE message, so its length is known
// (services/rad_ble.cpp).
void test_the_longest_status_is_known() {
    std::size_t longest = 0;
    for (Stored box : {openBox(), ownersBox(), offeredBox(),
                       endedBox(End::EMERGENCY), dashboardBox(),
                       wearersBox()}) {
        std::strcpy(box.id, std::string(kIdChars, 'a').c_str());
        std::strcpy(box.lastId, box.id);
        box.duration = kDurationMaxMs;
        box.lockEnd = kNow + kDurationMaxMs;
        box.emergencyUnlock = false;
        box.clockLost = true;
        for (bool lockout : {false, true}) {
            box.lockout = lockout;
            const std::string text = statusOf(box, Sensors{}, UINT32_MAX);
            longest = std::max(longest, text.size());
            char output[kStatusTextBytes];
            TEST_ASSERT_EQUAL(0, writeStatus(box, kNow, Sensors{}, UINT32_MAX,
                                             output, text.size()));
        }
    }
    TEST_ASSERT_EQUAL(kStatusTextChars, longest);
}

// --- The clock ---

// A session as accept() stores it.
Times acceptedAt(std::uint64_t nowMs, std::uint64_t durationMs) {
    Times times;
    times.lockStart = nowMs;
    times.lockEnd = nowMs + durationMs;
    times.timeLeft = durationMs;
    return times;
}

void test_a_box_that_kept_its_clock_changes_nothing() {
    // Accepted on a real date, and on a clock that was never set.
    for (std::uint64_t startMs : {kNow, kUnset}) {
        Times times = acceptedAt(startMs, 2 * kHour);
        times.breakLast = startMs;
        const std::uint64_t end = times.lockEnd;
        // Right after the wearer accepted, later, and after the end. The note
        // is ten minutes old, or four hours after deep sleep.
        for (std::uint64_t ran : {0 * kHour, 1 * kHour, 2 * kHour, 9 * kHour}) {
            for (std::uint64_t later : {0 * kHour, 10 * kMinuteMs, 4 * kHour}) {
                noteTimeLeft(times, startMs + ran);
                TEST_ASSERT_FALSE(restartAfterClockLoss(
                    times, 2 * kHour, startMs + ran + later));
            }
        }
        TEST_ASSERT_TRUE(times.lockEnd == end);
        TEST_ASSERT_FALSE(times.clockLost);
    }
}

void test_a_lost_clock_goes_on_with_the_time_that_was_left() {
    Times times = acceptedAt(kNow, 2 * kHour);
    noteTimeLeft(times, kNow + 90 * kMinuteMs);
    TEST_ASSERT_TRUE(times.timeLeft == 30 * kMinuteMs);
    TEST_ASSERT_TRUE(restartAfterClockLoss(times, 2 * kHour, kUnset));
    TEST_ASSERT_TRUE(times.lockStart == kUnset);
    TEST_ASSERT_TRUE(times.lockEnd == kUnset + 30 * kMinuteMs);
    TEST_ASSERT_TRUE(times.keptStart == kNow);
    TEST_ASSERT_TRUE(times.keptEnd == kNow + 2 * kHour);
    TEST_ASSERT_TRUE(times.clockLost);
    TEST_ASSERT_TRUE(times.breakStart == 0);
    TEST_ASSERT_TRUE(times.breakLast == 0);

    // It ends after that time, and does not start again with the box.
    noteTimeLeft(times, kUnset + 10 * kMinuteMs);
    TEST_ASSERT_FALSE(
        restartAfterClockLoss(times, 2 * kHour, kUnset + 12 * kMinuteMs));
    // Without power once more. The end on the real date is still kept.
    TEST_ASSERT_TRUE(restartAfterClockLoss(times, 2 * kHour, kUnset));
    TEST_ASSERT_TRUE(times.lockEnd == kUnset + 20 * kMinuteMs);
    TEST_ASSERT_TRUE(times.keptStart == kNow);
    TEST_ASSERT_TRUE(times.keptEnd == kNow + 2 * kHour);
}

// The box tells a second loss by the end alone, because its clock is at 1970
// before and after it. The time from the note is always the shorter one.
void test_every_lost_clock_is_noticed() {
    for (std::uint64_t ran = 0; ran <= 2 * kHour; ran += 10 * kMinuteMs) {
        Times times = acceptedAt(kUnset, 2 * kHour);
        noteTimeLeft(times, kUnset + ran);
        const std::uint64_t left = times.timeLeft;
        // A start takes a while, and the clock runs meanwhile.
        const std::uint64_t startMs = kUnset / 2;
        TEST_ASSERT_TRUE(restartAfterClockLoss(times, 2 * kHour, startMs));
        TEST_ASSERT_TRUE(times.lockEnd == startMs + left);
        // The box never had the time, so there is no real end to go back to.
        TEST_ASSERT_TRUE(times.keptEnd == 0);
    }
}

// Nothing but the note says how much was left, so a box without one goes on
// with everything the owner had set.
void test_a_missing_note_counts_as_the_whole_duration() {
    for (std::uint64_t noted : {std::uint64_t{0}, 3 * kHour, UINT64_MAX}) {
        Times times = acceptedAt(kNow, 2 * kHour);
        times.timeLeft = noted;
        TEST_ASSERT_TRUE(restartAfterClockLoss(times, 2 * kHour, kUnset));
        TEST_ASSERT_TRUE(times.lockEnd == kUnset + 2 * kHour);
    }
}

// The owner had set one more hour at the end. That hour counts from then on,
// not what was left before.
void test_the_time_set_last_counts() {
    for (std::uint64_t set : {kHour, 30 * kHour}) {
        Times times = acceptedAt(kNow, kDayMs);
        noteTimeLeft(times, kNow + 23 * kHour);
        setTimeLeft(times, set, kNow + 23 * kHour);
        TEST_ASSERT_TRUE(times.lockEnd == kNow + 23 * kHour + set);
        TEST_ASSERT_TRUE(restartAfterClockLoss(times, set, kUnset));
        TEST_ASSERT_TRUE(times.lockEnd == kUnset + set);
    }
}

// Seven days are the limit without emergency unlock because nobody but the
// owner opens such a box, and the owner's app may be gone for good. So the time
// runs out by itself, also for a wearer who cannot get the box onto Wi-Fi and
// whose battery is empty now and then.
void test_an_empty_battery_now_and_then_does_not_keep_the_wearer_in() {
    constexpr std::uint64_t kWeek = 7 * kDayMs;
    constexpr std::uint64_t kOneCharge = 6 * kDayMs;
    std::uint64_t nowMs = kNow;
    Times times = acceptedAt(nowMs, kWeek);
    std::uint64_t lockedMs = 0;
    for (int charge = 0; charge < 5 && times.lockEnd > nowMs; ++charge) {
        // The box runs for six days, or until its time is up, and writes down
        // what is left on the way.
        const std::uint64_t ran =
            std::min(kOneCharge, times.lockEnd - nowMs);
        for (std::uint64_t at = 0; at < ran; at += 4 * kHour) {
            noteTimeLeft(times, nowMs + at);
        }
        lockedMs += ran;
        nowMs += ran;
        if (times.lockEnd <= nowMs) break;
        // The battery is empty. Charged, the box starts at 1970.
        nowMs = kUnset;
        restartAfterClockLoss(times, kWeek, nowMs);
    }
    // A day more for what the box had not stored yet.
    TEST_ASSERT_TRUE_MESSAGE(
        lockedMs <= kWeek + kDayMs,
        (std::to_string(lockedMs / kDayMs) + " days locked in").c_str());
}

// Holding the lock button switches the box off. A new break each time would
// keep it open for as long as the wearer likes.
void test_a_break_goes_on_with_what_was_left_of_it() {
    Times times = acceptedAt(kNow, 5 * kHour);
    times.breakStart = kNow + kHour;
    times.breakLast = kNow + kHour + kMinuteMs;
    TEST_ASSERT_TRUE(restartAfterClockLoss(times, 5 * kHour, kUnset));
    TEST_ASSERT_TRUE(times.breakStart == kUnset);
    TEST_ASSERT_TRUE(times.breakLast == kUnset);
    TEST_ASSERT_TRUE(times.breakUsed == kMinuteMs);
    // Two more minutes of it, and off again.
    times.breakLast = kUnset + 2 * kMinuteMs;
    TEST_ASSERT_TRUE(restartAfterClockLoss(times, 5 * kHour, kUnset));
    TEST_ASSERT_TRUE(times.breakUsed == 3 * kMinuteMs);
    // A start that lost power half way had written one of the two.
    times.breakStart = kNow + kHour;
    times.breakLast = kUnset;
    TEST_ASSERT_TRUE(restartAfterClockLoss(times, 5 * kHour, kUnset));
    times.breakStart = kUnset;
    times.breakLast = kNow + kHour;
    TEST_ASSERT_TRUE(restartAfterClockLoss(times, 5 * kHour, kUnset));
    TEST_ASSERT_TRUE(times.breakUsed == 3 * kMinuteMs);
}

void test_the_wait_for_the_next_break_goes_on() {
    constexpr std::uint64_t kEvery = 3 * kHour;
    // No break yet: the wait counts from the start of the lock.
    Times times = acceptedAt(kNow, 9 * kHour);
    noteTimeLeft(times, kNow + kHour);
    TEST_ASSERT_TRUE(restartAfterClockLoss(times, 9 * kHour, kUnset, kEvery));
    TEST_ASSERT_TRUE(times.breakLast == 0);
    TEST_ASSERT_TRUE(times.breakFrom == kUnset + 2 * kHour);
    // Off again half an hour later.
    noteTimeLeft(times, kUnset + 30 * kMinuteMs);
    TEST_ASSERT_TRUE(restartAfterClockLoss(times, 9 * kHour, kUnset, kEvery));
    TEST_ASSERT_TRUE(times.breakFrom == kUnset + 90 * kMinuteMs);
    // And after that time was up.
    noteTimeLeft(times, kUnset + 2 * kHour);
    TEST_ASSERT_TRUE(restartAfterClockLoss(times, 9 * kHour, kUnset, kEvery));
    TEST_ASSERT_TRUE(times.breakFrom == kUnset);

    // From the end of the last break.
    times = acceptedAt(kNow, 9 * kHour);
    times.breakLast = kNow + 4 * kHour;
    noteTimeLeft(times, kNow + 5 * kHour);
    TEST_ASSERT_TRUE(restartAfterClockLoss(times, 9 * kHour, kUnset, kEvery));
    TEST_ASSERT_TRUE(times.breakLast == 0);
    TEST_ASSERT_TRUE(times.breakFrom == kUnset + 2 * kHour);

    // Never longer than the owner set it, whatever is stored.
    times = acceptedAt(kNow, 9 * kHour);
    times.breakLast = kNow + 8 * kHour;
    TEST_ASSERT_TRUE(restartAfterClockLoss(times, 9 * kHour, kUnset, kEvery));
    TEST_ASSERT_TRUE(times.breakFrom == kUnset + kEvery);
}

// A clock that is a little behind a real date is not a lost one. The session
// still never lasts longer than it was set to.
void test_a_clock_set_back_does_not_make_a_session_longer() {
    Times times = acceptedAt(kNow, 2 * kHour);
    TEST_ASSERT_TRUE(
        restartAfterClockLoss(times, 2 * kHour, kNow - 3 * kSecondMs));
    TEST_ASSERT_TRUE(times.lockEnd == kNow - 3 * kSecondMs + 2 * kHour);
    TEST_ASSERT_TRUE(times.lockStart == kNow);
    TEST_ASSERT_FALSE(times.clockLost);
    TEST_ASSERT_TRUE(times.keptEnd == 0);
}

void test_the_real_end_counts_again_when_the_time_is_back() {
    Times times = acceptedAt(kNow, 5 * kHour);
    TEST_ASSERT_TRUE(
        restartAfterClockLoss(times, 5 * kHour, kUnset, 2 * kHour));
    TEST_ASSERT_TRUE(times.breakFrom == kUnset + 2 * kHour);
    const std::int64_t jump = static_cast<std::int64_t>(kNow + 3 * kHour);
    TEST_ASSERT_TRUE(correctTimes(times, jump, false));
    TEST_ASSERT_TRUE(times.lockStart == kNow);
    TEST_ASSERT_TRUE(times.lockEnd == kNow + 5 * kHour);
    TEST_ASSERT_TRUE(times.keptStart == 0);
    TEST_ASSERT_TRUE(times.keptEnd == 0);
    TEST_ASSERT_FALSE(times.clockLost);
    // The wait for the next break goes on by the clock that was set.
    TEST_ASSERT_TRUE(times.breakLast == 0);
    TEST_ASSERT_TRUE(times.breakFrom == kNow + 3 * kHour + kUnset + 2 * kHour);
    // Nothing is left to correct.
    TEST_ASSERT_FALSE(correctTimes(times, 2 * kSecondMs, false));
    // Flash took only some of the times: the same jump again moves the rest.
    times.lockEnd = kUnset + kHour;
    TEST_ASSERT_TRUE(correctTimes(times, jump, true));
    TEST_ASSERT_TRUE(times.lockStart == kNow);
    TEST_ASSERT_TRUE(times.lockEnd == kNow + 3 * kHour + kUnset + kHour);
}

// The clock is set first, and the end follows a moment later. A box that starts
// again in between has a real date and an end from 1970, which has not passed.
void test_an_end_that_has_not_followed_the_clock_has_not_passed() {
    TEST_ASSERT_TRUE(sameClock(kNow, kNow + kHour));
    TEST_ASSERT_TRUE(sameClock(kUnset, 0));
    TEST_ASSERT_FALSE(sameClock(kUnset, kNow));
    TEST_ASSERT_TRUE(timeIsUp(kNow, kNow));
    TEST_ASSERT_TRUE(timeIsUp(kUnset, kUnset + 1));
    TEST_ASSERT_FALSE(timeIsUp(kNow + 1, kNow));
    TEST_ASSERT_FALSE(timeIsUp(kUnset + 2 * kHour, kNow));

    Stored box = ownersBox();
    box.lockEnd = kUnset + 2 * kHour;
    TEST_ASSERT_TRUE(State::LOCKED == stateOf(box, kNow));
    TEST_ASSERT_TRUE(State::READY == stateOf(box, kUnset + 2 * kHour));

    // A session that began on a real date has its end back at once.
    Times times = acceptedAt(kNow, 5 * kHour);
    TEST_ASSERT_TRUE(restartAfterClockLoss(times, 5 * kHour, kUnset));
    noteTimeLeft(times, kUnset + kHour);
    const std::uint64_t backMs = kNow + 2 * kHour;
    TEST_ASSERT_TRUE(restartAfterClockLoss(times, 5 * kHour, backMs));
    TEST_ASSERT_TRUE(times.lockStart == kNow);
    TEST_ASSERT_TRUE(times.lockEnd == kNow + 5 * kHour);
    TEST_ASSERT_TRUE(times.keptEnd == 0);
    TEST_ASSERT_FALSE(times.clockLost);
    // Any other goes on with the time from the note.
    times = acceptedAt(kUnset, 5 * kHour);
    noteTimeLeft(times, kUnset + kHour);
    TEST_ASSERT_TRUE(restartAfterClockLoss(times, 5 * kHour, backMs));
    TEST_ASSERT_TRUE(times.lockStart == backMs);
    TEST_ASSERT_TRUE(times.lockEnd == backMs + 4 * kHour);
    TEST_ASSERT_FALSE(times.clockLost);
}

void test_the_note_says_how_much_is_left() {
    Times times = acceptedAt(kNow, 2 * kHour);
    noteTimeLeft(times, kNow + kHour);
    TEST_ASSERT_TRUE(times.timeLeft == kHour);
    // 0 would stand for a note that is missing.
    for (std::uint64_t ran : {2 * kHour, 3 * kHour}) {
        noteTimeLeft(times, kNow + ran);
        TEST_ASSERT_TRUE(times.timeLeft == 1);
    }
    // An end on another clock says nothing about it.
    times.timeLeft = kHour;
    noteTimeLeft(times, kUnset);
    TEST_ASSERT_TRUE(times.timeLeft == kHour);
    times = acceptedAt(kUnset, 2 * kHour);
    noteTimeLeft(times, kNow);
    TEST_ASSERT_TRUE(times.timeLeft == 2 * kHour);
}

void test_time_set_after_the_clock_was_lost_replaces_the_old_end() {
    Times times = acceptedAt(kNow, 5 * kHour);
    TEST_ASSERT_TRUE(restartAfterClockLoss(times, 5 * kHour, kUnset));
    setTimeLeft(times, kHour, kUnset + kMinuteMs);
    TEST_ASSERT_FALSE(times.clockLost);
    TEST_ASSERT_TRUE(times.timeLeft == kHour);
    const std::int64_t jump = static_cast<std::int64_t>(kNow + 9 * kHour);
    TEST_ASSERT_TRUE(correctTimes(times, jump, false));
    TEST_ASSERT_TRUE(times.lockEnd ==
                     kNow + 10 * kHour + kUnset + kMinuteMs);
}

void test_times_from_a_clock_that_was_never_set_move_with_it() {
    const std::int64_t jump = static_cast<std::int64_t>(kNow);
    // Also when the box has restarted since the wearer accepted.
    for (bool madeInThisRun : {false, true}) {
        Times times = acceptedAt(kUnset, 2 * kHour);
        times.breakStart = kUnset + kMinuteMs;
        TEST_ASSERT_TRUE(correctTimes(times, jump, madeInThisRun));
        TEST_ASSERT_TRUE(times.lockStart == kNow + kUnset);
        TEST_ASSERT_TRUE(times.lockEnd == kNow + kUnset + 2 * kHour);
        TEST_ASSERT_TRUE(times.breakStart == kNow + kUnset + kMinuteMs);
        TEST_ASSERT_TRUE(times.breakLast == 0);
        TEST_ASSERT_TRUE(times.breakFrom == 0);
        // The jump is made once.
        TEST_ASSERT_FALSE(correctTimes(times, jump, madeInThisRun));
    }
}

void test_a_small_correction_moves_only_the_times_of_this_run() {
    Times times = acceptedAt(kNow, 2 * kHour);
    const std::int64_t back = -4000;
    TEST_ASSERT_FALSE(correctTimes(times, back, false));
    TEST_ASSERT_TRUE(times.lockEnd == kNow + 2 * kHour);
    TEST_ASSERT_TRUE(correctTimes(times, back, true));
    TEST_ASSERT_TRUE(times.lockStart == kNow - 4000);
    TEST_ASSERT_TRUE(times.lockEnd == kNow + 2 * kHour - 4000);
    // "Not set" stays "not set", and nothing becomes it.
    TEST_ASSERT_TRUE(times.breakStart == 0);
    times.breakLast = 1000;
    TEST_ASSERT_TRUE(correctTimes(times, back, true));
    TEST_ASSERT_TRUE(times.breakLast == 1);
}

int main() {
    std::ifstream file(kProtocolPath);
    std::stringstream text;
    text << file.rdbuf();
    UNITY_BEGIN();
    if (deserializeJson(protocol, text.str()) != DeserializationError::Ok) {
        std::printf("%s is missing\n", kProtocolPath);
        return 1;
    }
    RUN_TEST(test_the_limits_are_those_of_the_contract);
    RUN_TEST(test_the_commands_of_the_contract_are_taken);
    RUN_TEST(test_each_action_takes_its_own_fields);
    RUN_TEST(test_a_short_offer_has_the_defaults_of_the_contract);
    RUN_TEST(test_a_full_offer_is_read);
    RUN_TEST(test_numbers_out_of_range_are_refused);
    RUN_TEST(test_switches_are_true_or_false);
    RUN_TEST(test_a_session_id_has_letters_digits_and_dashes);
    RUN_TEST(test_names_have_at_most_32_bytes);
    RUN_TEST(test_a_command_that_is_not_whole_is_refused);
    RUN_TEST(test_no_more_than_seven_days_without_emergency_unlock);
    RUN_TEST(test_emergency_unlock_is_never_switched_off_during_a_session);
    RUN_TEST(test_the_next_command_starts_fresh);
    RUN_TEST(test_a_stored_state_has_a_phase);
    RUN_TEST(test_the_holder_is_who_started_the_session);
    RUN_TEST(test_a_locked_box_always_has_a_holder);
    RUN_TEST(test_the_wearers_lock_is_theirs_from_the_press);
    RUN_TEST(test_an_offer_can_meet_the_wearers_own_lock);
    RUN_TEST(test_a_session_ended_by_emergency_unlock_holds_nothing);
    RUN_TEST(test_nothing_is_done_when_the_lock_state_cannot_be_read);
    RUN_TEST(test_a_box_without_an_owner_takes_no_commands);
    RUN_TEST(test_the_first_session_wins);
    RUN_TEST(test_an_open_box_takes_an_offer_and_nothing_else);
    RUN_TEST(test_the_same_offer_again_changes_nothing);
    RUN_TEST(test_one_session_at_a_time);
    RUN_TEST(test_no_offer_within_a_day_of_an_emergency_unlock);
    RUN_TEST(test_an_offer_does_not_wait_for_the_dashboard);
    RUN_TEST(test_the_dashboards_ended_session_is_set_aside_in_one_text);
    RUN_TEST(test_only_the_named_session_is_changed);
    RUN_TEST(test_an_offer_can_only_be_withdrawn);
    RUN_TEST(test_an_unlock_can_be_sent_again);
    RUN_TEST(test_the_time_is_limited_while_emergency_unlock_is_off);
    RUN_TEST(test_a_break_opens_the_box_until_the_time_is_up);
    RUN_TEST(test_a_break_is_ended_once);
    RUN_TEST(test_every_refusal_has_a_code_of_the_contract);
    RUN_TEST(test_the_status_is_written_as_in_the_contract);
    RUN_TEST(test_the_status_names_the_state_of_the_contract);
    RUN_TEST(test_the_status_tells_how_the_last_session_ended);
    RUN_TEST(test_the_status_never_tells_about_the_session_of_others);
    RUN_TEST(test_the_time_left_is_told_unless_the_session_hides_it);
    RUN_TEST(test_the_status_says_whether_the_wearer_can_get_out);
    RUN_TEST(test_the_longest_status_is_known);
    RUN_TEST(test_a_box_that_kept_its_clock_changes_nothing);
    RUN_TEST(test_a_lost_clock_goes_on_with_the_time_that_was_left);
    RUN_TEST(test_every_lost_clock_is_noticed);
    RUN_TEST(test_a_missing_note_counts_as_the_whole_duration);
    RUN_TEST(test_the_time_set_last_counts);
    RUN_TEST(test_an_empty_battery_now_and_then_does_not_keep_the_wearer_in);
    RUN_TEST(test_a_break_goes_on_with_what_was_left_of_it);
    RUN_TEST(test_the_wait_for_the_next_break_goes_on);
    RUN_TEST(test_a_clock_set_back_does_not_make_a_session_longer);
    RUN_TEST(test_the_real_end_counts_again_when_the_time_is_back);
    RUN_TEST(test_an_end_that_has_not_followed_the_clock_has_not_passed);
    RUN_TEST(test_the_note_says_how_much_is_left);
    RUN_TEST(test_time_set_after_the_clock_was_lost_replaces_the_old_end);
    RUN_TEST(test_times_from_a_clock_that_was_never_set_move_with_it);
    RUN_TEST(test_a_small_correction_moves_only_the_times_of_this_run);
    return UNITY_END();
}

#!/usr/bin/env python3
"""Play the sign-in of runMqttConnection on a box that may have no time.

On a clock at 1970 no certificate is valid. A box that lost its clock and
started without a network has to ask for the time once the network is there:
without it every sign-in fails until the next start.
"""
import subprocess
import tempfile
import unittest
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / "firmware/src/state/LKBX.wifi.cpp"

HARNESS = r'''
#include <cassert>
#include <cstdint>
#include <string>

#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
constexpr int portTICK_PERIOD_MS = 1;
constexpr int WL_CONNECTED = 3, WL_DISCONNECTED = 6;
constexpr uint32_t kNever = 0xffffffff, kDayMs = 24u * 60 * 60 * 1000;

// What the box finds. Times are milliseconds since the sign-in began.
uint32_t nowMs = 0, networkAtMs = 0, dashboardAtMs = 0, connectedAtMs = kNever;
bool clockSet = false;
// What it did, one letter each: d and e are the events it sent (Done, Error),
// t and T a question for the time (failed, answered), s and S a sign-in, r the
// reading of its state once it is connected.
std::string did;
uint32_t signedInMs = 0;

struct Endless {};
void pass(uint32_t ms) {
    nowMs += ms;
    if (nowMs > kDayMs) throw Endless{};
}
bool reachable() { return nowMs >= networkAtMs && nowMs >= dashboardAtMs; }

uint32_t millis() { return nowMs; }
void vTaskDelay(uint32_t ticks) { pass(ticks); }
struct WiFiClass {
    static int status() {
        return nowMs >= networkAtMs ? WL_CONNECTED : WL_DISCONNECTED;
    }
};
bool isWallClockSet() { return clockSet; }
bool updateTime() {
    pass(1500);
    const bool answered = reachable();
    if (answered) clockSet = true;
    did += answered ? 'T' : 't';
    return answered;
}
struct AuthResponse {
    bool valid = false, rejected = false, rateLimited = false;
};
AuthResponse getAuthToken() {
    pass(700);
    AuthResponse response;
    response.valid = clockSet && reachable();
    did += response.valid ? 'S' : 's';
    if (response.valid) signedInMs = nowMs;
    return response;
}
struct Connected {
    operator bool() const { return nowMs >= connectedAtMs; }
} mqttConnected;
volatile bool bootHttpDone = false;

enum class ErrorT { AUTH_RATE_LIMITED, DASHBOARD_SIGN_IN_FAILED, MQTT_TIMEOUT };
struct Done {};
struct Error {
    ErrorT error;
};
struct Machine {
    void process_event(Done) { did += 'd'; }
    void process_event(Error) { did += 'e'; }
};
namespace Str::Protocol { constexpr char LOCKED[] = "locked"; }
struct SyncOutcome {
    bool freezeChanged = false, serverMissedLock = false;
    int effect = 0;
};
struct Box {
    Machine machine, *sm = &machine;
    void sendMessage(const char *) {}
    void sendActivityLog(const char *) {}
    void confirmServerClear() { did += 'c'; }
    void repeatUnheardBreak(const SyncOutcome &) {}
};
enum class SyncResult { NO_CHANGE, FAILED };
SyncResult syncState(SyncOutcome *) {
    did += 'r';
    return SyncResult::NO_CHANGE;
}
void bumpFreezeDisplayVersion() {}
void applyReconciledOutcome(Box *, const SyncOutcome &) {}
bool isLocked() { return true; }

void runMqttConnection(Box *plkbx, bool returningDevice) {
@CONSTANTS@
    bool bootPending = true;
@SIGN_IN@
    connectedAtMs = nowMs + 1000;
@CONNECTED@

struct Start {
    bool clock;
    uint32_t network, dashboard;
    bool returning = true;
};
std::string play(const Start &start) {
    nowMs = 0;
    connectedAtMs = kNever;
    did.clear();
    clockSet = start.clock;
    networkAtMs = start.network;
    dashboardAtMs = start.dashboard;
    Box box;
    try {
        runMqttConnection(&box, start.returning);
    } catch (const Endless &) {
        did += " never";
    }
    return did;
}

int main() {
    constexpr uint32_t kMinute = 60000;
    // The clock is lost and there is no network yet: the box carries on, and
    // asks for the time once the network is there. One question is enough.
    assert(play({false, kMinute, 0}) == "dTSr");
    assert(signedInMs < kMinute + 10000);
    // The network is back before the dashboard can be reached.
    const std::string waited = play({false, kMinute, 2 * kMinute});
    assert(waited.find('s') == std::string::npos);
    assert(waited.substr(waited.size() - 4) == "tTSr");
    // The clock survived: signing in needs nothing, and the time is asked for
    // once the box is connected.
    assert(play({true, kMinute, 0}) == "dSTr");
    // An ordinary start. The steps before this one have had the time.
    assert(play({true, 0, 0}) == "Sd");
    // They have not: the boot goes on after three attempts, and the box gets
    // there by itself later.
    const std::string late = play({false, 0, kMinute});
    assert(late.substr(0, 4) == "ssse");
    assert(late.substr(late.size() - 3) == "TSr");
    // A new box shows the error page instead.
    assert(play({false, 0, kMinute, false}) == "ssse");
}
'''


def between(text, start, end):
    first = text.index(start)
    return text[first:text.index(end, first)]


class SignInClockTests(unittest.TestCase):
    def test_a_box_without_the_time_asks_for_it_before_it_signs_in(self):
        source = SOURCE.read_text(encoding="utf-8")
        task = between(source, "void LKBX::runMqttConnection(",
                       "void LKBX::startMqttConnectionTask(")
        harness = (
            HARNESS
            .replace("@CONSTANTS@", between(
                task, "    constexpr int AUTH_MAX_ATTEMPTS",
                "    constexpr int MQTT_START_ATTEMPTS"))
            .replace("@SIGN_IN@", between(
                task, "    AuthResponse response;",
                "    // A new box is asked to sign in first:"))
            .replace("@CONNECTED@",
                     task[task.index("    const uint32_t startMs = millis();"):]))
        with tempfile.TemporaryDirectory() as directory:
            cpp = Path(directory) / "sign_in.cpp"
            cpp.write_text(harness, encoding="utf-8")
            executable = Path(directory) / "sign_in.exe"
            subprocess.run(["c++", "-std=gnu++17", str(cpp), "-o", str(executable)],
                           check=True)
            subprocess.run([str(executable)], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()

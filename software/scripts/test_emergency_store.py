#!/usr/bin/env python3
"""Play the dashboard's answers to an emergency unlock with the real record.

utils/emergencyStore.h decides whether the lockout of an emergency unlock
outlasts the dashboard ending the session. The preferences are an in-memory
fake that outlives a restart, as NVS does.
"""
import subprocess
import tempfile
import unittest
from pathlib import Path

from test_clock_correction import FAKE_ARDUINO
from test_settings_cache import FAKE_PREFERENCES

ROOT = Path(__file__).resolve().parents[1] / "firmware"

ARDUINO_STRING = r'''struct String : std::string {
  using std::string::string;
  String(const std::string& text) : std::string(text) {}
  bool isEmpty() const { return empty(); }
};'''

STORE_TEST = r'''
#include <cassert>

#include "Arduino.h"
#include "utils/emergencyStore.h"

bool preferencesBusy = false;

namespace {
constexpr char kSession[] = "session-1";
constexpr char kReport[] = "{\"id\":\"abc\",\"state\":\"emergency\"}";

std::string stored(const char* key) {
  preferences.begin(Keys::base);
  const std::string value =
      preferences.isKey(key) ? preferences.getString(key, "") : String();
  preferences.end();
  return value;
}
bool flag(const char* key) { return stored(key) == "1"; }
bool lockedOut() { return flag(Keys::Base::isEBlocked); }

// The wearer has just used the emergency unlock during a dashboard session.
void emergencyUnlock() {
  preferences.begin(Keys::base);
  preferences.clear();
  preferences.putBool(Keys::Base::isEBlocked, true);
  preferences.putString(Keys::Base::emergencySession, kSession);
  preferences.putString(Keys::Base::emergencyReport, kReport);
  preferences.putBool(Keys::Base::emergencyOwed, true);
  preferences.end();
  emergencyReport::owed.drop();
  emergencyReport::owed.owe(kReport, true);
}

// The dashboard says that the session has ended. True when the lockout stays.
bool sessionEnded() {
  bool read = false;
  const bool stays = emergencyLockoutOutlastsClear(read);
  assert(read);
  assert(stays == lockedOut());
  assert(stored(Keys::Base::emergencySession).empty());
  return stays;
}

void theDashboardEndedItBeforeTheReportWentOut() {
  emergencyUnlock();
  emergencyReport::owed.onAttempt(-1, 1000);
  assert(!sessionEnded());
  assert(!emergencyReport::owed.isOwed());
  assert(!flag(Keys::Base::emergencyOwed));
  assert(stored(Keys::Base::emergencyReport).empty());
}

void theAcknowledgementCameFirst() {
  emergencyUnlock();
  emergencyReport::owed.onAttempt(7, 1000);
  emergencyReport::owed.onPublished(7);
  assert(sessionEnded());
  assert(!emergencyReport::owed.isOwed());
  assert(stored(Keys::Base::emergencyReport).empty());
}

void theAnswerCameFirst() {
  emergencyUnlock();
  emergencyReport::owed.onAttempt(7, 1000);
  assert(sessionEnded());
  // The report stays owed, in flash too, until the acknowledgement.
  assert(emergencyReport::owed.isOwed());
  assert(flag(Keys::Base::emergencyOwed));
  assert(stored(Keys::Base::emergencyReport) == kReport);
  // The same answer again, from the state read, changes nothing.
  assert(sessionEnded());
  assert(emergencyReport::owed.isOwed());
  emergencyReport::owed.onPublished(7);
  assert(!emergencyReport::owed.isOwed());
  assert(sessionEnded());
}

// Another session is an ordinary offer, and says the same about the old one.
void anotherSessionCameFirst() {
  emergencyUnlock();
  emergencyReport::owed.onAttempt(7, 1000);
  assert(refusesEmergencyEndedSessionLocked(kSession));
  assert(!refusesEmergencyEndedSessionLocked("session-2"));
  assert(lockedOut());
  assert(emergencyReport::owed.isOwed());
}

// The connection broke before the acknowledgement. The state read on the next
// one comes before the report, and it decides as after any time away.
void theConnectionBroke() {
  emergencyUnlock();
  emergencyReport::owed.onAttempt(7, 1000);
  emergencyReport::owed.onConnected();
  assert(!sessionEnded());
}
}  // namespace

int main() {
  theDashboardEndedItBeforeTheReportWentOut();
  theAcknowledgementCameFirst();
  theAnswerCameFirst();
  anotherSessionCameFirst();
  theConnectionBroke();
}
'''


class EmergencyStoreTests(unittest.TestCase):
    def test_what_the_end_of_the_session_does_to_the_lockout(self):
        with tempfile.TemporaryDirectory() as directory:
            temp = Path(directory)
            alias = "using String = std::string;"
            self.assertIn(alias, FAKE_PREFERENCES)
            (temp / "Preferences.h").write_text(
                FAKE_PREFERENCES.replace(alias, ARDUINO_STRING))
            (temp / "Arduino.h").write_text(FAKE_ARDUINO)
            (temp / "esp_log.h").write_text("#pragma once\n")
            (temp / "test.cpp").write_text(STORE_TEST)
            subprocess.run([
                "c++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                f"-I{temp}", f"-I{ROOT / 'src'}",
                f"-I{ROOT / 'lib/LockboxSecurity/src'}",
                str(temp / "test.cpp"),
                str(ROOT / "src/services/settings.cpp"),
                "-o", str(temp / "test"),
            ], check=True)
            subprocess.run([str(temp / "test")], check=True)


if __name__ == "__main__":
    unittest.main()

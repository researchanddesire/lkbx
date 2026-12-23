#!/usr/bin/env python3
"""Compile the real preferences wrapper against a counting in-memory NVS fake."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1] / "firmware"

FAKE_PREFERENCES = r'''
#pragma once
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
using String = std::string;
using SemaphoreHandle_t = void*;
inline void* xSemaphoreCreateMutex() { return nullptr; }
class Preferences {
 public:
  // missingStrings counts reads of string keys that are not stored: the
  // Arduino core logs an error for each one (rad-app#3418).
  int opens = 0, reads = 0, missingStrings = 0;
  bool failOpen = false, failWrite = false;
  // Power goes at the write after this many, unless negative.
  struct PowerLoss {};
  int writesLeft = -1;
  std::string ns;
  std::map<std::string, std::string> values;
  std::string name(const char* key) { return ns + "/" + key; }
  void write() {
    if (writesLeft == 0) throw PowerLoss{};
    if (writesLeft > 0) --writesLeft;
  }
  bool begin(const char* name, bool = false) {
    ++opens; ns = name; return !failOpen;
  }
  void end() {}
  bool isKey(const char* key) { return values.count(name(key)); }
  String getString(const char* key, const char* fallback = "") {
    ++reads;
    if (!isKey(key)) { ++missingStrings; return fallback; }
    return values[name(key)];
  }
  bool getBool(const char* key, bool fallback = false) {
    ++reads; return isKey(key) ? values[name(key)] == "1" : fallback;
  }
  uint64_t getULong64(const char* key, uint64_t fallback = 0) {
    ++reads; return isKey(key) ? std::stoull(values[name(key)]) : fallback;
  }
  size_t putString(const char* key, const char* value) {
    if (failWrite) return 0;
    write();
    values[name(key)] = value; return 1;
  }
  size_t putBool(const char* key, bool value) { return putString(key, value ? "1" : "0"); }
  size_t putULong64(const char* key, uint64_t value) {
    return putString(key, std::to_string(value).c_str()) ? sizeof(value) : 0;
  }
  size_t getBytesLength(const char* key) {
    return isKey(key) ? values[name(key)].size() : 0;
  }
  size_t getBytes(const char* key, void* into, size_t length) {
    ++reads;
    const std::string& stored = values[name(key)];
    if (stored.size() > length) return 0;
    std::memcpy(into, stored.data(), stored.size());
    return stored.size();
  }
  size_t putBytes(const char* key, const void* value, size_t length) {
    if (failWrite) return 0;
    write();
    values[name(key)].assign(static_cast<const char*>(value), length);
    return length;
  }
  bool remove(const char* key) { write(); return values.erase(name(key)); }
  // Flash erases the entries one by one.
  bool clear() {
    for (auto it = values.begin(); it != values.end();) {
      if (it->first.rfind(ns + "/", 0) == 0) { write(); it = values.erase(it); }
      else ++it;
    }
    return true;
  }
};
'''

CACHE_TEST = r'''
#include <cassert>
#include "BleControlPolicy.h"
#include "services/settings.h"
#include "constants/PerferenceKeys.h"
int main() {
  LockboxPreferences p;
  SessionTiming timing;
  assert(!p.getLockedState());
  assert(p.getSessionTiming(timing));
  assert(timing.lockEnd == 0 && !timing.breakActive);
  assert(!timing.frozen && timing.frozenAt == 0 && timing.freezeReason.empty());
  // A session that was never frozen has no reason stored: no error line.
  assert(p.missingStrings == 0);
  const int reads = p.reads, opens = p.opens;
  for (int i = 0; i < 1000; ++i) {
    assert(!p.getLockedState());
    assert(p.getSessionTiming(timing));
  }
  assert(p.reads == reads && p.opens == opens);

  p.begin(Keys::base); p.putBool(Keys::Base::isLocked, true); p.end();
  assert(p.getLockedState());
  p.begin(Keys::session);
  p.putULong64(Keys::Session::lockStart, 100);
  p.putULong64(Keys::Session::lockEnd, 200);
  p.putULong64(Keys::Session::breakStart, 150);
  p.putULong64(Keys::Session::breakMax, 20);
  p.putBool(Keys::Session::isActiveBreak, true);
  p.putBool(Keys::Session::isFrozen, true);
  p.putULong64(Keys::Session::frozenAt, 175);
  p.putString(Keys::Session::freezeReason, "Paused by test");
  p.end();
  assert(p.getSessionTiming(timing));
  assert(timing.lockStart == 100 && timing.lockEnd == 200);
  assert(timing.breakStart == 150 && timing.breakMax == 20 && timing.breakActive);
  assert(timing.frozen && timing.frozenAt == 175 && timing.freezeReason == "Paused by test");
  const int frozenReads = p.reads, frozenOpens = p.opens;
  for (int i = 0; i < 1000; ++i) {
    assert(p.getSessionTiming(timing) && timing.frozen);
  }
  assert(p.reads == frozenReads && p.opens == frozenOpens);
  p.begin(Keys::session); p.putBool(Keys::Session::isFrozen, false); p.end();
  assert(p.getSessionTiming(timing) && !timing.frozen);
  p.begin(Keys::session); p.remove(Keys::Session::freezeReason); p.end();
  assert(p.getSessionTiming(timing) && timing.freezeReason.empty());
  assert(p.missingStrings == 0);

  // getStoredString: a missing key is empty and never read; a stored one,
  // empty or not, is read as it is.
  p.begin(Keys::session);
  assert(p.getStoredString(Keys::Session::freezeReason).empty());
  p.putString(Keys::Session::freezeReason, "");
  assert(p.getStoredString(Keys::Session::freezeReason).empty());
  p.putString(Keys::Session::freezeReason, "Waiting for Chaster: Tasks pending");
  assert(p.getStoredString(Keys::Session::freezeReason) ==
         "Waiting for Chaster: Tasks pending");
  p.end();
  assert(p.missingStrings == 0);

  p.begin(Keys::base); p.putBool(Keys::Base::isLocked, false); p.end();
  assert(!p.getLockedState());
  p.begin(Keys::session); p.remove(Keys::Session::isActiveBreak); p.end();
  assert(p.getSessionTiming(timing) && !timing.breakActive);
  p.begin(Keys::session); p.clear(); p.end();
  assert(p.getSessionTiming(timing) && timing.lockEnd == 0);

  p.begin(Keys::session); p.putULong64(Keys::Session::lockEnd, 300); p.end();
  p.failOpen = true;
  assert(!p.getSessionTiming(timing));
  p.failOpen = false;
  assert(p.getSessionTiming(timing) && timing.lockEnd == 300);
  p.failWrite = true;
  p.begin(Keys::session); assert(p.putULong64(Keys::Session::lockEnd, 400) == 0); p.end();
  assert(p.getSessionTiming(timing) && timing.lockEnd == 300);
  p.failWrite = false;

  String id, state;
  p.begin(Keys::session); p.putString(Keys::Session::sessionId, "first"); p.end();
  assert(p.getSessionIdentity(id, state) && id == "first");
  p.begin(Keys::session); p.putString(Keys::Session::sessionId, String("second")); p.end();
  assert(p.getSessionIdentity(id, state) && id == "second");

  // The mark of an owner's session is read with the identity, in a build that
  // has owner control.
  String app = "unset";
  assert(p.getSessionIdentity(id, state, &app) && app.empty());
  p.begin(Keys::session); p.putString(Keys::Session::ownerApp, "Sam"); p.end();
  assert(p.getSessionIdentity(id, state, &app) && id == "second");
  assert(app == (lockbox::security::kOwnerControlEnabled ? "Sam" : ""));
  const int identityReads = p.reads, identityOpens = p.opens;
  for (int i = 0; i < 1000; ++i) assert(p.getSessionIdentity(id, state, &app));
  assert(p.reads == identityReads && p.opens == identityOpens);
  p.begin(Keys::session); p.clear(); p.end();
  assert(p.getSessionIdentity(id, state, &app) && id.empty() && app.empty());
  assert(p.missingStrings == 0);
}
'''


class SettingsCacheTests(unittest.TestCase):
    def test_polling_and_all_mutations(self):
        for flags in ((), ("-DLKBX_OWNER_CONTROL",)):
            with self.subTest(flags=flags):
                self.run_cache_test(*flags)

    def run_cache_test(self, *flags):
        with tempfile.TemporaryDirectory() as directory:
            temp = Path(directory)
            (temp / "Preferences.h").write_text(FAKE_PREFERENCES)
            (temp / "Arduino.h").write_text('#include "Preferences.h"\n')
            (temp / "test.cpp").write_text(CACHE_TEST)
            subprocess.run([
                "c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", *flags,
                f"-I{temp}", f"-I{ROOT / 'src'}",
                f"-I{ROOT / 'lib/LockboxSecurity/src'}", str(temp / "test.cpp"),
                str(ROOT / "src/services/settings.cpp"), "-o", str(temp / "test"),
            ], check=True)
            subprocess.run([str(temp / "test")], check=True)

    def test_freeze_reason_is_looked_for_before_it_is_read(self):
        # The freeze reason is stored only for sessions that have been frozen,
        # and the countdown reads it once a second: every reader goes through
        # getStoredString (rad-app#3418).
        direct = re.compile(r"getString\s*\(\s*Keys::Session::freezeReason\b")
        offenders = [
            f"{path.relative_to(ROOT)}:{number}"
            for path in sorted((ROOT / "src").rglob("*"))
            if path.suffix in {".h", ".hpp", ".cpp", ".inc"}
            for number, line in enumerate(
                path.read_text(errors="replace").splitlines(), 1)
            if direct.search(line)
        ]
        self.assertEqual(offenders, [])
        readers = [
            path for path in (ROOT / "src").rglob("*")
            if path.suffix in {".h", ".hpp", ".cpp", ".inc"}
            and "getStoredString(Keys::Session::freezeReason)" in path.read_text(
                errors="replace")
        ]
        self.assertGreaterEqual(len(readers), 5)


if __name__ == "__main__":
    unittest.main()

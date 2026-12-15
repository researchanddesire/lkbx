#ifndef LOCKBOX_STORED_STRING_H
#define LOCKBOX_STORED_STRING_H

// A string key that may not be stored. Reading a string key that does not
// exist makes the Arduino core log an error ("getString(): nvs_get_str len
// fail: <key> NOT_FOUND"), so the key is looked for first and a missing one
// reads as empty. The freeze reason, for example, is written only by a sync
// that carries freeze fields, and the countdown reads it once a second
// (rad-app#3418: about 37 error lines a minute on a locked box).
//
// Generic over the store so the rule can be checked on the host
// (software/scripts/test_settings_cache.py). The key's namespace must be
// open, and the caller holds preferencesMutex.
template <typename Store>
auto storedStringOrEmpty(Store& store, const char* key)
    -> decltype(store.getString(key, "")) {
    using Text = decltype(store.getString(key, ""));
    return store.isKey(key) ? store.getString(key, "") : Text();
}

#endif  // LOCKBOX_STORED_STRING_H

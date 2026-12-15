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
// The return type is deduced in the body: the device compiler (GCC 8) does
// not take a string literal in a function template's signature.
template <typename Store>
auto storedStringOrEmpty(Store& store, const char* key) {
    using Text = decltype(store.getString(key, ""));
    if (!store.isKey(key)) return Text();
    return store.getString(key, "");
}

#endif  // LOCKBOX_STORED_STRING_H

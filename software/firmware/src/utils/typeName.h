#pragma once

// The name of a type, for the log. The compiler puts it into the text of
// __PRETTY_FUNCTION__, which is in flash, so this only says where in that text
// the name begins and how long it is ("%.*s").
//
// Boost.SML's own get_type_name copies every name into internal RAM and keeps
// it there. For the guards and actions of the state machine that was 10.9 KB.
struct TypeName {
    const char* text;
    int length;
};

template <class T>
constexpr TypeName typeText() {
    return {__PRETTY_FUNCTION__, int(sizeof(__PRETTY_FUNCTION__)) - 1};
}

template <class T>
constexpr TypeName typeName() {
    // "constexpr TypeName typeText() [with T = the name]"
    const TypeName whole = typeText<T>();
    int at = 0;
    while (whole.text[at] != '=') ++at;
    at += 2;
    return {whole.text + at, whole.length - at - 1};
}

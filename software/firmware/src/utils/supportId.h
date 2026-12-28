#ifndef LOCKBOX_SUPPORT_ID_H
#define LOCKBOX_SUPPORT_ID_H

#include <cctype>
#include <cstddef>
#include <string>

// The ID on the "Already Paired" page, by which support finds the account a
// box belongs to (rad-app#3696): the last six digits of its MAC address, in
// capitals and without colons, as the admin app and the OSSM show them. It
// only names the box. It is no pairing code and proves nothing, and nothing is
// paired or unlocked on the strength of it.
constexpr std::size_t SUPPORT_ID_LENGTH = 6;

inline std::string supportId(const std::string& mac) {
    std::string digits;
    for (const char c : mac) {
        const auto u = static_cast<unsigned char>(c);
        if (std::isxdigit(u)) digits += static_cast<char>(std::toupper(u));
    }
    if (digits.size() <= SUPPORT_ID_LENGTH) return digits;
    return digits.substr(digits.size() - SUPPORT_ID_LENGTH);
}

#endif  // LOCKBOX_SUPPORT_ID_H

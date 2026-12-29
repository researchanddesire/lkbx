#ifndef LOCKBOX_OWNER_TEXT_H
#define LOCKBOX_OWNER_TEXT_H

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>

#include "constants/Sizes.h"
#include "constants/strings.h"
#include "ui/offerText.h"

// The texts that name the app that controls the box, or asks to
// (LKBX::drawOwnerPage, the Remove Owner page and the page of its offers).
//
// An app gives its own name, up to 32 characters, and 32 capitals in one word
// are wider than the screen. A name is shortened, ending in "...", by as few
// characters as it takes for the text to fit, like the names of an offer
// (ui/offerText.h, with whose helpers it is measured). The native test
// (test_qr_page_text) lays every text out with the font's real metrics.
namespace ownerText {

// drawNotice: the text wraps across the whole screen and has room for five
// lines above the hints.
constexpr int16_t LEFT = Display::Padding::P2;
constexpr int16_t RIGHT = Display::WIDTH - Display::Padding::P4;  // maxWidth
constexpr int MAX_LINES = 5;

constexpr char DEFAULT_APP[] = "The app";

template <typename GlyphOf>
bool fits(GlyphOf glyphOf, const std::string& text) {
    const int lines = offerText::lineCount(glyphOf, text, LEFT, RIGHT);
    return lines > 0 && lines <= MAX_LINES;
}

template <typename GlyphOf>
std::string nameOf(GlyphOf glyphOf, const char* app) {
    const std::string name = offerText::clean(app);
    return offerText::visible(glyphOf, name) ? name : DEFAULT_APP;
}

// before + the app's name + after.
template <typename GlyphOf>
std::string naming(GlyphOf glyphOf, const char* before, const char* app,
                   const char* after) {
    const std::string name = nameOf(glyphOf, app);
    const auto text = [&](size_t keep) {
        return before + offerText::shortened(name, keep) + after;
    };
    // An ordinary name fits whole at once.
    size_t keep = std::min(offerText::characters(name), offerText::LONGEST);
    while (keep > 1 && !fits(glyphOf, text(keep))) keep--;
    return text(keep);
}

// "3 days 4 h 12 min". Rounded up, so that a lock is never longer than the
// page said.
inline std::string lockTime(std::uint64_t ms) {
    constexpr std::uint64_t MINUTE_MS = 60000;
    const auto minutes = static_cast<unsigned long>((ms + MINUTE_MS - 1) /
                                                    MINUTE_MS);
    const unsigned long days = minutes / (24 * 60);
    const unsigned long hours = minutes / 60 % 24;
    char part[16];
    std::string time;
    const auto add = [&](const char* format, unsigned long count) {
        std::snprintf(part, sizeof(part), format, count);
        if (!time.empty()) time += ' ';
        time += part;
    };
    if (days != 0) add(days == 1 ? "%lu day" : "%lu days", days);
    if (hours != 0) add("%lu h", hours);
    if (minutes % 60 != 0 || time.empty()) add("%lu min", minutes % 60);
    return time;
}

// The owner offers a lock. The wearer decides on this page, so it says for how
// long, or for how long at most, and whether they can open the box in an
// emergency. `from` is a name the app gives with every offer. The name the
// wearer allowed stands beside it when it is another one. The lock's own name
// is on the page when everything fits with it.
template <typename GlyphOf>
std::string offering(GlyphOf glyphOf, const char* app, const char* from,
                     const char* lockName, std::uint64_t durationMs,
                     bool timeShown, bool emergencyUnlock) {
    const std::string allowed = nameOf(glyphOf, app);
    const std::string offers = nameOf(glyphOf, from);
    const std::string wants =
        Str::Screen::OWNER_OFFER_WANTS +
        (timeShown         ? lockTime(durationMs)
         : emergencyUnlock ? Str::Screen::OWNER_OFFER_HIDDEN
                           : Str::Screen::OWNER_OFFER_HIDDEN_LIMIT);
    const std::string emergency = emergencyUnlock
                                      ? Str::Screen::OWNER_OFFER_EMERGENCY_ON
                                      : Str::Screen::OWNER_OFFER_EMERGENCY_OFF;
    const auto who = [&](size_t keep) {
        const std::string name = offerText::shortened(offers, keep);
        return offers == allowed ? name
                                 : name + Str::Screen::OWNER_OFFER_VIA +
                                       offerText::shortened(allowed, keep);
    };
    size_t keep = std::min(std::max(offerText::characters(offers),
                                    offerText::characters(allowed)),
                           offerText::LONGEST);
    const std::string name = offerText::clean(lockName);
    if (offerText::visible(glyphOf, name)) {
        const std::string named =
            who(keep) + wants + " (\"" + name + "\")" + emergency;
        if (fits(glyphOf, named)) return named;
    }
    // Both names get shorter together, the longer one first.
    while (keep > 1 && !fits(glyphOf, who(keep) + wants + emergency)) keep--;
    return who(keep) + wants + emergency;
}

}  // namespace ownerText

#endif  // LOCKBOX_OWNER_TEXT_H

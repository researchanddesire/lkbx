#ifndef LOCKBOX_OWNER_TEXT_H
#define LOCKBOX_OWNER_TEXT_H

#include <algorithm>
#include <cstdint>
#include <string>

#include "constants/Sizes.h"
#include "ui/offerText.h"

// The texts that name the app that controls the box, or asks to
// (LKBX::drawOwnerPage and the Remove Owner page).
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

// before + the app's name + after.
template <typename GlyphOf>
std::string naming(GlyphOf glyphOf, const char* before, const char* app,
                   const char* after) {
    std::string name = offerText::clean(app);
    if (!offerText::visible(glyphOf, name)) name = DEFAULT_APP;
    const auto text = [&](size_t keep) {
        return before + offerText::shortened(name, keep) + after;
    };
    // An ordinary name fits whole at once.
    size_t keep = std::min(offerText::characters(name), offerText::LONGEST);
    for (; keep > 1; keep--) {
        const int lines =
            offerText::lineCount(glyphOf, text(keep), LEFT, RIGHT);
        if (lines > 0 && lines <= MAX_LINES) break;
    }
    return text(keep);
}

}  // namespace ownerText

#endif  // LOCKBOX_OWNER_TEXT_H

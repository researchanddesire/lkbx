#ifndef LOCKBOX_BREAK_END_TEXT_H
#define LOCKBOX_BREAK_END_TEXT_H

#include <algorithm>
#include <cstdint>
#include <string>

#include "constants/Sizes.h"
#include "constants/strings.h"
#include "ui/hintOutlines.h"
#include "ui/offerText.h"

// The text of the End Break Requested page (drawBreakEndRequest): the
// dashboard asked the wearer to end a break (`break_ending`), and the break
// page shows who asked above the break countdown (rad-app#3419).
//
// The page used to end in a question ("... is asking you to end your break
// now. Accept?") with Accept as its only answer: the dashboard has no state
// for a refused request, so the page has no second button. The text now says
// what Accept does instead.
//
// The requester is a dashboard username (4 to 24 characters without spaces),
// "Chaster" or "Your dashboard". The text wraps (wrapText) across the screen
// and has room for three lines above the countdown, which the break task
// draws from COUNTDOWN_ROW every 250 ms. An all-capitals 24-character username
// is wider than the column: wrapText then started with an empty line, drew the
// name past the right edge and put the last line under the countdown. So a
// name is shortened, ending in "...", by as few characters as it takes for
// the text to fit, measured with offerText's glyph-table helpers (the same
// measure wrapText and Adafruit_GFX::getTextBounds use), and the native test
// (test_qr_page_text) lays it out with the font's real metrics.
namespace breakEndText {

// drawBreakEndRequest: the text starts at x 12 and wraps at the right margin.
constexpr int16_t LEFT = Display::Padding::P2;
constexpr int16_t RIGHT = Display::WIDTH - Display::Padding::P4;  // maxWidth
constexpr int MAX_LINES = 3;
// The band the break task draws the countdown ("Break ends in", "YOU ARE
// LATE!", two lines at most) in while the request is shown (runBreakTimer):
// a line's height below the text's third line, down to the hints.
constexpr int16_t COUNTDOWN_ROW = 170;
constexpr int16_t COUNTDOWN_HEIGHT =
    Display::HEIGHT - hintOutlines::HEIGHT - COUNTDOWN_ROW;
constexpr size_t LONGEST = 48;  // characters of a name tried at most

constexpr char DEFAULT_REQUESTER[] = "Your dashboard";

inline std::string sentence(const std::string& requester) {
    return requester + Str::Screen::BREAK_END_REQUEST_ASKED;
}

template <typename GlyphOf>
bool fits(GlyphOf glyphOf, const std::string& text) {
    const int lines = offerText::lineCount(glyphOf, text, LEFT, RIGHT);
    return lines > 0 && lines <= MAX_LINES;
}

template <typename GlyphOf>
std::string describe(GlyphOf glyphOf, const std::string& requestedBy) {
    std::string requester = offerText::clean(requestedBy);
    if (!offerText::visible(glyphOf, requester)) requester = DEFAULT_REQUESTER;

    // Keep as much of the name as fits; an ordinary name fits whole at once.
    const size_t chars = std::min(offerText::characters(requester), LONGEST);
    for (size_t keep = chars; keep > 1; keep--) {
        const std::string text =
            sentence(offerText::shortened(requester, keep));
        if (fits(glyphOf, text)) return text;
    }
    return sentence(offerText::shortened(requester, 1));
}

}  // namespace breakEndText

#endif  // LOCKBOX_BREAK_END_TEXT_H

#ifndef LOCKBOX_OFFER_TEXT_H
#define LOCKBOX_OFFER_TEXT_H

#include <algorithm>
#include <cstdint>
#include <string>

#include "constants/Sizes.h"
#include "constants/strings.h"
#include "utils/printableText.h"

// The description of the New Lock Session page (drawAcceptLockQR), which
// names the keyholder and the session the dashboard offers (rad-app#3413).
//
// The page is a QR page: its description wraps (wrapText) in the column left
// of the QR code and has room for five lines above the Decline/Accept hints.
// The dashboard sends a lock name of up to 24 characters and a username of 4
// to 24 characters without spaces, and the old text ("<keyholder> wants to
// start lock session "<name>". No response in 5 min cancels.") took six lines
// with ordinary names, so "cancels." landed on the hints. A username wider
// than the column made wrapText start with an empty line and draw the name
// into the QR code (seven lines).
//
// Now the text is shorter, and when it still does not fit, the names are
// shortened, ending in "...", by as few characters as it takes for every word
// to fit the column and the text to take five lines at most. The layout is
// measured with the font's own glyph table, the way wrapText and
// Adafruit_GFX::getTextBounds measure it, so the same code decides on the
// device and in the native test (test_qr_page_text).
namespace offerText {

// drawQRCode's column: the description starts at x 12 and wraps at the
// margin left of the version-7 QR code (45 modules at scale 2).
constexpr int16_t LEFT = Display::Padding::P2;
constexpr int16_t RIGHT =
    Display::WIDTH - (17 + 4 * 7) * 2 - Display::Padding::P2 -
    Display::Padding::P2;  // wrapText's maxWidth
constexpr int MAX_LINES = 5;
constexpr size_t LONGEST = 48;  // characters of a name tried at most

constexpr char ELLIPSIS[] = "...";
constexpr char DEFAULT_KEYHOLDER[] = "Your keyholder";
constexpr char DEFAULT_NAME[] = "Lock session";

// A glyph table lookup: glyphOf(c) returns the glyph (width, height,
// xAdvance, xOffset) for a character the font has, or nullptr for one it
// lacks, which Adafruit_GFX neither draws nor advances over.

// Adafruit_GFX::getTextBounds(text, 0, 0, ...) width: from the leftmost to the
// rightmost column of ink, where a glyph without a bitmap (a space) still
// counts up to its origin.
template <typename GlyphOf>
int16_t inkWidth(GlyphOf glyphOf, const std::string& text) {
    int16_t x = 0;
    int16_t minX = INT16_MAX;
    int16_t maxX = -1;
    for (const char c : text) {
        const auto* g = glyphOf(c);
        if (g == nullptr) continue;
        const int16_t x1 = x + g->xOffset;
        const int16_t x2 = x1 + g->width - 1;
        if (x1 < minX) minX = x1;
        if (x2 > maxX) maxX = x2;
        x += g->xAdvance;
    }
    return maxX >= minX ? maxX - minX + 1 : 0;
}

template <typename GlyphOf>
int16_t advance(GlyphOf glyphOf, const std::string& text) {
    int16_t x = 0;
    for (const char c : text) {
        const auto* g = glyphOf(c);
        if (g != nullptr) x += g->xAdvance;
    }
    return x;
}

// The number of lines wrapText (utils/stringFormat.h) draws text in, or -1
// when a word is wider than the column: wrapText would start a new line and
// still draw that word past maxWidth.
template <typename GlyphOf>
int lineCount(GlyphOf glyphOf, const std::string& text,
              int16_t x = LEFT, int16_t maxWidth = RIGHT) {
    int lines = 1;
    int16_t cursor = x;
    std::string word;
    for (size_t i = 0; i <= text.size(); i++) {
        const char c = i < text.size() ? text[i] : '\0';
        if (c != ' ' && c != '\0') {
            word += c;
            continue;
        }
        if (c == ' ') word += ' ';
        if (!word.empty()) {
            const int16_t ink = inkWidth(glyphOf, word);
            if (x + ink > maxWidth) return -1;
            if (cursor + ink > maxWidth) {
                lines++;
                cursor = x;
            }
            cursor += advance(glyphOf, word);
        }
        word.clear();
    }
    return lines;
}

template <typename GlyphOf>
bool fits(GlyphOf glyphOf, const std::string& text) {
    const int lines = lineCount(glyphOf, text);
    return lines > 0 && lines <= MAX_LINES;
}

// Control characters would move the cursor (a newline goes to x 0), so they
// become spaces. The rest is made printable (utils/printableText.h): the font
// has only ASCII, so "é" is drawn as "e" and a "’" as "'", and an emoji is
// left out. Spaces at either end are dropped.
inline std::string clean(const std::string& name) {
    std::string spaced;
    for (const char c : name) {
        const auto u = static_cast<unsigned char>(c);
        spaced += (u < 0x20 || u == 0x7F) ? ' ' : c;
    }
    const std::string out = printableText::fold(spaced);
    const size_t first = out.find_first_not_of(' ');
    if (first == std::string::npos) return "";
    const size_t last = out.find_last_not_of(' ');
    return out.substr(first, last - first + 1);
}

// True when the font draws something for the name: a name made only of
// characters it lacks (emoji, which clean() leaves out) would show as
// nothing.
template <typename GlyphOf>
bool visible(GlyphOf glyphOf, const std::string& name) {
    for (const char c : name) {
        if (c != ' ' && glyphOf(c) != nullptr) return true;
    }
    return false;
}

inline std::string sentence(const std::string& keyholder,
                            const std::string& name) {
    return keyholder + Str::Screen::ACCEPT_LOCK_WANTS + name +
           Str::Screen::ACCEPT_LOCK_CANCELS;
}

// The number of characters in text, a UTF-8 sequence counting as one.
inline size_t characters(const std::string& text) {
    size_t n = 0;
    for (const char c : text)
        if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) n++;
    return n;
}

// The first `keep` characters of name, never splitting a UTF-8 sequence,
// spaces at the end dropped, then "..."; name itself when nothing is cut.
inline std::string shortened(const std::string& name, size_t keep) {
    if (keep >= characters(name)) return name;
    size_t n = 0;
    size_t end = 0;
    while (end < name.size()) {
        const bool starts =
            (static_cast<unsigned char>(name[end]) & 0xC0) != 0x80;
        if (starts && n++ == keep) break;
        end++;
    }
    std::string out = name.substr(0, end);
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out + ELLIPSIS;
}

template <typename GlyphOf>
std::string describe(GlyphOf glyphOf, const std::string& keyholderIn,
                     const std::string& nameIn) {
    std::string keyholder = clean(keyholderIn);
    std::string name = clean(nameIn);
    if (!visible(glyphOf, keyholder)) keyholder = DEFAULT_KEYHOLDER;
    if (!visible(glyphOf, name)) name = DEFAULT_NAME;

    // Cut as few characters as possible in all, at least one kept of each
    // name; for the same number, take them from the keyholder first. The
    // dashboard sends at most 24 characters a name, so this tries a few
    // hundred layouts at worst, and an ordinary offer fits at the first. A
    // longer stored name starts cut to LONGEST, which bounds the search.
    const size_t keyholderChars = std::min(characters(keyholder), LONGEST);
    const size_t nameChars = std::min(characters(name), LONGEST);
    const size_t mostCut = keyholderChars + nameChars - 2;
    for (size_t total = 0; total <= mostCut; total++) {
        for (size_t fromName = 0; fromName <= total; fromName++) {
            const size_t fromKeyholder = total - fromName;
            if (fromKeyholder >= keyholderChars || fromName >= nameChars)
                continue;
            const std::string text =
                sentence(shortened(keyholder, keyholderChars - fromKeyholder),
                         shortened(name, nameChars - fromName));
            if (fits(glyphOf, text)) return text;
        }
    }
    return sentence(shortened(keyholder, 1), shortened(name, 1));
}

}  // namespace offerText

#endif  // LOCKBOX_OFFER_TEXT_H

#ifndef LOCKBOX_PRINTABLE_TEXT_H
#define LOCKBOX_PRINTABLE_TEXT_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <string>

#include "freezeState.h"

// Text the dashboard sends, made printable for the screen (rad-app#3436).
//
// The page fonts (Adafruit GFX FreeSans) hold only printable ASCII, ' ' to
// '~'. Adafruit_GFX neither draws nor advances over any other byte, so a
// character outside that range simply vanished: the dashboard cuts a long
// reason with "…" (U+2026), and the box then ran the cut word into its own
// sentence ("... this morning has The box stays locked."); "—" left two
// spaces; an accented letter in a name was left out.
//
// copy() and fold() turn UTF-8 text into printable ASCII:
// - "…" becomes "...", the dashes and the minus sign "-", curly and angle
//   quotes straight ones, a no-break or other wide space " ";
// - accented Latin letters lose their accent ("é" -> "e", "Æ" -> "AE",
//   "ß" -> "ss");
// - any other character (an emoji, a zero-width joiner, a control byte, a
//   malformed sequence) is left out, and leaves no double space and no space
//   at either end behind.
// Printable ASCII is kept as it is. No replacement is longer than the UTF-8
// sequence it replaces, so the result is never longer than the input and
// copy() may write over its own input.
namespace printableText {

// The ASCII text for a code point, or nullptr when the font has nothing for
// it. Code points below 0x80 are not looked up here.
inline const char* replacement(uint32_t cp) {
    // Latin-1 letters U+00C0 to U+00FF, without their accents.
    static const char* const kLatin1[64] = {
        "A", "A", "A", "A", "A", "A", "AE", "C",   // C0-C7
        "E", "E", "E", "E", "I", "I", "I", "I",    // C8-CF
        "D", "N", "O", "O", "O", "O", "O", "x",    // D0-D7 (D7 is x)
        "O", "U", "U", "U", "U", "Y", "Th", "ss",  // D8-DF
        "a", "a", "a", "a", "a", "a", "ae", "c",   // E0-E7
        "e", "e", "e", "e", "i", "i", "i", "i",    // E8-EF
        "d", "n", "o", "o", "o", "o", "o", "/",    // F0-F7 (F7 is /)
        "o", "u", "u", "u", "u", "y", "th", "y",   // F8-FF
    };
    if (cp >= 0xC0 && cp <= 0xFF) return kLatin1[cp - 0xC0];

    switch (cp) {
        case 0x00A0:  // no-break space
        case 0x2002:  // en space
        case 0x2003:  // em space
        case 0x2004:
        case 0x2005:
        case 0x2006:
        case 0x2007:  // figure space
        case 0x2008:
        case 0x2009:  // thin space
        case 0x200A:  // hair space
        case 0x202F:  // narrow no-break space
        case 0x205F:
        case 0x3000:  // ideographic space
            return " ";
        case 0x2010:  // hyphen
        case 0x2011:  // non-breaking hyphen
        case 0x2012:  // figure dash
        case 0x2013:  // en dash
        case 0x2014:  // em dash
        case 0x2015:  // horizontal bar
        case 0x2212:  // minus sign
            return "-";
        case 0x00B4:  // acute accent
        case 0x2018:  // left single quotation mark
        case 0x2019:  // right single quotation mark, apostrophe
        case 0x201A:
        case 0x201B:
        case 0x2032:  // prime
        case 0x2039:  // single angle quotation marks
        case 0x203A:
            return "'";
        case 0x00AB:  // angle quotation marks
        case 0x00BB:
        case 0x201C:  // left double quotation mark
        case 0x201D:  // right double quotation mark
        case 0x201E:
        case 0x201F:
        case 0x2033:  // double prime
            return "\"";
        case 0x2026:  // horizontal ellipsis
            return "...";
        case 0x0152:
            return "OE";
        case 0x0153:
            return "oe";
        case 0x0160:
            return "S";
        case 0x0161:
            return "s";
        case 0x0178:
            return "Y";
        case 0x017D:
            return "Z";
        case 0x017E:
            return "z";
        default:
            return nullptr;
    }
}

// The code point of the well-formed sequence of `length` bytes at s.
inline uint32_t decode(const char* s, size_t length) {
    const auto byte = [s](size_t k) {
        return static_cast<uint32_t>(static_cast<unsigned char>(s[k]));
    };
    switch (length) {
        case 1:
            return byte(0);
        case 2:
            return ((byte(0) & 0x1F) << 6) | (byte(1) & 0x3F);
        case 3:
            return ((byte(0) & 0x0F) << 12) | ((byte(1) & 0x3F) << 6) |
                   (byte(2) & 0x3F);
        default:
            return ((byte(0) & 0x07) << 18) | ((byte(1) & 0x3F) << 12) |
                   ((byte(2) & 0x3F) << 6) | (byte(3) & 0x3F);
    }
}

// Writes the printable form of the UTF-8 text `in` to `out`, at most
// outSize - 1 bytes and a terminator, and returns the bytes written. A
// replacement that does not fit whole is not started: the text stops before
// it. `out` may be `in`.
inline size_t copy(char* out, size_t outSize, const char* in) {
    if (out == nullptr || outSize == 0) return 0;
    if (in == nullptr) {
        out[0] = '\0';
        return 0;
    }

    const size_t limit = outSize - 1;
    size_t written = 0;
    // Something was left out since the last character written that is not a
    // space: a space now would stand next to another, or at the start.
    bool leftOut = false;
    size_t index = 0;
    while (in[index] != '\0') {
        const size_t length = utf8SequenceLength(in + index);
        if (length == 0) {
            // A control byte or a malformed sequence.
            leftOut = true;
            index++;
            continue;
        }

        char ascii[2] = {in[index], '\0'};
        const char* text =
            length == 1 ? ascii : replacement(decode(in + index, length));
        index += length;
        if (text == nullptr) {
            leftOut = true;
            continue;
        }

        const bool space = text[0] == ' ' && text[1] == '\0';
        if (space && leftOut && (written == 0 || out[written - 1] == ' '))
            continue;

        const size_t textLength = strlen(text);
        if (written + textLength > limit) break;
        // Never past the bytes already read: no replacement is longer than
        // its sequence.
        memcpy(out + written, text, textLength);
        written += textLength;
        if (!space) leftOut = false;
    }
    if (leftOut && written > 0 && out[written - 1] == ' ') written--;
    out[written] = '\0';
    return written;
}

inline std::string fold(const std::string& in) {
    std::string out(in.size() + 1, '\0');
    out.resize(copy(&out[0], out.size(), in.c_str()));
    return out;
}

}  // namespace printableText

#endif  // LOCKBOX_PRINTABLE_TEXT_H

#ifndef LOCKBOX_WIFI_JOIN_TEXT_H
#define LOCKBOX_WIFI_JOIN_TEXT_H

#include <stddef.h>

#include "WifiJoin.h"
#include "constants/strings.h"

// What the Wi-Fi setup page says while the box joins the network that was
// saved on the phone, and after it could not: on the box's screen, beside the
// code of the setup network, and on the phone. No Arduino dependencies, so the
// texts are tested natively (test_wifi_join_pages, test_qr_page_text).
namespace wifiJoinText {

    struct Words {
        const char* title;
        const char* description;
    };

    // Without an outcome the box is still trying.
    inline Words onTheBox(WifiJoin::Outcome outcome) {
        switch (outcome) {
            case WifiJoin::Outcome::WrongPassword:
                return {Str::Screen::WIFI_WRONG_PASSWORD_TITLE,
                        Str::Screen::WIFI_WRONG_PASSWORD_DESC};
            case WifiJoin::Outcome::NotFound:
                return {Str::Screen::WIFI_NOT_FOUND_TITLE,
                        Str::Screen::WIFI_NOT_FOUND_DESC};
            case WifiJoin::Outcome::NotJoined:
                return {Str::Screen::WIFI_NOT_JOINED_TITLE,
                        Str::Screen::WIFI_NOT_JOINED_DESC};
            default:
                return {Str::Screen::WIFI_JOINING_TITLE,
                        Str::Screen::WIFI_JOINING_DESC};
        }
    }

    // The phone can also ask before anything was saved, and save an empty form:
    // then the box is not joining, and there is no outcome either.
    inline Words onThePhone(bool joining, WifiJoin::Outcome outcome) {
        if (joining) {
            return {Str::Portal::JOINING_TITLE, Str::Portal::JOINING_DESC};
        }
        switch (outcome) {
            case WifiJoin::Outcome::Joined:
                return {Str::Portal::JOINED_TITLE, Str::Portal::JOINED_DESC};
            case WifiJoin::Outcome::WrongPassword:
                return {Str::Screen::WIFI_WRONG_PASSWORD_TITLE,
                        Str::Portal::WRONG_PASSWORD_DESC};
            case WifiJoin::Outcome::NotFound:
                return {Str::Screen::WIFI_NOT_FOUND_TITLE,
                        Str::Portal::NOT_FOUND_DESC};
            case WifiJoin::Outcome::NotJoined:
                return {Str::Screen::WIFI_NOT_JOINED_TITLE,
                        Str::Portal::NOT_JOINED_DESC};
            default:
                return {Str::Portal::NO_NETWORK_TITLE,
                        Str::Portal::NO_NETWORK_DESC};
        }
    }

    // A network is called whatever its owner typed: its name must not become a
    // part of the page.
    template <typename Text>
    void addEscaped(Text& page, const char* text) {
        for (const char* c = text; *c != '\0'; ++c) {
            switch (*c) {
                case '&':
                    page += "&amp;";
                    break;
                case '<':
                    page += "&lt;";
                    break;
                case '>':
                    page += "&gt;";
                    break;
                case '"':
                    page += "&quot;";
                    break;
                case '\'':
                    page += "&#39;";
                    break;
                default:
                    page += *c;
            }
        }
    }

    // Room for the longest page, so that it is put together in one block.
    constexpr size_t kPhonePageBytes = 1200;

    // The page a phone gets after Save. `joining` is the network the box tries
    // at the moment, else empty; the phone then asks every three seconds how it
    // went.
    template <typename Text>
    void addPhonePage(Text& page, const Words& words, const char* joining) {
        const bool waits = joining[0] != '\0';
        page +=
            "<!DOCTYPE html><html lang=\"en\"><head><meta charset=\"utf-8\">"
            "<meta name=\"viewport\" content=\"width=device-width,"
            "initial-scale=1\"><title>Lockbox Setup</title>";
        if (waits) {
            page += "<meta http-equiv=\"refresh\" content=\"3;url=/wifisave\">";
        }
        // The colors of the setup page's own dark theme (Str::Wifi::WM_CLASS).
        page +=
            "<style>body{max-width:500px;margin:0 auto;padding:1em;"
            "font-family:verdana,sans-serif;text-align:center;"
            "background:#060606;color:#fff}"
            "a{display:block;margin-top:2em;padding:.8em;border-radius:.3em;"
            "background:#1fa3ec;color:#fff;text-decoration:none}</style></head>"
            "<body><h2>";
        page += words.title;
        page += "</h2><p>";
        if (waits) {
            page += Str::Portal::JOINING_NAME;
            page += "<b>";
            addEscaped(page, joining);
            page += "</b>. ";
        }
        page += words.description;
        // The form as the menu opens it, without a look for networks.
        page +=
            "</p><a href=\"/0wifi\">Choose the network again</a></body></html>";
    }

}  // namespace wifiJoinText

#endif  // LOCKBOX_WIFI_JOIN_TEXT_H

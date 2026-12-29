#include "setupJoin.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_log.h>
#include <esp_wifi.h>

#include <atomic>
#include <memory>
#include <new>

#include "constants/LogTags.h"
#include "services/wm.h"
#include "ui/wifiJoinText.h"

static_assert(WifiJoin::kOwnLeaving == WIFI_REASON_ASSOC_LEAVE &&
                  WifiJoin::kBadMic == WIFI_REASON_MIC_FAILURE &&
                  WifiJoin::kNoHandshake ==
                      WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT &&
                  WifiJoin::kNoNetwork == WIFI_REASON_NO_AP_FOUND &&
                  WifiJoin::kLoginFailed == WIFI_REASON_AUTH_FAIL &&
                  WifiJoin::kHandshakeTimeout == WIFI_REASON_HANDSHAKE_TIMEOUT,
              "The Wi-Fi driver numbers its reasons in another way");

namespace setupJoin {

    namespace {

        // Lives from Save until the box is on the network, or the driver has
        // the box's own one back. Both networks are gone from RAM with it.
        struct Job {
            char name[sizeof(wifi_sta_config_t::ssid) + 1] = {};
            char password[sizeof(wifi_sta_config_t::password) + 1] = {};
            // The box's own network. The driver has the new one in its place,
            // in RAM only, once `replaced` is set.
            wifi_config_t own{};
            bool replaced = false;
        };

        WifiJoin join;
        std::unique_ptr<Job> job;
        bool changed = false;
        // The box has left its own network for a try, and is on no other one.
        bool offOwnNetwork = false;

        // For other tasks.
        std::atomic<bool> trying{false};
        // Why the station is not on the network that is being tried. The Wi-Fi
        // event task sets it.
        std::atomic<uint8_t> lostReason{WifiJoin::kNoReason};

        void endJob() {
            job.reset();
            trying = false;
            WiFi.setAutoReconnect(true);
        }

        // False when the driver takes no login now.
        bool login() {
            // It takes a network only while the station is on.
            if (!WiFi.enableSTA(true)) return false;
            if (!job->replaced) {
                if (esp_wifi_get_config(WIFI_IF_STA, &job->own) != ESP_OK ||
                    esp_wifi_set_storage(WIFI_STORAGE_RAM) != ESP_OK) {
                    return false;
                }
                job->replaced = true;
                offOwnNetwork = true;
                // The tries are counted here (WifiJoin), not in the core.
                WiFi.setAutoReconnect(false);
            }
            // Without its login, whose answer is the state after the last one.
            WiFi.begin(job->name, job->password, 0, nullptr, false);
            return esp_wifi_connect() == ESP_OK;
        }

        // The box is on the new network: from now on it is its own.
        bool storeNetwork() {
            wifi_config_t config{};
            if (esp_wifi_get_config(WIFI_IF_STA, &config) != ESP_OK ||
                esp_wifi_set_storage(WIFI_STORAGE_FLASH) != ESP_OK) {
                return false;
            }
            // The driver leaves out the flash when it is given the network it
            // already has in RAM, so one value has to differ. This is the
            // weakest signal that counts, and nothing can be received at either
            // of the two.
            config.sta.threshold.rssi =
                config.sta.threshold.rssi == -127 ? -126 : -127;
            return esp_wifi_set_config(WIFI_IF_STA, &config) == ESP_OK;
        }

        // False while the driver is still busy with the login that has just
        // ended.
        bool putOwnNetworkBack() {
            return !job->replaced ||
                   (esp_wifi_set_config(WIFI_IF_STA, &job->own) == ESP_OK &&
                    esp_wifi_set_storage(WIFI_STORAGE_FLASH) == ESP_OK);
        }

    }  // namespace

    void noteStationLost(uint8_t reason) {
        if (WifiJoin::tells(reason)) lostReason = reason;
    }

    bool save(const char *name, const char *password) {
        wifi_config_t saved{};
        if (name[0] == '\0' && password[0] != '\0' &&
            esp_wifi_get_config(WIFI_IF_STA, &saved) == ESP_OK) {
            // A new password for the network the form shows. The driver ends a
            // name of full length without a zero.
            saved.sta.password[0] = 0;
            name = reinterpret_cast<const char *>(saved.sta.ssid);
        }
        if (name[0] == '\0') return false;
        if (job == nullptr) job.reset(new (std::nothrow) Job);
        if (job == nullptr) return false;
        trying = true;
        // Another network than a moment ago: that login ends.
        if (join.running() && job->replaced) WiFi.disconnect();
        strlcpy(job->name, name, sizeof(job->name));
        strlcpy(job->password, password, sizeof(job->password));
        join.ask(strlen(job->password), millis());
        changed = true;
        return true;
    }

    void answerPhone() {
        const bool nothingToJoin =
            wm.server->method() == HTTP_POST &&
            !save(wm.server->arg("s").c_str(), wm.server->arg("p").c_str());
        const bool joining = join.running();
        const wifiJoinText::Words words = wifiJoinText::onThePhone(
            joining, nothingToJoin ? WifiJoin::Outcome::None : join.outcome());
        String page;
        page.reserve(wifiJoinText::kPhonePageBytes);
        wifiJoinText::addPhonePage(page, words, joining ? job->name : "");
        wm.server->sendHeader("Cache-Control", "no-store");
        wm.server->sendHeader("Connection", "close");
        wm.server->send(200, "text/html", page);
    }

    Step service() {
        if (job != nullptr) {
            switch (join.next(WiFi.status() == WL_CONNECTED,
                              lostReason.exchange(WifiJoin::kNoReason),
                              millis())) {
                case WifiJoin::Act::Begin:
                    if (!login()) lostReason = WIFI_REASON_UNSPECIFIED;
                    break;
                case WifiJoin::Act::Leave:
                    WiFi.disconnect();
                    break;
                case WifiJoin::Act::Keep:
                    if (!storeNetwork()) {
                        ESP_LOGE(WIFI_SETUP_TAG,
                                 "The new Wi-Fi network was not stored");
                    }
                    offOwnNetwork = false;
                    changed = false;
                    endJob();
                    return Step::JOINED;
                case WifiJoin::Act::GiveUp:
                    ESP_LOGW(WIFI_SETUP_TAG,
                             "Could not join the new Wi-Fi network (%d)",
                             static_cast<int>(join.outcome()));
                    if (job->replaced) WiFi.disconnect();
                    changed = true;
                    break;
                case WifiJoin::Act::Nothing:
                    break;
            }
            if (!join.running() && putOwnNetworkBack()) endJob();
        }
        const Step step = changed ? Step::CHANGED : Step::NOTHING;
        changed = false;
        return step;
    }

    bool cancel() {
        join.cancel();
        changed = false;
        if (job != nullptr) {
            if (job->replaced) {
                WiFi.disconnect();
                // The driver takes no network until it has ended the login.
                for (int waits = 0; !putOwnNetworkBack() && waits < 40;
                     ++waits) {
                    vTaskDelay(pdMS_TO_TICKS(50));
                }
            }
            endJob();
        }
        const bool off = offOwnNetwork;
        offOwnNetwork = false;
        return off;
    }

    bool running() { return trying; }

    WifiJoin::Outcome outcome() { return join.outcome(); }

}  // namespace setupJoin

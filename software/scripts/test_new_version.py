#!/usr/bin/env python3
"""Play services/newVersion.cpp on a box with two program slots, and check that
the start, the update and the key request ask it.

Flash (the slots, the boot loader's choice and the preferences) outlives a
restart. Reading a slot that is damaged fails as it does on the box. The rules
themselves are played in test/test_version_trial.
"""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1] / "firmware"
SRC = ROOT / "src"

FAKE_IDF = r'''
#pragma once
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#define ESP_OK 0
#define ESP_FAIL -1
#define SPI_FLASH_SEC_SIZE 4096
#define ESP_LOGI(tag, ...) logged(__VA_ARGS__)
#define ESP_LOGW(tag, ...) logged(__VA_ARGS__)
using esp_err_t = int;
void logged(const char* format, ...);
uint32_t millis();
void initMotorGPIO();
[[noreturn]] void esp_restart();

enum esp_reset_reason_t {
    ESP_RST_POWERON, ESP_RST_SW, ESP_RST_PANIC, ESP_RST_INT_WDT,
    ESP_RST_TASK_WDT, ESP_RST_WDT, ESP_RST_DEEPSLEEP, ESP_RST_BROWNOUT
};
esp_reset_reason_t esp_reset_reason();

struct esp_app_desc_t { uint8_t app_elf_sha256[32]; };
struct esp_partition_t { int slot; };
struct esp_ota_select_entry_t {
    uint32_t ota_seq; uint8_t seq_label[20]; uint32_t ota_state; uint32_t crc;
};
enum { ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA };
const esp_partition_t* esp_partition_find_first(int, int, const char*);
esp_err_t esp_partition_read(const esp_partition_t*, size_t, void*, size_t);
int bootloader_common_get_active_otadata(esp_ota_select_entry_t*);
const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t*);
const esp_app_desc_t* esp_ota_get_app_description();
esp_err_t esp_ota_get_partition_description(const esp_partition_t*, esp_app_desc_t*);
esp_err_t esp_ota_set_boot_partition(const esp_partition_t*);

using nvs_handle_t = int;
enum { NVS_READONLY, NVS_READWRITE };
esp_err_t nvs_open(const char*, int, nvs_handle_t*);
esp_err_t nvs_get_blob(nvs_handle_t, const char*, void*, size_t*);
esp_err_t nvs_set_blob(nvs_handle_t, const char*, const void*, size_t);
esp_err_t nvs_commit(nvs_handle_t);
void nvs_close(nvs_handle_t);
'''

HEADERS = (
    "Arduino.h", "bootloader_common.h", "esp_log.h", "esp_ota_ops.h",
    "esp_spi_flash.h", "esp_system.h", "nvs.h", "services/board.h",
    "constants/LogTags.h", "constants/Version.h",
)

PLAY = r'''
#include <cassert>
#include <cstdio>

#include "idf.h"
// The file itself, so that a start can begin with its variables as new.
#include "services/newVersion.cpp"

struct Restart {};
struct Flash {
    int programs[2] = {0, 0};
    bool damaged[2] = {false, false};
    uint32_t sequences[2] = {0xffffffff, 0xffffffff};
    std::map<std::string, std::string> stored;
    bool full = false;
} flash;

int booted = 0;  // the slot this start came from
uint32_t now = 0;
esp_reset_reason_t reason = ESP_RST_POWERON;
bool motorOff = false;
std::string lines;
static const esp_partition_t kSlots[2] = {{0}, {1}};
static const esp_partition_t kOtaData = {9};

void logged(const char* format, ...) { lines += format; lines += "\n"; }
uint32_t millis() { return now; }
void initMotorGPIO() { motorOff = true; }
void esp_restart() { throw Restart(); }
esp_reset_reason_t esp_reset_reason() { return reason; }

int active() {
    int best = -1;
    for (int i = 0; i < 2; ++i) {
        if (flash.sequences[i] == 0xffffffff) continue;
        if (best < 0 || flash.sequences[i] > flash.sequences[best]) best = i;
    }
    return best;
}
const esp_partition_t* esp_partition_find_first(int, int, const char*) {
    return &kOtaData;
}
esp_err_t esp_partition_read(const esp_partition_t* partition, size_t at,
                             void* out, size_t size) {
    assert(partition == &kOtaData && size == sizeof(esp_ota_select_entry_t));
    assert(at == 0 || at == SPI_FLASH_SEC_SIZE);
    esp_ota_select_entry_t entry{};
    entry.ota_seq = flash.sequences[at / SPI_FLASH_SEC_SIZE];
    std::memcpy(out, &entry, size);
    return ESP_OK;
}
int bootloader_common_get_active_otadata(esp_ota_select_entry_t* entries) {
    assert(entries[0].ota_seq == flash.sequences[0]);
    assert(entries[1].ota_seq == flash.sequences[1]);
    return active();
}
esp_app_desc_t describe(int program) {
    esp_app_desc_t description{};
    std::memcpy(description.app_elf_sha256, &program, sizeof(program));
    return description;
}
const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t*) {
    return &kSlots[1 - booted];
}
const esp_app_desc_t* esp_ota_get_app_description() {
    static esp_app_desc_t description;
    description = describe(flash.programs[booted]);
    return &description;
}
esp_err_t esp_ota_get_partition_description(const esp_partition_t* partition,
                                            esp_app_desc_t* out) {
    if (flash.programs[partition->slot] == 0) return ESP_FAIL;
    *out = describe(flash.programs[partition->slot]);
    return ESP_OK;
}
esp_err_t esp_ota_set_boot_partition(const esp_partition_t* partition) {
    // The program is read here, with the motor off and the note stored.
    assert(motorOff);
    assert(flash.stored.count("trial/note") == 1);
    if (flash.damaged[partition->slot]) return ESP_FAIL;
    const int from = active();
    flash.sequences[1 - from] = flash.sequences[from] + 1;
    return ESP_OK;
}

esp_err_t nvs_open(const char* name, int mode, nvs_handle_t* handle) {
    assert(std::string(name) == "trial");
    if (mode == NVS_READWRITE && flash.full) return ESP_FAIL;
    if (mode == NVS_READONLY && flash.stored.empty()) return ESP_FAIL;
    *handle = 1;
    return ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle_t, const char* key, void* out, size_t* size) {
    const auto found = flash.stored.find(std::string("trial/") + key);
    if (found == flash.stored.end()) return ESP_FAIL;
    if (found->second.size() > *size) return ESP_FAIL;
    *size = found->second.size();
    std::memcpy(out, found->second.data(), *size);
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t, const char* key, const void* data,
                       size_t size) {
    flash.stored[std::string("trial/") + key] =
        std::string(static_cast<const char*>(data), size);
    return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t) { return ESP_OK; }
void nvs_close(nvs_handle_t) {}

constexpr int kOld = 209, kNew = 210, kBad = 666;

// The slot the boot loader picks: sequence 1 and none are the first one.
void boot(esp_reset_reason_t why) {
    const int entry = active();
    booted = entry < 0 ? 0 : (flash.sequences[entry] - 1) % 2;
    now = 0;
    reason = why;
    motorOff = false;
    lines.clear();
    newVersion::trial = VersionTrial();
    newVersion::told = false;
}
// False when begin() restarted the box.
bool start(esp_reset_reason_t why) {
    boot(why);
    try {
        newVersion::begin();
        return true;
    } catch (const Restart&) {
        return false;
    }
}
int runs() { return flash.programs[booted]; }
void install(int program) {
    flash.programs[1 - booted] = program;
    flash.damaged[1 - booted] = false;
    const int from = active();
    const uint32_t sequence = from < 0 ? 0 : flash.sequences[from];
    // esp_ota_set_boot_partition takes the next number of the wanted slot.
    uint32_t next = sequence + 1;
    while (int((next - 1) % 2) != 1 - booted) ++next;
    flash.sequences[from < 0 ? 0 : 1 - from] = next;
}
void byCable(uint32_t sequence) {
    flash = Flash();
    flash.programs[0] = kOld;
    flash.sequences[0] = sequence;
}

int main() {
    // Written by cable, with the first number (esptool, the web flasher) or
    // with none: an update is what makes a trial.
    for (const uint32_t sequence : {1u, 0xffffffffu}) {
        byCable(sequence);
        for (int i = 0; i < 9; ++i) assert(start(ESP_RST_PANIC));
        assert(!newVersion::onTrial() && flash.stored.empty());

        // An update that crashes: two crashes, the third sends it back.
        install(kBad);
        assert(start(ESP_RST_SW) && runs() == kBad && newVersion::onTrial());
        assert(!newVersion::service());
        assert(lines.find("is new on this box") != std::string::npos);
        assert(start(ESP_RST_PANIC) && start(ESP_RST_TASK_WDT));
        assert(start(ESP_RST_POWERON) && start(ESP_RST_BROWNOUT));
        assert(start(ESP_RST_DEEPSLEEP) && start(ESP_RST_SW));
        assert(newVersion::onTrial());
        assert(!start(ESP_RST_INT_WDT));
        assert(start(ESP_RST_SW) && runs() == kOld && !newVersion::onTrial());
        assert(!newVersion::service());
        assert(lines.find("kept crashing") != std::string::npos);
        for (int i = 0; i < 9; ++i) assert(start(ESP_RST_PANIC));
        assert(runs() == kOld);

        // One that runs: two minutes in one go, told once.
        install(kNew);
        assert(start(ESP_RST_SW) && runs() == kNew);
        now = VersionTrial::kSettledMs - 1;
        assert(!newVersion::service() && newVersion::onTrial());
        now = VersionTrial::kSettledMs;
        assert(newVersion::service() && !newVersion::onTrial());
        assert(!newVersion::service());
        const auto stored = flash.stored;
        for (int i = 0; i < 9; ++i) assert(start(ESP_RST_PANIC));
        assert(runs() == kNew && flash.stored == stored);
    }

    // The way back is damaged: the box stays and doesn't try again.
    byCable(1);
    start(ESP_RST_POWERON);
    install(kBad);
    start(ESP_RST_SW);
    flash.damaged[0] = true;
    for (int i = 0; i < 9; ++i) assert(start(ESP_RST_PANIC));
    assert(runs() == kBad && !newVersion::onTrial());

    // No room for the note: nothing is switched, and the motor stays off.
    byCable(1);
    start(ESP_RST_POWERON);
    install(kBad);
    start(ESP_RST_SW);
    start(ESP_RST_PANIC);
    start(ESP_RST_PANIC);
    flash.full = true;
    assert(start(ESP_RST_PANIC) && runs() == kBad && newVersion::onTrial());
    flash.full = false;
    assert(!start(ESP_RST_PANIC) && start(ESP_RST_SW) && runs() == kOld);

    // A note of another size is none.
    byCable(1);
    start(ESP_RST_POWERON);
    install(kNew);
    flash.stored["trial/note"] = "short";
    assert(start(ESP_RST_SW) && newVersion::onTrial());

    // Starts that fail without a crash count, and an update that is installed
    // ends the trial of the version that did it.
    newVersion::startFailed();
    assert(start(ESP_RST_SW));
    newVersion::startFailed();
    assert(start(ESP_RST_SW));
    newVersion::installedUpdate();
    assert(!newVersion::onTrial());
    install(kBad);
    start(ESP_RST_SW);
    start(ESP_RST_PANIC);
    start(ESP_RST_PANIC);
    assert(!start(ESP_RST_PANIC) && start(ESP_RST_SW) && runs() == kNew);
    std::puts("ok");
}
'''


def between(text, start, end):
    begin = text.index(start)
    return text[begin:text.index(end, begin)]


class NewVersionTest(unittest.TestCase):
    def test_service_plays_on_a_box(self):
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            (folder / "idf.h").write_text(FAKE_IDF)
            for header in HEADERS:
                path = folder / header
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text('#pragma once\n#include "idf.h"\n')
            with (folder / "constants/LogTags.h").open("a") as header:
                header.write('#define OTA_TAG "ota"\n')
            with (folder / "constants/Version.h").open("a") as header:
                header.write('#define VERSION "0.0.0"\n')
            (folder / "play.cpp").write_text(PLAY)
            subprocess.run(
                ["g++", "-std=gnu++17", "-Wall", "-Werror", "-I", str(folder),
                 "-I", str(SRC), str(folder / "play.cpp"), "-o",
                 str(folder / "play")],
                check=True,
            )
            result = subprocess.run([str(folder / "play")], check=True,
                                    capture_output=True, text=True)
            self.assertEqual(result.stdout.strip(), "ok")

    def test_the_trial_comes_before_anything_that_can_crash(self):
        setup = between((SRC / "main.cpp").read_text(), "void setup() {", "\n}")
        statements = [line.strip() for line in setup.splitlines()[1:]
                      if line.strip() and not line.strip().startswith("//")]
        # The clock is put right first (test_clock_sources): a version that knows
        # nothing about its note may be the next one to run.
        self.assertEqual(statements[:2], ["settleClockAfterRestart();",
                                          "newVersion::begin();"])

    def test_a_start_that_gives_up_counts(self):
        for path in ("services/activityLog.cpp", "state/LKBX.cpp"):
            text = (SRC / path).read_text()
            restart = between(text, "task; restarting", "esp_restart();")
            self.assertIn("newVersion::startFailed();", restart, path)

    def test_an_update_is_not_tried_again_until_the_trial_is_over(self):
        text = (SRC / "utils/update.cpp").read_text()
        install = between(text, "bool updateSoftware() {", "\n}")
        self.assertLess(install.index("markPendingFirmwareInstalled();"),
                        install.index("newVersion::installedUpdate();"))
        self.assertLess(install.index("newVersion::installedUpdate();"),
                        install.index("ESP.restart();"))
        healthy = between(text, "void finalizeHealthyFirmwareBoot() {", "\n}")
        self.assertIn("if (!newVersion::onTrial()) "
                      "clearCompletedFirmwareAttemptIfRunning();", healthy)
        self.assertLess(healthy.index("dashboardAnswered = true;"),
                        healthy.index("newVersion::onTrial()"))
        self.assertIn("if (newVersion::service()) finalizeSettledFirmware();",
                      (SRC / "services/activityLog.cpp").read_text())

    def test_the_device_key_waits_for_the_trial(self):
        text = (SRC / "services/deviceKeyProvisioning.cpp").read_text()
        checks = between(text, "if (!runningImageConfirmed()", "{")
        self.assertIn("newVersion::onTrial()", checks)


if __name__ == "__main__":
    unittest.main()

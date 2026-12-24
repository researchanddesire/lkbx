#!/usr/bin/env python3
"""The Lockbox trusts the broker through the firmware's list of root certificates.

DigiCert retires the root that the broker's certificate leads to today, so a
box may not depend on that one alone (researchanddesire/rad-app#3769). These
checks hold the added certificates to the fingerprints DigiCert publishes, try
the check that every build runs on its list, and read the sources for another
place that hands the MQTT client a certificate of its own.
"""
import base64
import hashlib
import re
import types
import unittest
from pathlib import Path

import check_software

FIRMWARE = Path(__file__).resolve().parents[1] / "firmware"
ADDED = FIRMWARE / "certs" / "digicert-g5.pem"
# https://www.digicert.com/kb/digicert-root-certificates.htm
FINGERPRINTS = {
    "DigiCert TLS RSA4096 Root G5":
        "371a00dc0533b3721a7eeb40e8419e70799d2b0a0f2c1d80693165f7cec4ad75",
    "DigiCert TLS ECC P384 Root G5":
        "018e13f0772532cf809bd1b17281867283fc48c6e13be9c69812854a490c1b05",
}


def certificates(text):
    return [base64.b64decode(body) for body in re.findall(
        "-----BEGIN CERTIFICATE-----(.*?)-----END CERTIFICATE-----", text, re.S)]


def children(der):
    """The elements inside a DER element, each with its own header."""
    def element(position):
        length, start = der[position + 1], position + 2
        if length & 0x80:
            start += length & 0x7F
            length = int.from_bytes(der[position + 2:start], "big")
        return start, start + length
    position, end = element(0)
    found = []
    while position < end:
        following = element(position)[1]
        found.append(der[position:following])
        position = following
    return found


def subject_and_key(certificate):
    # version, serial number, signature, issuer, validity, subject, key
    fields = children(children(certificate)[0])
    return fields[5], fields[6]


def root_list(roots):
    return len(roots).to_bytes(2, "big") + b"".join(
        len(subject).to_bytes(2, "big") + len(key).to_bytes(2, "big") + subject + key
        for subject, key in roots)


class AddedRoots(unittest.TestCase):
    def test_file_holds_digicerts_roots_and_nothing_else(self):
        text = ADDED.read_text(encoding="ascii")
        found = certificates(text)
        self.assertEqual({hashlib.sha256(der).hexdigest() for der in found},
                         set(FINGERPRINTS.values()))
        self.assertEqual(len(found), len(FINGERPRINTS))
        for der in found:
            name = subject_and_key(der)[0].decode("latin-1")
            fingerprint = hashlib.sha256(der).hexdigest()
            self.assertTrue(any(name.endswith(known) and value == fingerprint
                                for known, value in FINGERPRINTS.items()), name)
        self.assertTrue(check_software.holds_only_certificates(text))

    def test_a_private_key_in_the_file_is_refused(self):
        kind = "PRIVATE" + " KEY"
        text = ADDED.read_text(encoding="ascii")
        self.assertFalse(check_software.holds_only_certificates(
            text + f"-----BEGIN {kind}-----\nAA==\n-----END {kind}-----\n"))
        self.assertFalse(check_software.holds_only_certificates(""))


class BuildCheck(unittest.TestCase):
    """certificate_bundle_check.py, on lists made here."""

    def setUp(self):
        self.actions = []
        self.script = {
            "Import": lambda name: None,
            "env": types.SimpleNamespace(
                AddPreAction=lambda target, action: self.actions.append((target, action))),
        }
        path = FIRMWARE / "certificate_bundle_check.py"
        exec(compile(path.read_text(encoding="utf-8"), str(path), "exec"), self.script)
        self.added = ADDED.read_text(encoding="ascii")
        self.new = [subject_and_key(der) for der in certificates(self.added)]
        self.today = [(b"today's root", b"today's key"), (b"the older root", b"its key")]
        self.script["BROKER_ROOTS"] = {
            name.decode(): hashlib.sha256(key).hexdigest() for name, key in self.today}

    def missing(self, roots, added=None):
        return self.script["missing_roots"](
            root_list(roots), self.added if added is None else added)

    def test_complete_list_passes(self):
        other = (b"another root", b"another key")
        self.assertEqual(self.missing([other, *self.new, *self.today]), [])

    def test_each_missing_root_is_named(self):
        self.assertEqual(self.missing([*self.today, self.new[1]]),
                         ["root 1 of certs/digicert-g5.pem"])
        self.assertEqual(self.missing(self.today),
                         ["root 1 of certs/digicert-g5.pem",
                          "root 2 of certs/digicert-g5.pem"])
        self.assertEqual(self.missing([*self.new, self.today[0]]), ["the older root"])
        self.assertEqual(self.missing(self.new), ["today's root", "the older root"])

    def test_a_name_with_another_key_does_not_count(self):
        swapped = [(self.new[0][0], b"another key"), self.new[1], *self.today]
        self.assertEqual(self.missing(swapped), ["root 1 of certs/digicert-g5.pem"])

    def test_an_empty_file_does_not_pass(self):
        self.assertEqual(self.missing([*self.new, *self.today], added=""),
                         ["a root in certs/digicert-g5.pem"])

    def test_it_runs_before_every_image_is_linked(self):
        self.assertEqual([target for target, _ in self.actions],
                         ["$BUILD_DIR/${PROGNAME}.elf"])
        settings = (FIRMWARE / "platformio.ini").read_text(encoding="utf-8")
        profiles = dict(re.findall(r"^\[(.+)\]\n((?:(?!\[).*\n?)*)", settings, re.M))
        self.assertIn("post:certificate_bundle_check.py", profiles.pop("common"))
        for name, profile in profiles.items():
            if "extra_scripts" in profile:
                # Its own scripts replace the common ones, so it may not link an image.
                self.assertNotRegex(profile, r"(?m)^extends|espidf", name)
        defaults = (FIRMWARE / "sdkconfig.defaults").read_text(encoding="utf-8")
        self.assertIn("\nCONFIG_MBEDTLS_CUSTOM_CERTIFICATE_BUNDLE=y\n", defaults)
        self.assertIn('\nCONFIG_MBEDTLS_CUSTOM_CERTIFICATE_BUNDLE_PATH="certs/'
                      'digicert-g5.pem"\n', defaults)


class BrokerConnection(unittest.TestCase):
    def test_only_trust_broker_decides_whom_the_client_trusts(self):
        client = (FIRMWARE / "src/services/mqtt.cpp").read_text(encoding="utf-8")
        body = re.search(r"void trustBroker\(esp_mqtt_client_config_t& config\) \{(.*?)\n\}",
                         client, re.S).group(1)
        self.assertEqual("".join(body.split()),
                         "#ifdefVERSIONDEVconfig.cert_pem=LKBX_DEV_CA_PEM;"
                         "#elseconfig.crt_bundle_attach=esp_crt_bundle_attach;#endif")
        others = []
        for path in sorted((FIRMWARE / "src").rglob("*")):
            if path.suffix not in {".cpp", ".h", ".hpp", ".inc"}:
                continue
            text = path.read_text(encoding="utf-8", errors="replace")
            if path.name == "mqtt.cpp":
                text = text.replace(body, "")
            elif "esp_mqtt_client_config_t" not in text and "BEGIN CERTIFICATE" not in text:
                continue
            others += [f"{path.name}: {found}" for found in re.findall(
                r"cert_pem|crt_bundle_attach|use_global_ca_store|BEGIN CERTIFICATE", text)]
        self.assertEqual(others, [])

    def test_the_client_is_created_with_it(self):
        text = (FIRMWARE / "src/state/LKBX.wifi.cpp").read_text(encoding="utf-8")
        self.assertLess(text.index("trustBroker(mqtt_cfg);"),
                        text.index("esp_mqtt_client_init(&mqtt_cfg)"))
        self.assertLess(text.index("trustBroker(mqtt_cfg);"),
                        text.index("rememberMqttSettings(mqtt_cfg"))


if __name__ == "__main__":
    unittest.main()

#!/usr/bin/env python3
"""The certificate authorities the Lockbox accepts, and the check every build runs on them."""
import base64
import hashlib
import re
import types
import unittest
from pathlib import Path

import check_software

FIRMWARE = Path(__file__).resolve().parents[1] / "firmware"
SOURCE = "certs/trusted-authorities.pem"
TEXT = (FIRMWARE / SOURCE).read_text(encoding="utf-8")
ENTRY = re.compile(r"# ([^\n]+), until (\d{4}-\d\d-\d\d)\n# SHA-256 ([0-9a-f]{64})\n"
                   r"(-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----)\n", re.S)
RSA, ELLIPTIC_CURVE = bytes.fromhex("2a864886f70d010101"), bytes.fromhex("2a8648ce3d0201")
CURVES = {bytes.fromhex("2a8648ce3d030107"): "P-256", bytes.fromhex("2b81040022"): "P-384"}


def certificates(text):
    return [base64.b64decode(body) for body in re.findall(
        "-----BEGIN CERTIFICATE-----(.*?)-----END CERTIFICATE-----", text, re.S)]


def content_range(der, start):
    length, begin = der[start + 1], start + 2
    if length & 0x80:
        begin += length & 0x7F
        length = int.from_bytes(der[start + 2:begin], "big")
    return begin, begin + length


def content(element):
    """What is inside a DER element."""
    begin, end = content_range(element, 0)
    return element[begin:end]


def elements(der):
    """The elements inside a DER element, each with its own header."""
    position, end = content_range(der, 0)
    found = []
    while position < end:
        following = content_range(der, position)[1]
        found.append(der[position:following])
        position = following
    return found


def fields(certificate):
    """version, serial number, signature, issuer, validity, subject, key, ..."""
    return elements(elements(certificate)[0])


def last_day(certificate):
    until = elements(fields(certificate)[4])[1]
    text = content(until).decode("ascii")
    if until[0] == 0x17:  # UTCTime: two digits for the year, 1950 to 2049
        text = ("19" if text[:2] >= "50" else "20") + text
    return f"{text[:4]}-{text[4:6]}-{text[6:8]}"


def subject_texts(certificate):
    return [content(elements(attribute)[1]).decode("utf-8")
            for part in elements(fields(certificate)[5]) for attribute in elements(part)]


def pack(roots):
    """A list as ESP-IDF's gen_crt_bundle.py writes it."""
    return len(roots).to_bytes(2, "big") + b"".join(
        len(name).to_bytes(2, "big") + len(key).to_bytes(2, "big") + name + key
        for name, key in sorted(roots))


class ListTests(unittest.TestCase):
    def setUp(self):
        self.entries = [(name, day, digest, certificates(pem)[0])
                        for name, day, digest, pem in ENTRY.findall(TEXT)]

    def test_every_certificate_is_the_one_written_above_it(self):
        self.assertEqual(len(self.entries), len(certificates(TEXT)))
        for name, day, digest, certificate in self.entries:
            with self.subTest(name=name):
                self.assertIn(name, subject_texts(certificate))
                self.assertEqual(day, last_day(certificate))
                self.assertEqual(digest, hashlib.sha256(certificate).hexdigest())

    def test_every_certificate_is_a_root_with_a_key_the_device_can_use(self):
        for name, _, _, certificate in self.entries:
            with self.subTest(name=name):
                found = fields(certificate)
                self.assertEqual(found[3], found[5], "signed by another authority")
                algorithm, key = elements(found[6])
                kind = [content(part) for part in elements(algorithm)]
                if kind[0] == RSA:
                    modulus = content(elements(content(key)[1:])[0]).lstrip(b"\0")
                    self.assertIn(len(modulus) * 8, (2048, 4096))
                else:
                    self.assertEqual(kind[0], ELLIPTIC_CURVE)
                    self.assertIn(kind[1], CURVES)

    def test_no_name_is_there_twice(self):
        # The device looks an authority up by its name and tries only one key.
        names = [fields(certificate)[5] for _, _, _, certificate in self.entries]
        self.assertEqual(len(names), len(set(names)))

    def test_every_authority_our_providers_use_is_there(self):
        # They change from one to another without notice. Each line: the roots
        # that sign today, then the older ones whose signature servers send along.
        names = [name for name, *_ in self.entries]
        for authority, roots in {
            "Let's Encrypt": ("ISRG Root X1", "ISRG Root X2", "Root YE", "Root YR"),
            "Google": ("GTS Root R1", "GTS Root R4", "GlobalSign Root CA"),
            "Sectigo": ("Sectigo Public Server Authentication Root E46",
                        "Sectigo Public Server Authentication Root R46",
                        "USERTrust ECC Certification Authority",
                        "USERTrust RSA Certification Authority", "AAA Certificate Services"),
            "SSL.com": ("SSL.com TLS ECC Root CA 2022", "SSL.com TLS RSA Root CA 2022",
                        "SSL.com Root Certification Authority ECC",
                        "SSL.com Root Certification Authority RSA",
                        "AAA Certificate Services", "Certum Trusted Network CA"),
            # The broker's: G2 today, the G5 ones next (rad-app#3769).
            "DigiCert": ("DigiCert Global Root G2", "DigiCert TLS RSA4096 Root G5",
                         "DigiCert TLS ECC P384 Root G5", "DigiCert Global Root CA"),
        }.items():
            with self.subTest(authority=authority):
                self.assertEqual([root for root in roots if root not in names], [])

    def test_the_file_may_hold_certificates_and_nothing_else(self):
        kind = "PRIVATE" + " KEY"
        self.assertTrue(check_software.holds_only_certificates(TEXT))
        self.assertFalse(check_software.holds_only_certificates(
            TEXT + f"-----BEGIN {kind}-----\nAA==\n-----END {kind}-----\n"))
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
        self.roots = [tuple(fields(certificate)[5:7]) for certificate in certificates(TEXT)]

    def differences(self, roots, text=TEXT):
        return self.script["differences"](pack(roots), text)

    def test_the_list_of_the_file_passes(self):
        self.assertEqual(self.differences(self.roots), "")

    def test_missing_authorities_are_named(self):
        self.assertEqual(self.differences(self.roots[:1] + self.roots[2:3] + self.roots[4:]),
                         "it lacks number 2, 4 of the file")

    def test_the_list_of_an_older_build_is_refused(self):
        self.assertEqual(self.differences([*self.roots, (b"another name", b"another key")]),
                         "it has 1 that are not in the file")

    def test_a_name_with_another_key_does_not_count(self):
        swapped = [(self.roots[0][0], b"another key"), *self.roots[1:]]
        self.assertEqual(self.differences(swapped), "it lacks number 1 of the file and "
                         "it has 1 that are not in the file")

    def test_an_empty_file_does_not_pass(self):
        self.assertEqual(self.differences([], text=""), "the file has no certificate")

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

    def test_the_sdk_packs_the_file_and_not_its_own_list(self):
        defaults = (FIRMWARE / "sdkconfig.defaults").read_text(encoding="utf-8")
        self.assertEqual(sorted(re.findall(r"^\S*CERTIFICATE_BUNDLE\S*$", defaults, re.M)), [
            "CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y",
            "CONFIG_MBEDTLS_CERTIFICATE_BUNDLE_DEFAULT_NONE=y",
            "CONFIG_MBEDTLS_CUSTOM_CERTIFICATE_BUNDLE=y",
            f'CONFIG_MBEDTLS_CUSTOM_CERTIFICATE_BUNDLE_PATH="{SOURCE}"',
        ])


if __name__ == "__main__":
    unittest.main()

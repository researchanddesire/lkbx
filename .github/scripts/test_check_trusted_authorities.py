"""The weekly comparison of the firmware's certificate authorities with Mozilla's list."""
import contextlib
import datetime
import hashlib
import io
import json
import re
import unittest
import zipfile
from unittest import mock

import check_trusted_authorities as check
from check_trusted_authorities import Authority, ListError

TEXT = check.LIST.read_text(encoding="utf-8")
OURS = check.authorities(TEXT)
TODAY = datetime.date(2026, 12, 24)


def without(name, roots):
    return [one for one in roots if one.name != name]


MOZILLAS = [one for one in OURS if one.name not in check.KEPT]


class NewsTests(unittest.TestCase):
    def test_nothing_is_new_when_all_of_it_was_looked_at(self):
        left_out = [Authority(name, "SSL Corporation", datetime.date(2040, 1, 1), name) for name in check.LEFT_OUT]
        self.assertEqual([], check.news(OURS, MOZILLAS + left_out, TODAY))
        self.assertEqual([], check.settled(OURS, MOZILLAS, TODAY))

    def test_the_notes_are_about_this_list(self):
        names = {one.name for one in OURS}
        self.assertLessEqual(set(check.KEPT), names)
        self.assertFalse(set(check.LEFT_OUT) & names)

    def test_an_authority_that_left_mozillas_list(self):
        found = check.news(OURS, without("USERTrust RSA Certification Authority", MOZILLAS), TODAY)
        self.assertEqual(1, len(found))
        self.assertIn("**USERTrust RSA Certification Authority** (The USERTRUST Network) is no longer", found[0])

    def test_a_replaced_certificate_counts_as_left_and_new(self):
        old = next(one for one in OURS if one.name == "GTS Root R1")
        new = Authority(old.name, old.owner, old.until, "another certificate")
        found = check.news(OURS, without(old.name, MOZILLAS) + [new], TODAY)
        self.assertEqual(2, len(found))

    def test_a_new_root_of_an_authority_the_file_keeps_complete(self):
        found = check.news(without("ISRG Root X2", OURS), MOZILLAS, TODAY)
        self.assertEqual(1, len(found))
        self.assertIn("**ISRG Root X2** (Internet Security Research Group, until 2040-09-17) is new", found[0])

    def test_a_new_root_of_any_other_authority_is_no_news(self):
        self.assertEqual([], check.news(without("Amazon Root CA 1", OURS), MOZILLAS, TODAY))

    def test_an_authority_that_ends_within_two_years(self):
        until = next(one for one in OURS if one.name == "GTS Root R4").until
        self.assertNotIn("GTS Root R4", " ".join(check.news(OURS, MOZILLAS, until - check.NOTICE)))
        self.assertIn(f"**GTS Root R4** (Google Trust Services LLC) ends on {until}",
                      " ".join(check.news(OURS, MOZILLAS, until - datetime.timedelta(days=729))))

    def test_notes_that_can_go_do_not_fail_the_check(self):
        self.assertEqual([], check.news(OURS, OURS, TODAY))
        self.assertIn("Root YE is in Mozilla's list now: its line in `KEPT` can go.",
                      check.settled(OURS, OURS, TODAY))
        self.assertEqual(["GlobalSign Root CA ended on 2028-01-28: it can leave the file."],
                         check.settled(OURS, MOZILLAS, datetime.date(2028, 1, 29)))


def package(text, digest=None, kind="bdist_wheel"):
    """certifi as PyPI serves it: address -> bytes."""
    stream = io.BytesIO()
    with zipfile.ZipFile(stream, "w") as archive:
        archive.writestr("certifi/cacert.pem", text)
    wheel = stream.getvalue()
    return {check.CERTIFI: json.dumps({"info": {"version": "2026.11.20"}, "urls": [
        {"packagetype": kind, "url": "wheel",
         "digests": {"sha256": digest or hashlib.sha256(wheel).hexdigest()}}]}).encode(), "wheel": wheel}


class ListTests(unittest.TestCase):
    def test_the_list_comes_out_of_the_package(self):
        self.assertEqual(("2026.11.20", TEXT), check.mozillas_list(package(TEXT).__getitem__))

    def test_a_package_that_is_not_the_named_one_is_refused(self):
        with self.assertRaises(ListError):
            check.mozillas_list(package(TEXT, digest="0" * 64).__getitem__)
        with self.assertRaises(ListError):
            check.mozillas_list(package(TEXT, kind="sdist").__getitem__)

    def test_a_list_without_a_certificate_is_refused(self):
        with self.assertRaises(ListError):
            check.authorities("# nothing")

    def test_names_days_and_digests_are_those_of_the_file(self):
        written = re.findall(r"# ([^\n]+), until (\S+)\n# SHA-256 (\S+)\n", TEXT)
        self.assertEqual(written, [(one.name, str(one.until), one.sha256) for one in OURS])


class ExitTests(unittest.TestCase):
    def run_check(self, mozillas):
        output = io.StringIO()
        with (mock.patch.object(check, "mozillas_list", mozillas), mock.patch("sys.argv", ["check"]),
              mock.patch.dict("os.environ", {"GITHUB_STEP_SUMMARY": ""}),
              contextlib.redirect_stdout(output), contextlib.redirect_stderr(output)):
            return check.main(), output.getvalue()

    def test_exit_status(self):
        blocks = re.findall("-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----\n", TEXT, re.S)
        status, output = self.run_check(lambda: ("1", "".join(blocks[1:])))
        self.assertEqual(1, status)
        self.assertIn(f"**{OURS[0].name}**", output)

        def unreachable():
            raise OSError("no network")
        status, output = self.run_check(unreachable)
        self.assertEqual(2, status)
        self.assertIn("Could not compare the lists: no network", output)


if __name__ == "__main__":
    unittest.main()

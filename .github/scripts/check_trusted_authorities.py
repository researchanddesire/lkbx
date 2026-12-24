#!/usr/bin/env python3
"""Compare the certificate authorities the firmware accepts with Mozilla's list of today.

software/firmware/certs/trusted-authorities.pem changes only when somebody
changes it, and devices keep what they were built with for years. So every week
trusted-authorities.yml looks for what a person has to know early:

- an authority of the file has left Mozilla's list: browsers no longer accept it,
  and its owner is moving to another root;
- Mozilla has a new root of an authority that the file keeps complete: servers
  will come to use it;
- an authority of the file ends within two years.

KEPT and LEFT_OUT hold what somebody has looked at already, each with the
reason. Exit status: 0 when nothing is new, 1 when something is, 2 when
Mozilla's list could not be read.

Mozilla's list comes from certifi, the Python package that carries it. It is
read from the package and none of the package's code runs. It shows that an
authority has left, not that Mozilla has set a day for it. No server is asked
for its certificate.
"""

from __future__ import annotations

import argparse
import base64
import datetime
import hashlib
import io
import json
import os
import re
import ssl
import sys
import urllib.request
import zipfile
from dataclasses import dataclass
from pathlib import Path

LIST = Path(__file__).resolve().parents[2] / "software" / "firmware" / "certs" / "trusted-authorities.pem"
CERTIFI = "https://pypi.org/pypi/certifi/json"
NOTICE = datetime.timedelta(days=2 * 365)

# Authorities of the file that Mozilla's list does not have.
SIGNED_FOR_NEWER = "no longer in Mozilla's list; it signed for newer roots"
KEPT = {
    "Root YE": "too new for Mozilla's list",
    "Root YR": "too new for Mozilla's list",
    "GlobalSign Root CA": SIGNED_FOR_NEWER,
    "AAA Certificate Services": SIGNED_FOR_NEWER,
    "Starfield Class 2 Certification Authority": SIGNED_FOR_NEWER,
    "DigiCert Global Root CA": SIGNED_FOR_NEWER,
}

# Whose roots the file keeps complete, as the certificates write the owner.
COMPLETE = {
    "ISRG", "Internet Security Research Group",                                 # Let's Encrypt
    "Google Trust Services LLC", "Google Trust Services",
    "Sectigo Limited", "The USERTRUST Network", "COMODO CA Limited", "Comodo CA Limited",
    "SSL Corporation",
    "DigiCert, Inc.", "DigiCert Inc",
}

# Roots of these owners in Mozilla's list that the file does without.
LEFT_OUT = {
    "COMODO ECC Certification Authority": "Sectigo's earlier line, followed by USERTrust and its own roots",
    "COMODO RSA Certification Authority": "Sectigo's earlier line, followed by USERTrust and its own roots",
    "DigiCert Assured ID Root G2": "the broker's certificates come from the Global and the G5 roots",
    "DigiCert Assured ID Root G3": "the broker's certificates come from the Global and the G5 roots",
    "DigiCert Trusted Root G4": "the broker's certificates come from the Global and the G5 roots",
    "SSL.com EV Root Certification Authority RSA R2": "SSL.com's line for extended validation",
    "SSL.com EV Root Certification Authority ECC": "SSL.com's line for extended validation",
}


class ListError(Exception):
    """A list that could not be read."""


@dataclass(frozen=True)
class Authority:
    name: str
    owner: str
    until: datetime.date
    sha256: str


def authority(der: bytes) -> Authority:
    """What a root certificate says about itself."""
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    context.load_verify_locations(cadata=der)
    found = context.get_ca_certs()
    if len(found) != 1:
        raise ListError("A certificate in the list is not an authority's")
    subject = {key: value for part in found[0]["subject"] for key, value in part}
    owner = subject.get("organizationName", "")
    name = subject.get("commonName", owner)
    if name == owner:       # GlobalSign and Starfield name their roots in the unit
        name = subject.get("organizationalUnitName", name)
    until = datetime.datetime.fromtimestamp(ssl.cert_time_to_seconds(found[0]["notAfter"]),
                                            datetime.timezone.utc).date()
    return Authority(name, owner, until, hashlib.sha256(der).hexdigest())


def authorities(text: str) -> list[Authority]:
    bodies = re.findall("-----BEGIN CERTIFICATE-----(.*?)-----END CERTIFICATE-----", text, re.S)
    if not bodies:
        raise ListError("A list without a certificate")
    return [authority(base64.b64decode(body)) for body in bodies]


def download(url: str) -> bytes:
    with urllib.request.urlopen(url, timeout=60) as response:
        return response.read()


def mozillas_list(fetch=download) -> tuple[str, str]:
    """The version of the newest certifi and the list in it."""
    package = json.loads(fetch(CERTIFI))
    wheel = next((file for file in package["urls"] if file["packagetype"] == "bdist_wheel"), None)
    if wheel is None:
        raise ListError("certifi has no wheel")
    data = fetch(wheel["url"])
    if hashlib.sha256(data).hexdigest() != wheel["digests"]["sha256"]:
        raise ListError("certifi's wheel is not the one PyPI names")
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        return package["info"]["version"], archive.read("certifi/cacert.pem").decode("utf-8")


def news(ours: list[Authority], mozillas: list[Authority], today: datetime.date) -> list[str]:
    """What nobody has looked at yet, one sentence each."""
    have, listed = {one.sha256 for one in ours}, {one.sha256 for one in mozillas}
    found = []
    for one in ours:
        if one.sha256 not in listed and one.name not in KEPT:
            found.append(f"**{one.name}** ({one.owner}) is no longer in Mozilla's list. Find out why. "
                         "If browsers refuse it, no server of ours may use it, and the root that follows it "
                         "has to be in the file. If it stays for the newer roots it signed, note it in `KEPT`.")
        if one.name not in KEPT and one.until - today < NOTICE:
            found.append(f"**{one.name}** ({one.owner}) ends on {one.until}. Release firmware with the root "
                         "that follows it well before that day.")
    for one in mozillas:
        if one.owner in COMPLETE and one.sha256 not in have and one.name not in LEFT_OUT:
            found.append(f"**{one.name}** ({one.owner}, until {one.until}) is new in Mozilla's list. Add it to "
                         "the file, or note in `LEFT_OUT` why not.")
    return found


def settled(ours: list[Authority], mozillas: list[Authority], today: datetime.date) -> list[str]:
    """Notes that can go. They don't fail the check."""
    listed = {one.sha256 for one in mozillas}
    return ([f"{one.name} is in Mozilla's list now: its line in `KEPT` can go."
             for one in ours if one.name in KEPT and one.sha256 in listed]
            + [f"{one.name} ended on {one.until}: it can leave the file."
               for one in ours if one.until < today])


def report(text: str) -> None:
    print(text)
    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary:
        with open(summary, "a", encoding="utf-8") as stream:
            stream.write(text + "\n")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--list", type=Path, default=LIST, help="the firmware's list")
    arguments = parser.parse_args()
    today = datetime.datetime.now(datetime.timezone.utc).date()
    try:
        ours = authorities(arguments.list.read_text(encoding="utf-8"))
        version, text = mozillas_list()
        mozillas = authorities(text)
    except (ListError, OSError, ValueError, KeyError, zipfile.BadZipFile) as error:
        print(f"Could not compare the lists: {error}", file=sys.stderr)
        return 2
    found = news(ours, mozillas, today)
    report(f"## Certificate authorities\n\nThe firmware accepts {len(ours)}, Mozilla {len(mozillas)} "
           f"(certifi {version}).\n")
    for line in found or ["Nothing new."]:
        report(f"- {line}")
    for line in settled(ours, mozillas, today):
        report(f"- To tidy up: {line}")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())

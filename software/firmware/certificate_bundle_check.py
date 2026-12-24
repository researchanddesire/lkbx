Import("env")

# The firmware trusts the root certificates in $BUILD_DIR/x509_crt_bundle:
# ESP-IDF's list and the ones of certs/digicert-g5.pem. PlatformIO only prints
# a warning when it cannot find that file, and it keeps the list that an
# earlier build left behind, so every build looks for the roots in the list.
import base64
import hashlib
import re
import sys
from pathlib import Path

# DigiCert Global Root G2, which the broker's certificate leads to in 2026: the
# SHA-256 of its public key (DER). ESP-IDF's list has it.
BROKER_ROOT = "8bb593a93be1d0e8a822bb887c547890c3e706aad2dab76254f97fb36b82fc26"


def listed_roots(bundle):
    """Subject and public key (DER) of every root in the list."""
    position = 2
    for _ in range(int.from_bytes(bundle[:2], "big")):
        middle = position + 4 + int.from_bytes(bundle[position : position + 2], "big")
        end = middle + int.from_bytes(bundle[position + 2 : position + 4], "big")
        yield bundle[position + 4 : middle], bundle[middle:end]
        position = end


def missing_roots(bundle, added):
    """What the list has to hold and does not: names, empty when all is well."""
    roots = list(listed_roots(bundle))
    certificates = [
        base64.b64decode(text)
        for text in re.findall(
            "-----BEGIN CERTIFICATE-----(.*?)-----END CERTIFICATE-----", added, re.S
        )
    ]
    missing = [
        "root %d of certs/digicert-g5.pem" % number
        for number, certificate in enumerate(certificates, 1)
        if not any(subject in certificate and key in certificate for subject, key in roots)
    ]
    if not certificates:
        missing.append("a root in certs/digicert-g5.pem")
    if not any(hashlib.sha256(key).hexdigest() == BROKER_ROOT for _, key in roots):
        missing.append("DigiCert Global Root G2")
    return missing


def check(target, source, env):
    bundle = Path(env.subst("$BUILD_DIR"), "x509_crt_bundle").read_bytes()
    added = Path(env.subst("$PROJECT_DIR"), "certs", "digicert-g5.pem").read_text()
    missing = missing_roots(bundle, added)
    if missing:
        sys.stderr.write(
            "The firmware's list of root certificates lacks %s. If this build "
            "folder is an old one, delete software/firmware/.pio and the "
            "sdkconfig.development-* files beside it, and build again.\n"
            % ", ".join(missing)
        )
        return 1
    print("The firmware's list of root certificates is complete (%d roots)"
          % int.from_bytes(bundle[:2], "big"))
    return 0


env.AddPreAction("$BUILD_DIR/${PROGNAME}.elf", check)

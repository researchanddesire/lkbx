Import("env")

# The firmware accepts the certificate authorities in certs/trusted-authorities.pem
# and no others. ESP-IDF packs their names and keys into $BUILD_DIR/x509_crt_bundle.
# PlatformIO only prints a warning when it cannot find that file, and it keeps the
# list that an earlier build left behind, so every build compares the two.
import base64
import re
import sys
from pathlib import Path

SOURCE = "certs/trusted-authorities.pem"


def packed_roots(bundle):
    """Name and public key (DER) of every authority in the packed list."""
    position = 2
    for _ in range(int.from_bytes(bundle[:2], "big")):
        middle = position + 4 + int.from_bytes(bundle[position : position + 2], "big")
        end = middle + int.from_bytes(bundle[position + 2 : position + 4], "big")
        yield bundle[position + 4 : middle], bundle[middle:end]
        position = end


def differences(bundle, text):
    """What tells the packed list from the file, in words: empty when nothing does."""
    roots = list(packed_roots(bundle))
    certificates = [
        base64.b64decode(body)
        for body in re.findall(
            "-----BEGIN CERTIFICATE-----(.*?)-----END CERTIFICATE-----", text, re.S
        )
    ]
    if not certificates:
        return "the file has no certificate"

    def belong(root, certificate):
        return root[0] in certificate and root[1] in certificate

    missing = [
        str(number)
        for number, certificate in enumerate(certificates, 1)
        if not any(belong(root, certificate) for root in roots)
    ]
    others = sum(
        not any(belong(root, certificate) for certificate in certificates) for root in roots
    )
    found = []
    if missing:
        found.append("it lacks number %s of the file" % ", ".join(missing))
    if others:
        found.append("it has %d that are not in the file" % others)
    return " and ".join(found)


def check(target, source, env):
    bundle = Path(env.subst("$BUILD_DIR"), "x509_crt_bundle").read_bytes()
    text = Path(env.subst("$PROJECT_DIR"), SOURCE).read_text(encoding="utf-8")
    found = differences(bundle, text)
    if found:
        sys.stderr.write(
            "The firmware's list of certificate authorities is not the one in %s: "
            "%s. If this build folder is an old one, delete software/firmware/.pio "
            "and the sdkconfig.development-* files beside it, and build again.\n"
            % (SOURCE, found)
        )
        return 1
    print(
        "The firmware trusts the %d certificate authorities of %s"
        % (int.from_bytes(bundle[:2], "big"), SOURCE)
    )
    return 0


env.AddPreAction("$BUILD_DIR/${PROGNAME}.elf", check)

"""Build the Lockbox firmware at any commit and make the 16 MB flash image QEMU boots.

A build lives outside the repository, in <home>/builds/<sha12>-<env>/:
  firmware.elf      symbols for the debugger (never upload: it holds the build's settings); a block
                    with a negative length in its debug info is set to zero (debuginfo.py)
  flash.bin         bootloader 0x0, partitions 0x8000, OTA data 0xe000, firmware 0x10000
  flash-primed.bin  the same image after first setup (calibration, then onboarding to the home
                    menu), so a run from it is the start of a box that has been set up
  build.json        where it came from
"""
import datetime
import hashlib
import json
import os
import re
import shutil
import subprocess

import debuginfo
import emulator

FLASH_SIZE = 16 << 20
FIRMWARE_DIRS = ("software/firmware",)
DEFAULT_ENV = "staging-r8"


class BuildError(RuntimeError):
    pass


def git(repo, *args, check=True):
    out = subprocess.run(["git", "-C", repo] + list(args), capture_output=True, text=True)
    if check and out.returncode != 0:
        raise BuildError(f"git {' '.join(args)}: {out.stderr.strip()}")
    return out.stdout.strip()


def repo_root(start=None):
    return git(start or emulator.HERE, "rev-parse", "--show-toplevel")


def repo_slug(repo):
    slug = os.environ.get("GITHUB_REPOSITORY")
    if slug:
        return slug
    url = git(repo, "remote", "get-url", "origin", check=False)
    m = re.search(r"[:/]([^/:]+/[^/]+?)(?:\.git)?/?$", url)
    return m.group(1) if m else "researchanddesire/lkbx"


def resolve(repo, ref):
    for candidate in (ref, f"origin/{ref}"):
        out = subprocess.run(["git", "-C", repo, "rev-parse", "--verify", "--quiet", f"{candidate}^{{commit}}"],
                             capture_output=True, text=True)
        if out.returncode == 0:
            return out.stdout.strip()
    raise BuildError(f"{ref!r} is not a branch, tag or commit of {repo} (fetch it first)")


def firmware_dir(src):
    for rel in FIRMWARE_DIRS:
        if os.path.exists(os.path.join(src, rel, "platformio.ini")):
            return os.path.join(src, rel)
    raise BuildError(f"no PlatformIO project under {src}")


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def merge_image(build_out, core_dir, dest):
    """What `esptool.py merge_bin --fill-flash-size 16MB` writes: the four
    parts at their offsets in a flash image filled with 0xFF."""
    ota = os.path.join(build_out, "ota_data_initial.bin")
    image = bytearray(b"\xff" * FLASH_SIZE)
    for offset, path in ((0x0, os.path.join(build_out, "bootloader.bin")),
                         (0x8000, os.path.join(build_out, "partitions.bin")),
                         (0xe000, ota), (0x10000, os.path.join(build_out, "firmware.bin"))):
        if not os.path.exists(path):
            raise BuildError(f"the build did not write {path}")
        with open(path, "rb") as f:
            data = f.read()
        if offset + len(data) > FLASH_SIZE:
            raise BuildError(f"{path} does not fit a 16 MB flash at {offset:#x}")
        image[offset:offset + len(data)] = data
    with open(dest, "wb") as f:
        f.write(image)


def build_dir(sha, env):
    return os.path.join(emulator.home(), "builds", f"{sha[:12]}-{env}")


def find_build(spec, env=DEFAULT_ENV, repo=None):
    """A build folder from a path, or from a ref that was built before."""
    if os.path.exists(os.path.join(spec, "build.json")):
        return os.path.abspath(spec)
    sha = resolve(repo or repo_root(), spec)
    path = build_dir(sha, env)
    return path if os.path.exists(os.path.join(path, "build.json")) else None


def load(path):
    with open(os.path.join(path, "build.json")) as f:
        info = json.load(f)
    info["dir"] = path
    info["elf"] = os.path.join(path, "firmware.elf")
    info["flash"] = os.path.join(path, "flash.bin")
    info["flash_primed"] = os.path.join(path, "flash-primed.bin")
    return info


def build(ref="HEAD", env=DEFAULT_ENV, jobs=2, repo=None, source=None, ref_name=None, force=False, log=print):
    """Build `ref` in its own worktree (or the checkout `source` in place) and
    write the build folder. Returns its path."""
    tools = emulator.find_tools()
    if not tools["pio"]:
        raise BuildError("PlatformIO (pio) was not found; install it from .github/requirements/platformio.txt or set PIO")
    repo = repo or repo_root(source)
    if source:
        src = os.path.abspath(source)
        sha = git(src, "rev-parse", "HEAD")
        dirty = bool(git(src, "status", "--porcelain", "--untracked-files=no"))
    else:
        sha = resolve(repo, ref)
        src = os.path.join(emulator.home(), "src", sha[:12])
        dirty = False
        if not os.path.exists(os.path.join(src, ".git")):
            os.makedirs(os.path.dirname(src), exist_ok=True)
            git(repo, "worktree", "add", "--detach", src, sha)
    out = build_dir(sha, env)
    if os.path.exists(os.path.join(out, "build.json")) and not force and not dirty:
        log(f"already built: {out}")
        return out
    fw = firmware_dir(src)
    os.makedirs(out, exist_ok=True)
    log(f"building {sha[:12]} ({env}) in {fw} with -j {jobs}")
    with open(os.path.join(out, "build.log"), "w") as logf:
        done = subprocess.run([tools["pio"], "run", "-e", env, "-j", str(jobs)], cwd=fw, stdout=logf,
                              stderr=subprocess.STDOUT)
    if done.returncode != 0:
        raise BuildError(f"pio run -e {env} failed; see {out}/build.log")
    pio_out = os.path.join(fw, ".pio", "build", env)
    core = os.environ.get("PLATFORMIO_CORE_DIR") or os.path.expanduser("~/.platformio")
    merge_image(pio_out, core, os.path.join(out, "flash.bin"))
    shutil.copyfile(os.path.join(pio_out, "firmware.elf"), os.path.join(out, "firmware.elf"))
    primed = os.path.join(out, "flash-primed.bin")
    if os.path.exists(primed):
        os.remove(primed)
    pio_version = (subprocess.run([tools["pio"], "--version"], capture_output=True, text=True).stdout.strip()
                   .replace("PlatformIO Core, version ", "platformio "))
    platform = ""
    with open(os.path.join(fw, "platformio.ini")) as f:
        m = re.search(r"^platform\s*=\s*(\S+)", f.read(), re.MULTILINE)
        platform = m.group(1) if m else ""
    elf_sha256 = sha256(os.path.join(out, "firmware.elf"))      # of the ELF as it was built
    info = {
        "repo": repo_slug(repo), "ref": ref_name or (ref if not source else git(src, "rev-parse", "--abbrev-ref", "HEAD")),
        "sha": sha, "env": env, "dirty": dirty, "elf_sha256": elf_sha256,
        "debug_info_repairs": debuginfo.repair(os.path.join(out, "firmware.elf"), log),
        "build": ", ".join(x for x in (pio_version, platform) if x),
        "built": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        # the checkout it was built from: its platformio.ini names what a run file must not hold
        "source_dir": src,
    }
    with open(os.path.join(out, "build.json"), "w") as f:
        json.dump(info, f, indent=2)
        f.write("\n")
    log(f"built {out}")
    return out


def import_build(elf, flash, sha, env=DEFAULT_ENV, ref=None, repo="researchanddesire/lkbx", primed=None, log=print):
    """Register an ELF and flash image built elsewhere as a build folder."""
    out = build_dir(sha, env)
    os.makedirs(out, exist_ok=True)
    shutil.copyfile(elf, os.path.join(out, "firmware.elf"))
    shutil.copyfile(flash, os.path.join(out, "flash.bin"))
    if primed:
        shutil.copyfile(primed, os.path.join(out, "flash-primed.bin"))
    elf_sha256 = sha256(os.path.join(out, "firmware.elf"))      # of the ELF as it was built
    info = {"repo": repo, "ref": ref or sha[:7], "sha": sha, "env": env, "dirty": False,
            "elf_sha256": elf_sha256, "build": "imported",
            "debug_info_repairs": debuginfo.repair(os.path.join(out, "firmware.elf"), log),
            "built": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")}
    with open(os.path.join(out, "build.json"), "w") as f:
        json.dump(info, f, indent=2)
        f.write("\n")
    log(f"imported {out}")
    return out


def check_debug_info(path, log=print):
    """Repair the ELF of a build folder written before the tooling did so at the build
    (its build.json does not say how many repairs were made). Returns the folder."""
    name = os.path.join(path, "build.json")
    with open(name) as f:
        info = json.load(f)
    if "debug_info_repairs" not in info:
        info["debug_info_repairs"] = debuginfo.repair(os.path.join(path, "firmware.elf"), log)
        with open(name, "w") as f:
            json.dump(info, f, indent=2)
            f.write("\n")
    return path


def prime(path, log=print, scenarios=None):
    """Play first setup against the image and keep the flash: the calibration boot (Enter pressed,
    the motor finds its direction, the firmware restarts), then onboarding to the home menu.
    A run from the primed image is the start of a box that has been set up and has no Wi-Fi."""
    info = load(check_debug_info(path, log))
    if os.path.exists(info["flash_primed"]):
        return info["flash_primed"]
    scenarios = scenarios or PRIME_SCENARIOS
    flash = info["flash"]
    variant = emulator.variant_of(info.get("env"))
    for i, (name, sc) in enumerate(scenarios):
        log(f"priming {path}: {name}")
        raw = os.path.join(path, f"prime-{i + 1}")
        kept = os.path.join(path, f"flash-prime-{i + 1}.tmp")
        session = emulator.Session(emulator.find_tools(), flash, info["elf"], raw, scenario=sc,
                                   wall_s=sc.get("limits", {}).get("wall_s", 1800), keep_flash=kept,
                                   variant=variant, world=sc.get("world"))
        result = session.start().wait()
        if not result.get("finished"):
            for j in range(i + 1):
                tmp = os.path.join(path, f"flash-prime-{j + 1}.tmp")
                if os.path.exists(tmp):
                    os.remove(tmp)
            raise BuildError(f"priming ended early in {name} ({result.get('outcome')}, {result.get('phase')}); "
                             f"see {raw}/gdb.log")
        flash = kept
    os.replace(flash, info["flash_primed"])
    for j in range(len(scenarios) - 1):
        os.remove(os.path.join(path, f"flash-prime-{j + 1}.tmp"))
    return info["flash_primed"]


def flash_after(info, scenario, text, log=print):
    """The flash `scenario` leaves behind, played from the primed image: its end is a power cut, and a
    run from this image is the next start of the same box. Kept in the build folder under the
    scenario's own digest, so an edited scenario is played again."""
    path = info["dir"]
    primed = prime(path, log)
    dest = os.path.join(path, f"flash-after-{scenario['id']}-{hashlib.sha256(text.encode()).hexdigest()[:12]}.bin")
    if os.path.exists(dest):
        return dest
    log(f"playing {scenario['id']} first, for the flash it leaves")
    raw = os.path.join(path, f"after-{scenario['id']}")
    kept = dest + ".tmp"
    session = emulator.Session(emulator.find_tools(), primed, info["elf"], raw, scenario=scenario,
                               end_tick=int(scenario.get("limits", {}).get("firmware_ms", 0)),
                               wall_s=scenario.get("limits", {}).get("wall_s", 1800), keep_flash=kept,
                               variant=emulator.variant_of(info.get("env")), world=scenario.get("world"))
    result = session.start().wait()
    if not result.get("finished"):
        if os.path.exists(kept):
            os.remove(kept)
        raise BuildError(f"{scenario['id']} ended early ({result.get('outcome')}, {result.get('phase')}); "
                         f"see {raw}/gdb.log")
    os.replace(kept, dest)
    return dest


def _load_prime_scenarios():
    here = os.path.join(emulator.HERE, "scenarios")
    out = []
    for name in ("first-boot", "onboarding"):
        with open(os.path.join(here, f"{name}.scenario.json"), encoding="utf-8") as f:
            out.append((name, json.load(f)))
    return out


PRIME_SCENARIOS = _load_prime_scenarios()

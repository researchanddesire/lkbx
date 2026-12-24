"""What someone outside R+D runs into first: a clone, its guides and its build commands."""
import configparser
from pathlib import Path
import re
import subprocess
import unittest
from urllib.parse import unquote


ROOT = Path(__file__).resolve().parents[2]
PLATFORMIO = ROOT / "software/firmware/platformio.ini"
# This repository's own files, linked by their address on GitHub.
OWN_FILE = re.compile(r"https://github\.com/researchanddesire/(?:lkbx|Open-Source-Chastity-Lockbox_LKBX)"
                      r"/(?:blob|tree)/main/([^\s)\"'#>]+)")
LINK = re.compile(r"\]\(<?([^)\s>]+)|(?:src|href)=\"([^\"]+)\"")
ENVIRONMENT = re.compile(r"\bpio (?:run|test)\b[^\n`]*")
NAMED = re.compile(r"(?:-e|--environment)[ =]([\w-]+)")


def git(*arguments):
    result = subprocess.run(["git", *arguments], cwd=ROOT, capture_output=True, text=True)
    return result.returncode, result.stdout


@unittest.skipUnless((ROOT / ".git").exists(), "needs a clone, not a ZIP download")
class PublicTreeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        _, listing = git("ls-files", "-z", "--cached", "--others", "--exclude-standard", "*.md", "*.mdx")
        cls.guides = [ROOT / name for name in listing.split("\0") if name and (ROOT / name).is_file()]

    def test_every_file_is_in_the_repository_itself(self):
        # GitHub's ZIP download and a clone without git-lfs hold only a pointer
        # in place of a file stored with Git LFS.
        _, pointers = git("grep", "--cached", "-l", "^version https://git-lfs.github.com/spec/")
        self.assertEqual(pointers.split("\n")[:-1], [], "store these as plain Git files")

    def test_links_between_files_lead_somewhere(self):
        missing = []
        for guide in self.guides:
            text = guide.read_text(encoding="utf-8")
            targets = [ROOT / unquote(path) for path in OWN_FILE.findall(text)]
            for link in LINK.findall(text):
                target = (link[0] or link[1]).split("#")[0]
                # Addresses of the published sites, such as /lockbox/bom, are not files here.
                if target and not re.match(r"[a-z]+:|/|\{", target):
                    targets.append(guide.parent / unquote(target))
            missing += [f"{guide.relative_to(ROOT)}: {target}" for target in targets if not target.exists()]
        self.assertEqual(missing, [])

    def test_build_commands_name_real_profiles(self):
        project = configparser.ConfigParser(interpolation=None, strict=False)
        project.read(PLATFORMIO, encoding="utf-8")
        profiles = {section[4:] for section in project.sections() if section.startswith("env:")}
        named = {}
        for guide in self.guides:
            for command in ENVIRONMENT.findall(guide.read_text(encoding="utf-8")):
                for profile in NAMED.findall(command):
                    named.setdefault(profile, set()).add(str(guide.relative_to(ROOT)))
        self.assertIn("community", named)
        self.assertEqual({profile: sorted(where) for profile, where in named.items() if profile not in profiles}, {})


if __name__ == "__main__":
    unittest.main()

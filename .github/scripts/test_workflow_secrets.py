"""Secrets stay in protected environments and away from package installs.

RAD_VERSION_CONTROL_PRIVATE_KEY mints tokens that push past branch rules, so
only jobs that run from main and declare an environment holding it may read
it, and every token they mint asks for named permissions only. No job that
installs packages or runs a build holds any secret, release secrets reach only
the steps that use them, and every action is pinned to a commit.
"""

import re
import unittest
from pathlib import Path

WORKFLOWS = Path(__file__).resolve().parents[1] / "workflows"
APP_KEY = "secrets.RAD_VERSION_CONTROL_PRIVATE_KEY"
# version-control: main only (sync and hub notification).
# firmware-production: main only (version bump and candidate publish).
APP_KEY_ENVIRONMENTS = {"version-control", "firmware-production"}
MAIN_ONLY = "github.ref == 'refs/heads/main'"
PINNED = re.compile(r"uses: [\w.-]+/[\w.-]+@[0-9a-f]{40}(\s|$)")
# An action or reusable workflow in another repository, by full commit SHA.
PINNED_REFERENCE = re.compile(r"^[\w.-]+/[\w.-]+(/[\w./-]+)?@[0-9a-f]{40}$")
# Steps that fetch and run third-party code: package managers and PlatformIO,
# which downloads toolchains and libraries and runs their build scripts.
INSTALLS = re.compile(r"pip install|\bpio |\bnpm |\bpnpm |apt-get install")
# Jobs whose git push uses the credentials actions/checkout keeps.
PUSHES_WITH_CHECKOUT_CREDENTIALS = {
    ("finalize_release.yml", "tag"),
    ("hotfix-sync.yml", "sync"),
}


def jobs(text: str) -> dict[str, str]:
    body = text.split("\njobs:\n", 1)[1]
    parts = re.split(r"^  ([A-Za-z0-9_-]+):[ \t]*$", body, flags=re.MULTILINE)
    return dict(zip(parts[1::2], parts[2::2]))


def environment(job: str) -> str | None:
    match = re.search(
        r"^    environment:[ \t]*(\S.*)?$\n?((?:^      .*\n?)*)", job, flags=re.MULTILINE
    )
    if not match:
        return None
    if match.group(1):
        return match.group(1).strip()
    name = re.search(r"^      name:\s*(\S+)\s*$", match.group(2), flags=re.MULTILINE)
    return name.group(1) if name else None


def job_condition(job: str) -> str:
    match = re.search(r"^    if:\s*(.+)$", job, flags=re.MULTILINE)
    return match.group(1) if match else ""


def steps_using(job: str, action: str) -> list[str]:
    steps = re.split(r"^      - ", job, flags=re.MULTILINE)[1:]
    return [step for step in steps if f"uses: {action}@" in step]


def triggers(text: str) -> str:
    return text.split("\non:\n", 1)[1].split("\n\n", 1)[0]


def steps(job: str) -> list[str]:
    return re.split(r"^      - ", job, flags=re.MULTILINE)[1:]


def job_level(job: str) -> str:
    """The job's own keys, without its steps."""
    return re.split(r"^    steps:", job, flags=re.MULTILINE)[0]


def run_scripts(text: str) -> list[str]:
    scripts = []
    for match in re.finditer(r"^(\s+)(?:- )?run: *(\|-?|>-?)?(.*)$", text, flags=re.MULTILINE):
        indent, block, inline = match.groups()
        if not block:
            scripts.append(inline)
            continue
        body = []
        for line in text[match.end() + 1 :].splitlines():
            if line.strip() and len(line) - len(line.lstrip()) <= len(indent):
                break
            body.append(line)
        scripts.append("\n".join(body))
    return scripts


def all_jobs():
    for workflow in sorted(WORKFLOWS.glob("*.yml")):
        text = workflow.read_text()
        for name, job in jobs(text).items():
            yield workflow.name, name, job


class VersionControlKeyTests(unittest.TestCase):
    def app_key_jobs(self):
        found = []
        for workflow in sorted(WORKFLOWS.glob("*.yml")):
            text = workflow.read_text()
            for name, job in jobs(text).items():
                if APP_KEY in job:
                    found.append((workflow.name, name, job, text))
        return found

    def test_the_key_is_used_where_expected(self):
        self.assertEqual(
            sorted((workflow, name) for workflow, name, _, _ in self.app_key_jobs()),
            [
                ("hotfix-sync.yml", "sync"),
                ("publish_firmware.yml", "version"),
                ("trigger-assembly-docs.yml", "notify"),
            ],
        )

    def test_only_main_jobs_in_a_protected_environment_read_the_key(self):
        for workflow, name, job, _ in self.app_key_jobs():
            with self.subTest(workflow=workflow, job=name):
                self.assertIn(environment(job), APP_KEY_ENVIRONMENTS)
                self.assertIn(MAIN_ONLY, job_condition(job))

    def test_pull_request_workflows_never_read_the_key(self):
        for workflow in sorted(WORKFLOWS.glob("*.yml")):
            text = workflow.read_text()
            with self.subTest(workflow=workflow.name):
                if "pull_request" in triggers(text):
                    self.assertNotIn(APP_KEY, text)

    def test_app_tokens_are_pinned_and_ask_for_named_permissions(self):
        for workflow, name, job, _ in self.app_key_jobs():
            token_steps = steps_using(job, "actions/create-github-app-token")
            with self.subTest(workflow=workflow, job=name):
                self.assertEqual(len(token_steps), 1)
                step = token_steps[0]
                self.assertRegex(step, PINNED)
                self.assertRegex(step, r"\n\s+permission-[a-z-]+: (read|write)\n")
                # Every other action in a job that holds the key is pinned too.
                for line in job.splitlines():
                    if "uses: " in line:
                        self.assertRegex(line.strip().removeprefix("- "), PINNED)

    def test_the_hub_token_can_only_dispatch(self):
        job = jobs((WORKFLOWS / "trigger-assembly-docs.yml").read_text())["notify"]
        step = steps_using(job, "actions/create-github-app-token")[0]
        self.assertEqual(
            re.findall(r"permission-([a-z-]+): (read|write)", step),
            [("contents", "write")],
        )

    def test_every_action_is_pinned_to_a_commit(self):
        for workflow in sorted(WORKFLOWS.glob("*.yml")):
            for match in re.finditer(r"uses:\s*(\S+)", workflow.read_text()):
                reference = match.group(1)
                with self.subTest(workflow=workflow.name, uses=reference):
                    if not reference.startswith("./"):
                        self.assertRegex(reference, PINNED_REFERENCE)

    def test_a_changed_build_tool_is_built_and_run_on_the_rig(self):
        text = (WORKFLOWS / "pr-firmware.yml").read_text()
        paths = re.compile(re.search(r"^  VALIDATION_PATHS: '(.+)'$", text, flags=re.MULTILINE).group(1))
        self.assertTrue((WORKFLOWS.parent / "requirements" / "platformio.txt").is_file())
        self.assertRegex(".github/requirements/platformio.txt", paths)

    def test_jobs_that_install_packages_hold_no_secrets(self):
        for workflow, name, job in all_jobs():
            if INSTALLS.search(job):
                with self.subTest(workflow=workflow, job=name):
                    self.assertNotIn("secrets.", job)
                    self.assertIsNone(environment(job))

    def test_checkouts_keep_no_credentials_unless_the_job_pushes_with_them(self):
        for workflow, name, job in all_jobs():
            if (workflow, name) in PUSHES_WITH_CHECKOUT_CREDENTIALS:
                continue
            for step in steps_using(job, "actions/checkout"):
                with self.subTest(workflow=workflow, job=name):
                    self.assertRegex(step, r"\n\s+persist-credentials: false\n")

    def test_fix_branches_count_only_from_this_repository(self):
        policy = (WORKFLOWS / "pr-target-policy.yml").read_text()
        fix_rule = next(line for line in policy.splitlines() if "fix/.+" in line)
        self.assertIn('"$HEAD_REPOSITORY" == "$BASE_REPOSITORY"', fix_rule)


class ReleasePublishTests(unittest.TestCase):
    """publish_firmware.yml: no release secret on a runner that ran the build."""

    def setUp(self):
        self.text = (WORKFLOWS / "publish_firmware.yml").read_text()
        self.jobs = jobs(self.text)

    def test_version_build_and_publish_are_separate_jobs(self):
        self.assertEqual(
            list(self.jobs), ["detect_auto_version", "version", "build", "publish"]
        )
        self.assertRegex(self.jobs["build"], r"\n    needs: version\n")
        self.assertRegex(self.jobs["publish"], r"\n    needs: \[version, build\]\n")
        for name in ("version", "build", "publish"):
            with self.subTest(job=name):
                self.assertIn(MAIN_ONLY, job_condition(self.jobs[name]))

    def test_the_build_job_holds_no_secret_or_environment(self):
        build = self.jobs["build"]
        self.assertIsNone(environment(build))
        self.assertNotIn("secrets.", build)
        self.assertNotIn("version_token", build)
        self.assertNotRegex(job_level(build), r": write\b")
        self.assertIn("pio run", build)
        self.assertIn("--require-hashes", build)

    def test_the_secret_jobs_install_nothing(self):
        for name in ("version", "publish"):
            with self.subTest(job=name):
                self.assertEqual(environment(self.jobs[name]), "firmware-production")
                self.assertNotRegex(self.jobs[name], INSTALLS)

    def test_release_secrets_reach_only_the_steps_that_use_them(self):
        self.assertNotRegex(job_level(self.text.split("\njobs:\n", 1)[0]), "secrets[.]")
        expected = {
            "version": {"actions/create-github-app-token", "allocate_version.sh"},
            "publish": {"publish_immutable_firmware.py"},
        }
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                self.assertNotIn("secrets.", job_level(job))
                users = set()
                for step in steps(job):
                    if "secrets." not in step:
                        continue
                    found = [user for user in expected.get(name, ()) if user in step]
                    self.assertEqual(len(found), 1, step)
                    users.update(found)
                self.assertEqual(users, expected.get(name, set()))

    def test_the_app_token_reaches_git_only_in_the_version_step(self):
        version = self.jobs["version"]
        users = [step for step in steps(version) if "version_token.outputs.token" in step]
        self.assertEqual(len(users), 2)
        self.assertIn("actions/github-script", users[0])
        self.assertIn("allocate_version.sh", users[1])
        self.assertIn("GIT_CONFIG_COUNT", users[1])

    def test_publish_verifies_the_build_artifacts_before_publishing(self):
        publish = self.jobs["publish"]
        verify = publish.index("sha256sum --check --strict SHA256SUMS")
        self.assertLess(publish.index("actions/download-artifact"), verify)
        self.assertLess(verify, publish.index("publish_immutable_firmware.py"))
        self.assertIn("needs.build.outputs.sums_sha256", publish)

    def test_no_expression_is_expanded_inside_a_script(self):
        for script in run_scripts(self.text):
            self.assertNotIn("${{", script)


if __name__ == "__main__":
    unittest.main()

"""The version-control App key stays in protected environments.

RAD_VERSION_CONTROL_PRIVATE_KEY mints tokens that push past branch rules, so
only jobs that run from main and declare an environment holding it may read
it, and every token they mint asks for named permissions only.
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
                ("publish_firmware.yml", "publish"),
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

    def test_fix_branches_count_only_from_this_repository(self):
        policy = (WORKFLOWS / "pr-target-policy.yml").read_text()
        fix_rule = next(line for line in policy.splitlines() if "fix/.+" in line)
        self.assertIn('"$HEAD_REPOSITORY" == "$BASE_REPOSITORY"', fix_rule)


if __name__ == "__main__":
    unittest.main()

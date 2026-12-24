import argparse
import hashlib
import json
import os
import tempfile
import unittest
import urllib.request
from pathlib import Path
from unittest import mock

import publish_immutable_firmware as publisher

from publish_immutable_firmware import (
    parse_artifact,
    trusted_url,
    read_version,
    validate_artifacts,
    validate_bridge_reproducibility_report,
    validate_hardware_variant,
    validate_upload_namespace,
)

STAGING_STORAGE = "https://meuaxbjzqrszxdvmacug.supabase.co/storage/v1/object"
OBJECT_PREFIX = "releases/1.2.3/abcdef1/r8"


class StandInDashboard:
    """Keeps what it is sent, like the control plane and its file storage.

    From call number `down_from` on it can't be reached. With `lost="answer"`
    that first call still takes effect, but its answer never arrives.
    """

    def __init__(self):
        self.files = {}
        self.sent = []
        self.release = None
        self.lifecycle = None
        self.validations = {}
        self.reach()

    def reach(self, down_from=None, back_at=None, lost="request"):
        self.calls = 0
        self.down_from = down_from
        self.back_at = back_at
        self.lost = lost

    def answer(self, action):
        self.calls += 1
        down = (
            self.down_from is not None
            and self.calls >= self.down_from
            and (self.back_at is None or self.calls < self.back_at)
        )
        if down and not (self.lost == "answer" and self.calls == self.down_from):
            raise OSError("connection lost")
        result = action()
        if down:
            raise OSError("connection lost")
        return result

    def request_json(self, url, _token, payload):
        action = {
            "uploads": self.uploads,
            "releases": self.releases,
            "validations": self.validation,
        }[url.rsplit("/", 1)[1]]
        return self.answer(lambda: action(payload))

    def upload_file(self, url, content, _content_type):
        def store():
            name = url.rsplit("/", 1)[1]
            self.sent.append(name)
            self.files[name] = content

        self.answer(store)

    def verify_public_object(self, url, sha256, size_bytes):
        def read():
            content = self.files[url.rsplit("/", 1)[1]]
            if (hashlib.sha256(content).hexdigest(), len(content)) != (
                sha256,
                size_bytes,
            ):
                raise RuntimeError(f"SHA-256 mismatch for {url}")
            return content

        return self.answer(read)

    def uploads(self, payload):
        uploads = []
        for artifact in payload["artifacts"]:
            name = artifact["filename"]
            stored = self.files.get(name)
            described = artifact
            if stored is not None:
                described = {
                    "sha256": hashlib.sha256(stored).hexdigest(),
                    "sizeBytes": len(stored),
                }
                if described["sha256"] != artifact["sha256"] and name != "provenance.json":
                    raise publisher.ControlPlaneHttpError(409, "Immutable object")
            uploads.append(
                {
                    "filename": name,
                    "sha256": described["sha256"],
                    "sizeBytes": described["sizeBytes"],
                    "objectPath": f"{OBJECT_PREFIX}/{name}",
                    "publicUrl": f"{STAGING_STORAGE}/public/{name}",
                    "signedUrl": None
                    if stored is not None
                    else f"{STAGING_STORAGE}/upload/{name}",
                    "alreadyExists": stored is not None,
                }
            )
        # The provenance is signed anew each time: the first one stored counts.
        stored = self.files.get("provenance.json")
        return {
            "objectPrefix": OBJECT_PREFIX,
            "provenance": json.loads(stored)["provenance"]
            if stored is not None
            else payload["provenance"],
            "uploads": uploads,
        }

    def releases(self, payload):
        if self.release is None:
            self.release = payload
            self.lifecycle = "validating"
        elif self.release != payload:
            raise publisher.ControlPlaneHttpError(409, "Immutable release conflict")
        return {"releaseId": "release-id", "lifecycle": self.lifecycle}

    def validation(self, payload):
        self.validations[payload["layer"]] = payload["status"]
        if payload["status"] == "failed":
            self.lifecycle = "failed"
        return {}


class RepeatedReleaseTests(unittest.TestCase):
    """A publish job that broke off can be started again.

    One job publishes the R2 and the R8 release, so a second attempt also meets
    a release that is already complete.
    """

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        version_file = self.root / "Version.h"
        version_file.write_text('#define VERSION "1.2.3"\n', encoding="utf-8")
        artifacts = []
        for role, filename, order, installable in (
            ("partitions", "partitions.bin", 1, False),
            ("application", "firmware.bin", 2, True),
            ("bootloader", "bootloader.bin", 3, False),
            ("web-installer", "web-installer.bin", 4, False),
        ):
            path = self.root / filename
            path.write_bytes(filename.encode())
            artifacts.append(publisher.Artifact(role, path, order, installable))
        self.args = argparse.Namespace(
            device_type="lkbx",
            hardware_variant="r8",
            track="main",
            build_sha="abcdef1",
            version_file=version_file,
            kind="firmware",
            artifact=artifacts,
        )
        self.attempts = 0

    def publish(self, dashboard):
        self.attempts += 1

        def create_provenance(*arguments):
            path, order = arguments[-2:]
            token = f"token.of.attempt-{self.attempts}"
            path.write_bytes(publisher.json_bytes({"provenance": token}))
            return publisher.Artifact("provenance", path, order, False), token

        with (
            mock.patch.dict(
                os.environ,
                {
                    "FIRMWARE_PUBLISH_TOKEN": "test-token",
                    "RUNNER_TEMP": str(self.root / f"runner-{self.attempts}"),
                },
                clear=True,
            ),
            mock.patch.multiple(
                publisher,
                request_json=dashboard.request_json,
                upload_file=dashboard.upload_file,
                verify_public_object=dashboard.verify_public_object,
                create_provenance=create_provenance,
            ),
        ):
            return publisher.publish(self.args)

    def assert_complete(self, dashboard, whole):
        """Every file was sent once, and the release names what is stored."""
        self.assertEqual(sorted(dashboard.sent), sorted(whole.files))
        self.assertEqual(
            dashboard.validations,
            {"build": "success", "unit": "success", "integration": "success"},
        )
        stored = json.loads(dashboard.files["provenance.json"])
        self.assertEqual(dashboard.release["provenance"], stored["provenance"])
        for artifact in dashboard.release["artifacts"]:
            content = dashboard.files[artifact["objectPath"].split("/")[-1]]
            self.assertEqual(
                (artifact["sha256"], artifact["sizeBytes"]),
                (hashlib.sha256(content).hexdigest(), len(content)),
            )

    def test_a_release_that_broke_off_can_be_published_again(self):
        whole = StandInDashboard()
        self.publish(whole)
        # 1 upload request, 7 files sent and checked, the release, 3 results.
        self.assertEqual(whole.calls, 19)
        for lost in ("request", "answer"):
            for down_from in range(1, whole.calls + 1):
                with self.subTest(lost=lost, down_from=down_from):
                    dashboard = StandInDashboard()
                    dashboard.reach(down_from=down_from, lost=lost)
                    with self.assertRaises(OSError):
                        self.publish(dashboard)
                    dashboard.reach()
                    self.assertEqual(self.publish(dashboard), "release-id")
                    self.assert_complete(dashboard, whole)

    def test_a_complete_release_can_be_published_again(self):
        """The R2 release, when the R8 release broke off."""
        dashboard = StandInDashboard()
        self.publish(dashboard)
        release, files = dashboard.release, dict(dashboard.files)
        dashboard.lifecycle = "active"
        self.assertEqual(self.publish(dashboard), "release-id")
        self.assertEqual(dashboard.release, release)
        self.assertEqual(dashboard.files, files)
        self.assert_complete(dashboard, dashboard)

    def test_a_release_marked_as_failed_is_not_published_again(self):
        """The dashboard never offers it, so the job must not end green."""
        dashboard = StandInDashboard()
        dashboard.reach(down_from=18, back_at=19)
        with self.assertRaises(OSError):
            self.publish(dashboard)
        self.assertEqual(dashboard.lifecycle, "failed")
        dashboard.reach()
        with self.assertRaisesRegex(RuntimeError, "under a new version"):
            self.publish(dashboard)


class PublisherTests(unittest.TestCase):
    def test_reads_numeric_semantic_version(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "Version.h"
            path.write_text('#define VERSION "1.2.3"\n')
            self.assertEqual(read_version(path), "1.2.3")

    def test_rejects_missing_artifact(self):
        with self.assertRaises(argparse.ArgumentTypeError):
            parse_artifact("application:missing.bin:1:true")

    def test_parses_installable_artifact(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "firmware.bin"
            path.write_bytes(b"firmware")
            artifact = parse_artifact(f"application:{path}:2:true")
            self.assertTrue(artifact.installable)
            self.assertEqual(artifact.install_order, 2)
            self.assertEqual(artifact.sha256, "c3bf47ea1f4a4a605470313cacb3a44f4a461f68c6faeab07e737610cb5ac835")

    def test_artifact_path_can_include_drive_letter(self):
        # Exercise the CLI grammar on every host, even when CI uses POSIX paths.
        with mock.patch.object(publisher.Path, "is_file", return_value=True), mock.patch.object(
            publisher.Artifact, "size_bytes", new_callable=mock.PropertyMock, return_value=8
        ):
            artifact = parse_artifact(r"application:C:\build\firmware.bin:2:true")
        self.assertEqual(str(artifact.path), r"C:\build\firmware.bin")
        self.assertEqual(artifact.install_order, 2)
        self.assertTrue(artifact.installable)

    def test_rejects_malformed_artifact_order_as_cli_error(self):
        with self.assertRaises(argparse.ArgumentTypeError):
            parse_artifact("application:firmware.bin:invalid:true")

    def test_lkbx_requires_explicit_psram_variant(self):
        validate_hardware_variant("lkbx", "r2")
        validate_hardware_variant("lkbx", "r8")
        with self.assertRaisesRegex(RuntimeError, "r2, r8"):
            validate_hardware_variant("lkbx", "default")
        validate_hardware_variant(
            "lkbx", "default", kind="migration", version="1.21.19"
        )
        for kind, version in (
            ("firmware", "1.21.19"),
            ("migration", "1.21.18"),
            ("migration", "1.21.20"),
        ):
            with self.assertRaisesRegex(RuntimeError, "reserved"):
                validate_hardware_variant(
                    "lkbx", "default", kind=kind, version=version
                )
        with self.assertRaisesRegex(RuntimeError, "default"):
            validate_hardware_variant("dtt", "r8")

    def test_lkbx_upload_prefix_is_variant_scoped(self):
        self.assertEqual(
            validate_upload_namespace(
                "lkbx", "r2", "abcdef1", "releases/1.2.3/abcdef1/r2"
            ),
            "releases/1.2.3/abcdef1/r2",
        )
        with self.assertRaisesRegex(RuntimeError, "hardware variant"):
            validate_upload_namespace(
                "lkbx", "r2", "abcdef1", "releases/1.2.3/abcdef1/r8"
            )

    def test_lkbx_bridge_upload_prefix_uses_migration_namespace(self):
        self.assertEqual(
            validate_upload_namespace(
                "lkbx",
                "default",
                "abcdef1",
                "releases/1.21.19/abcdef1/migration",
                "migration",
            ),
            "releases/1.21.19/abcdef1/migration",
        )
        with self.assertRaisesRegex(RuntimeError, "release kind"):
            validate_upload_namespace(
                "lkbx",
                "default",
                "abcdef1",
                "releases/1.21.19/abcdef1",
                "migration",
            )
        with self.assertRaisesRegex(RuntimeError, "release kind"):
            validate_upload_namespace(
                "lkbx",
                "default",
                "abcdef1",
                "releases/1.21.19/abcdef1/default/migration",
                "migration",
            )

    def test_lkbx_bridge_requires_matching_two_build_report(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            artifacts = []
            report_artifacts = []
            for index, (role, filename, installable) in enumerate(
                (
                    ("application", "firmware.bin", True),
                    ("bootloader", "bootloader.bin", False),
                    ("partitions", "partitions.bin", False),
                    ("web-installer", "web-installer.bin", False),
                ),
                start=1,
            ):
                path = root / filename
                path.write_bytes(filename.encode())
                artifact = parse_artifact(
                    f"{role}:{path}:{index}:{str(installable).lower()}"
                )
                artifacts.append(artifact)
                report_artifacts.append(
                    {
                        "filename": filename,
                        "sha256": artifact.sha256,
                        "sizeBytes": artifact.size_bytes,
                    }
                )
            report = root / "reproducibility.json"
            report.write_text(
                json.dumps(
                    {
                        "schemaVersion": 1,
                        "candidateCommit": "a" * 40,
                        "sourceDateEpoch": 1788022800,
                        "artifacts": report_artifacts,
                    }
                ),
                encoding="utf-8",
            )
            args = argparse.Namespace(
                device_type="lkbx",
                hardware_variant="default",
                kind="migration",
                build_sha="a" * 40,
                artifact=artifacts,
                reproducibility_report=report,
            )
            validate_bridge_reproducibility_report(args, "1.21.19")
            args.reproducibility_report = None
            with self.assertRaisesRegex(RuntimeError, "two-build"):
                validate_bridge_reproducibility_report(args, "1.21.19")
            args.reproducibility_report = report
            (root / "firmware.bin").write_bytes(b"different")
            with self.assertRaisesRegex(RuntimeError, "firmware.bin"):
                validate_bridge_reproducibility_report(args, "1.21.19")

    def test_lkbx_bridge_rejects_swapped_artifact_roles(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            artifacts = []
            report_artifacts = []
            for index, (role, filename, installable) in enumerate(
                (
                    ("bootloader", "firmware.bin", False),
                    ("application", "bootloader.bin", True),
                    ("partitions", "partitions.bin", False),
                    ("web-installer", "web-installer.bin", False),
                ),
                start=1,
            ):
                path = root / filename
                path.write_bytes(filename.encode())
                artifact = parse_artifact(
                    f"{role}:{path}:{index}:{str(installable).lower()}"
                )
                artifacts.append(artifact)
                report_artifacts.append(
                    {
                        "filename": filename,
                        "sha256": artifact.sha256,
                        "sizeBytes": artifact.size_bytes,
                    }
                )
            report = root / "reproducibility.json"
            report.write_text(
                json.dumps(
                    {
                        "schemaVersion": 1,
                        "candidateCommit": "a" * 40,
                        "sourceDateEpoch": 1788022800,
                        "artifacts": report_artifacts,
                    }
                ),
                encoding="utf-8",
            )
            args = argparse.Namespace(
                device_type="lkbx",
                hardware_variant="default",
                kind="migration",
                build_sha="a" * 40,
                artifact=artifacts,
                reproducibility_report=report,
            )
            with self.assertRaisesRegex(RuntimeError, "metadata"):
                validate_bridge_reproducibility_report(args, "1.21.19")

    def test_rejects_installable_web_installer(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            application = root / "firmware.bin"
            application.write_bytes(b"application")
            web_installer = root / "web-installer.bin"
            web_installer.write_bytes(b"factory")
            artifacts = [
                parse_artifact(f"application:{application}:1:true"),
                parse_artifact(f"web-installer:{web_installer}:2:true"),
            ]
            with self.assertRaisesRegex(RuntimeError, "non-installable"):
                validate_artifacts(artifacts)

    def test_requires_one_web_installer(self):
        with tempfile.TemporaryDirectory() as directory:
            application = Path(directory) / "firmware.bin"
            application.write_bytes(b"application")
            with self.assertRaisesRegex(RuntimeError, "exactly one"):
                validate_artifacts(
                    [parse_artifact(f"application:{application}:1:true")]
                )

    def test_publish_stores_web_installer_but_excludes_it_from_ota(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            version_file = root / "Version.h"
            version_file.write_text('#define VERSION "1.2.3"\n', encoding="utf-8")
            artifact_specs = (
                ("application", "firmware.bin", 1, True),
                ("bootloader", "bootloader.bin", 2, False),
                ("partitions", "partitions.bin", 3, False),
                ("web-installer", "web-installer.bin", 4, False),
            )
            artifacts = []
            for role, filename, order, installable in artifact_specs:
                path = root / filename
                path.write_bytes(filename.encode())
                artifacts.append(
                    parse_artifact(
                        f"{role}:{path}:{order}:{str(installable).lower()}"
                    )
                )

            requests = []
            canonical_provenance_bytes = (
                b'{"provenance":"canonical.token.value"}\n'
            )
            canonical_provenance_sha256 = hashlib.sha256(
                canonical_provenance_bytes
            ).hexdigest()

            def create_provenance(_args, _version, _manifest, _application, path, order):
                path.write_text('{"provenance":"test.token.value"}\n')
                return publisher.Artifact("provenance", path, order, False), "test.token.value"

            def request_json(url, _token, payload):
                requests.append((url, payload))
                if url.endswith("/uploads"):
                    prefix = "releases/1.2.3/abcdef1/r8"
                    return {
                        "objectPrefix": prefix,
                        "provenance": "canonical.token.value",
                        "uploads": [
                            {
                                "filename": artifact["filename"],
                                "signedUrl": (
                                    None
                                    if artifact["filename"]
                                    in {"web-installer.bin", "provenance.json"}
                                    else f"{STAGING_STORAGE}/upload/sign/{artifact['filename']}?token=t"
                                ),
                                "publicUrl": f"{STAGING_STORAGE}/public/{artifact['filename']}",
                                "objectPath": f"{prefix}/{artifact['filename']}",
                                "sha256": (
                                    canonical_provenance_sha256
                                    if artifact["filename"] == "provenance.json"
                                    else artifact["sha256"]
                                ),
                                "sizeBytes": (
                                    len(canonical_provenance_bytes)
                                    if artifact["filename"] == "provenance.json"
                                    else artifact["sizeBytes"]
                                ),
                                "alreadyExists": (
                                    artifact["filename"]
                                    in {"web-installer.bin", "provenance.json"}
                                ),
                            }
                            for artifact in payload["artifacts"]
                        ],
                    }
                if url.endswith("/releases"):
                    return {"releaseId": "00000000-0000-0000-0000-000000000001"}
                return {}

            args = argparse.Namespace(
                device_type="lkbx",
                hardware_variant="r8",
                track="staging",
                build_sha="abcdef1",
                version_file=version_file,
                kind="firmware",
                artifact=artifacts,
            )
            environment = {
                "FIRMWARE_PUBLISH_TOKEN": "test-token",
                "RUNNER_TEMP": str(root / "runner"),
            }

            def verify_public_object(url, _sha256, _size_bytes):
                if url.endswith("/provenance.json"):
                    return canonical_provenance_bytes
                return b"verified"

            with (
                mock.patch.dict(os.environ, environment, clear=False),
                mock.patch.object(publisher, "request_json", side_effect=request_json),
                mock.patch.object(publisher, "upload_file") as upload_file,
                mock.patch.object(
                    publisher,
                    "verify_public_object",
                    side_effect=verify_public_object,
                ) as verify_public_object,
                mock.patch.object(
                    publisher, "create_provenance", side_effect=create_provenance
                ),
            ):
                publisher.publish(args)

            upload_request = next(
                payload for url, payload in requests if url.endswith("/uploads")
            )
            release_request = next(
                payload for url, payload in requests if url.endswith("/releases")
            )
            self.assertIn(
                "web-installer",
                {artifact["role"] for artifact in upload_request["artifacts"]},
            )
            self.assertEqual(upload_request["kind"], "firmware")
            self.assertEqual(upload_request["hardwareVariant"], "r8")
            self.assertEqual(upload_request["provenance"], "test.token.value")
            self.assertEqual(release_request["hardwareVariant"], "r8")
            self.assertEqual(
                [artifact["role"] for artifact in release_request["artifacts"]],
                ["application", "web-installer", "manifest", "provenance"],
            )
            self.assertEqual(
                release_request["provenance"], "canonical.token.value"
            )
            provenance_release_artifact = next(
                artifact
                for artifact in release_request["artifacts"]
                if artifact["role"] == "provenance"
            )
            self.assertEqual(
                provenance_release_artifact["sha256"],
                canonical_provenance_sha256,
            )
            self.assertEqual(
                provenance_release_artifact["sizeBytes"],
                len(canonical_provenance_bytes),
            )
            self.assertEqual(upload_file.call_count, 5)
            self.assertEqual(verify_public_object.call_count, 7)
            provenance_verify = next(
                call
                for call in verify_public_object.call_args_list
                if call.args[0].endswith("/provenance.json")
            )
            self.assertEqual(provenance_verify.args[1], canonical_provenance_sha256)
            self.assertEqual(
                provenance_verify.args[2], len(canonical_provenance_bytes)
            )
            self.assertNotIn(
                f"{STAGING_STORAGE}/upload/sign/web-installer.bin?token=t",
                [call.args[0] for call in upload_file.call_args_list],
            )
            self.assertNotIn(
                f"{STAGING_STORAGE}/upload/sign/provenance.json?token=t",
                [call.args[0] for call in upload_file.call_args_list],
            )
            self.assertEqual(
                (root / "runner/firmware-release/r8/provenance.json").read_bytes(),
                canonical_provenance_bytes,
            )
            manifest = json.loads(
                (root / "runner/firmware-release/r8/manifest.json").read_text()
            )
            self.assertEqual(manifest["hardwareVariant"], "r8")
            self.assertEqual(
                [artifact["role"] for artifact in manifest["artifacts"]],
                ["application", "bootloader", "partitions", "web-installer"],
            )

    def test_release_includes_manifest_and_provenance(self):
        application = publisher.Artifact(
            "application", Path("firmware.bin"), 2, True
        )
        manifest = publisher.Artifact("manifest", Path("manifest.json"), 5, False)
        provenance = publisher.Artifact(
            "provenance", Path("provenance.json"), 7, False
        )
        self.assertEqual(
            [
                artifact.role
                for artifact in publisher.complete_release_artifacts(
                    [application], manifest, provenance
                )
            ],
            ["application", "manifest", "provenance"],
        )

    def test_control_plane_hosts_are_fixed(self):
        with mock.patch.dict(
            os.environ,
            {
                "FIRMWARE_CONTROL_PLANE_BASE_URL": "https://attacker.test",
                "FIRMWARE_UPLOAD_BASE_URL": "https://attacker.test",
            },
        ):
            self.assertEqual(
                publisher.control_plane_urls("main"),
                (
                    "https://dashboard.researchanddesire.com",
                    "https://dashboard.researchanddesire.com",
                ),
            )
            self.assertEqual(
                publisher.control_plane_urls("staging"),
                (
                    "https://dashboard.researchanddesire.com",
                    "https://staging.researchanddesire.com",
                ),
            )

    def test_publish_fails_when_the_control_plane_refuses_provenance(self):
        """A release is never published without its signed provenance."""
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            version_file = root / "Version.h"
            version_file.write_text('#define VERSION "1.2.3"\n', encoding="utf-8")
            artifacts = []
            for role, filename, order, installable in (
                ("application", "firmware.bin", 1, True),
                ("web-installer", "web-installer.bin", 4, False),
            ):
                path = root / filename
                path.write_bytes(filename.encode())
                artifacts.append(
                    parse_artifact(f"{role}:{path}:{order}:{str(installable).lower()}")
                )
            requests = []

            def create_provenance(_args, _version, _manifest, _application, path, order):
                path.write_text('{"provenance":"test.token.value"}\n')
                return publisher.Artifact("provenance", path, order, False), "test.token.value"

            def request_json(url, _token, payload):
                requests.append((url, payload))
                raise publisher.ControlPlaneHttpError(
                    400,
                    '{"issues":[{"code":"invalid_value","values":'
                    '["application","manifest","release"],"path":'
                    '["artifacts",6,"role"]}]}',
                )

            args = argparse.Namespace(
                device_type="lkbx",
                hardware_variant="r8",
                track="main",
                build_sha="abcdef1",
                version_file=version_file,
                kind="firmware",
                artifact=artifacts,
            )
            with (
                mock.patch.dict(
                    os.environ,
                    {
                        "FIRMWARE_PUBLISH_TOKEN": "test-token",
                        "RUNNER_TEMP": str(root / "runner"),
                    },
                ),
                mock.patch.object(publisher, "request_json", side_effect=request_json),
                mock.patch.object(publisher, "upload_file") as upload_file,
                mock.patch.object(
                    publisher, "create_provenance", side_effect=create_provenance
                ),
            ):
                with self.assertRaises(publisher.ControlPlaneHttpError):
                    publisher.publish(args)

            self.assertEqual(len(requests), 1)
            url, payload = requests[0]
            self.assertEqual(
                url,
                "https://dashboard.researchanddesire.com/api/internal/firmware/v1/uploads",
            )
            self.assertEqual(payload["provenance"], "test.token.value")
            self.assertIn("provenance", {item["role"] for item in payload["artifacts"]})
            upload_file.assert_not_called()


class TrustedHostTests(unittest.TestCase):
    """The publisher talks only to the dashboards and their Storage hosts."""

    def test_only_the_storage_hosts_are_trusted_for_artifacts(self):
        for url in (
            "https://acjajruwevyyatztbkdf.supabase.co/storage/v1/object/public/lkbx-firmware/a.bin",
            f"{STAGING_STORAGE}/upload/sign/lkbx-firmware/a.bin?token=x",
            "https://MEUAXBJZQRSZXDVMACUG.supabase.co:443/storage/v1/object/public/a.bin",
        ):
            with self.subTest(url=url):
                self.assertEqual(
                    trusted_url(url, publisher.ARTIFACT_HOSTS, "artifact"), url
                )
        for url in (
            "http://acjajruwevyyatztbkdf.supabase.co/a.bin",
            "https://example.com/a.bin",
            "https://acjajruwevyyatztbkdf.supabase.co.example.com/a.bin",
            "https://other.supabase.co/a.bin",
            "https://user:secret@acjajruwevyyatztbkdf.supabase.co/a.bin",
            "https://acjajruwevyyatztbkdf.supabase.co@example.com/a.bin",
            "https://acjajruwevyyatztbkdf.supabase.co:8443/a.bin",
            "https://acjajruwevyyatztbkdf.supabase.co:port/a.bin",
            " https://acjajruwevyyatztbkdf.supabase.co/a.bin",
            "https://dashboard.researchanddesire.com/a.bin",
            "",
            None,
            42,
        ):
            with self.subTest(url=url), self.assertRaises(RuntimeError):
                trusted_url(url, publisher.ARTIFACT_HOSTS, "artifact")

    def test_refusals_never_repeat_the_address(self):
        url = "https://example.com/upload/sign/a.bin?token=credential"
        with self.assertRaises(RuntimeError) as refused:
            trusted_url(url, publisher.ARTIFACT_HOSTS, "signed upload URL")
        self.assertNotIn("credential", str(refused.exception))
        self.assertNotIn("example.com", str(refused.exception))

    def test_the_publish_token_goes_only_to_the_dashboards(self):
        for host in ("dashboard.researchanddesire.com", "staging.researchanddesire.com"):
            trusted_url(f"https://{host}/api", publisher.CONTROL_PLANE_HOSTS, "api")
        with mock.patch.object(publisher.urllib.request, "build_opener") as opener:
            for url in (
                "https://acjajruwevyyatztbkdf.supabase.co/api/internal/firmware/v1/uploads",
                "https://example.com/api/internal/firmware/v1/uploads",
                "http://dashboard.researchanddesire.com/api/internal/firmware/v1/uploads",
            ):
                with self.subTest(url=url), self.assertRaisesRegex(
                    RuntimeError, "trusted host"
                ):
                    publisher.request_json(url, "test-token", {})
            opener.assert_not_called()

    def test_uploads_and_reads_refuse_other_hosts_before_connecting(self):
        with mock.patch.object(publisher.urllib.request, "build_opener") as opener:
            with self.assertRaisesRegex(RuntimeError, "trusted host"):
                publisher.upload_file(
                    "https://example.com/a.bin", b"a", "application/octet-stream"
                )
            with self.assertRaisesRegex(RuntimeError, "trusted host"):
                publisher.verify_public_object("https://example.com/a.bin", "0" * 64, 1)
            opener.assert_not_called()

    def test_redirects_stay_on_the_host_list(self):
        handler = publisher.TrustedRedirects(publisher.ARTIFACT_HOSTS)
        request = urllib.request.Request(f"{STAGING_STORAGE}/public/a.bin")
        with self.assertRaisesRegex(RuntimeError, "trusted host"):
            handler.redirect_request(
                request, None, 302, "Found", {}, "https://example.com/a.bin"
            )
        followed = handler.redirect_request(
            request,
            None,
            302,
            "Found",
            {},
            "https://acjajruwevyyatztbkdf.supabase.co/storage/v1/object/public/a.bin",
        )
        self.assertEqual(
            followed.full_url,
            "https://acjajruwevyyatztbkdf.supabase.co/storage/v1/object/public/a.bin",
        )

    def test_publish_refuses_upload_addresses_off_the_list(self):
        for field, bad_url in (
            ("signedUrl", "https://example.com/upload/sign/firmware.bin?token=t"),
            ("publicUrl", "https://example.com/public/firmware.bin"),
            ("publicUrl", None),
        ):
            with self.subTest(field=field, url=bad_url), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                version_file = root / "Version.h"
                version_file.write_text('#define VERSION "1.2.3"\n', encoding="utf-8")
                artifacts = []
                for role, filename, order, installable in (
                    ("application", "firmware.bin", 1, True),
                    ("web-installer", "web-installer.bin", 2, False),
                ):
                    path = root / filename
                    path.write_bytes(filename.encode())
                    artifacts.append(
                        parse_artifact(
                            f"{role}:{path}:{order}:{str(installable).lower()}"
                        )
                    )

                def create_provenance(_args, _version, _manifest, _application, path, order):
                    path.write_text('{"provenance":"test.token.value"}\n')
                    return (
                        publisher.Artifact("provenance", path, order, False),
                        "test.token.value",
                    )

                def request_json(url, _token, payload):
                    uploads = []
                    for artifact in payload["artifacts"]:
                        upload = {
                            "filename": artifact["filename"],
                            "signedUrl": f"{STAGING_STORAGE}/upload/sign/{artifact['filename']}?token=t",
                            "publicUrl": f"{STAGING_STORAGE}/public/{artifact['filename']}",
                            "objectPath": f"releases/1.2.3/abcdef1/r8/{artifact['filename']}",
                            "sha256": artifact["sha256"],
                            "sizeBytes": artifact["sizeBytes"],
                        }
                        if artifact["filename"] == "web-installer.bin":
                            upload[field] = bad_url
                        uploads.append(upload)
                    return {
                        "objectPrefix": "releases/1.2.3/abcdef1/r8",
                        "provenance": "test.token.value",
                        "uploads": uploads,
                    }

                args = argparse.Namespace(
                    device_type="lkbx",
                    hardware_variant="r8",
                    track="staging",
                    build_sha="abcdef1",
                    version_file=version_file,
                    kind="firmware",
                    artifact=artifacts,
                )
                with (
                    mock.patch.dict(
                        os.environ,
                        {
                            "FIRMWARE_PUBLISH_TOKEN": "test-token",
                            "RUNNER_TEMP": str(root / "runner"),
                        },
                    ),
                    mock.patch.object(publisher, "request_json", side_effect=request_json),
                    mock.patch.object(publisher, "upload_file") as upload_file,
                    mock.patch.object(publisher, "verify_public_object") as verify,
                    mock.patch.object(
                        publisher, "create_provenance", side_effect=create_provenance
                    ),
                ):
                    with self.assertRaisesRegex(RuntimeError, "web-installer.bin"):
                        publisher.publish(args)
                # Nothing is uploaded or read until every address is checked.
                upload_file.assert_not_called()
                verify.assert_not_called()


class ValidationLogLinkTests(unittest.TestCase):
    def test_only_links_into_this_run_are_reported(self):
        run = "https://github.com/researchanddesire/lkbx/actions/runs/42/job/7"
        links = {
            "build": f"{run}#step:9:1",
            "unit": "https://example.com/researchanddesire/lkbx/actions/runs/42/job/7",
            "integration": "https://github.com/researchanddesire/lkbx/actions/runs/41/job/7",
        }
        args = argparse.Namespace(device_type="lkbx", build_sha="abcdef1")
        environment = {
            "GITHUB_REPOSITORY": "researchanddesire/lkbx",
            "GITHUB_RUN_ID": "42",
            "GITHUB_RUN_ATTEMPT": "1",
            "FIRMWARE_VALIDATION_LOG_LINKS": json.dumps(links),
        }
        fallback = "https://github.com/researchanddesire/lkbx/actions/runs/42/attempts/1"
        with mock.patch.dict(os.environ, environment):
            self.assertEqual(
                publisher.validation_payload("r", "build", "success", args)["workflowRunUrl"],
                links["build"],
            )
            for layer in ("unit", "integration"):
                self.assertEqual(
                    publisher.validation_payload("r", layer, "success", args)["workflowRunUrl"],
                    fallback,
                )
        for value in ("not json", "[]", ""):
            with mock.patch.dict(
                os.environ, {**environment, "FIRMWARE_VALIDATION_LOG_LINKS": value}
            ):
                self.assertEqual(
                    publisher.validation_payload("r", "build", "success", args)["workflowRunUrl"],
                    fallback,
                )


if __name__ == "__main__":
    unittest.main()

#!/usr/bin/env python3
"""Publish a verified immutable firmware candidate through the RAD control plane."""

from __future__ import annotations

import argparse
import base64
from datetime import datetime, timezone
import hashlib
import json
import os
import re
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from dataclasses import dataclass
from pathlib import Path
from typing import Any

CONTROL_PLANE = "https://dashboard.researchanddesire.com"
STAGING_UPLOAD_BASE_URL = "https://staging.researchanddesire.com"
# The only hosts the publisher talks to. The publish token goes only to the
# dashboards; artifacts are uploaded to and read back from the dashboard's own
# Storage hosts, the same list devices trust (TRUSTED_ARTIFACT_HOSTS in
# software/firmware/lib/FirmwareUpdateProtocol).
CONTROL_PLANE_HOSTS = frozenset(
    {"dashboard.researchanddesire.com", "staging.researchanddesire.com"}
)
ARTIFACT_HOSTS = frozenset(
    {"acjajruwevyyatztbkdf.supabase.co", "meuaxbjzqrszxdvmacug.supabase.co"}
)
PROJECT_REFS = {
    "main": "acjajruwevyyatztbkdf",
    "staging": "meuaxbjzqrszxdvmacug",
}
VALID_ROLES = {
    "application",
    "filesystem",
    "bootloader",
    "partitions",
    "web-installer",
}
PROVENANCE_KEYS = {
    "staging": ("rd-fw-staging-2026-08-01", "35fb9c22de8d69e3a1bb999c69f110b53b4879cd884af10b92cc137013b1c2cc"),
    "main": ("rd-fw-production-2026-08-01", "13f51408cd35f7925d9405e1b04d4e6ebdb57d2149f0eae522caaf3fc4d3aed6"),
}
HARDWARE_VARIANTS = {
    "dtt": {"default"},
    "lkbx": {"r2", "r8"},
    "ossm": {"default"},
    "radr": {"default"},
}
LKBX_IDENTITY_BRIDGE_VERSION = "1.21.19"
LKBX_IDENTITY_BRIDGE_SOURCE_DATE_EPOCH = 1788022800
LKBX_IDENTITY_BRIDGE_ARTIFACTS = {
    "firmware.bin": ("application", 1, True),
    "bootloader.bin": ("bootloader", 2, False),
    "partitions.bin": ("partitions", 3, False),
    "web-installer.bin": ("web-installer", 4, False),
}


@dataclass(frozen=True)
class Artifact:
    role: str
    path: Path
    install_order: int
    installable: bool

    @property
    def filename(self) -> str:
        return self.path.name

    @property
    def content(self) -> bytes:
        return self.path.read_bytes()

    @property
    def sha256(self) -> str:
        return hashlib.sha256(self.content).hexdigest()

    @property
    def size_bytes(self) -> int:
        return self.path.stat().st_size


class ControlPlaneHttpError(RuntimeError):
    def __init__(self, status: int, detail: str):
        self.status = status
        self.detail = detail
        super().__init__(f"control plane returned HTTP {status}: {detail}")


def parse_artifact(value: str) -> Artifact:
    try:
        role, remainder = value.split(":", 1)
        # Split metadata from the right so Windows drive letters (and colons
        # in otherwise valid filenames) remain part of the artifact path.
        path, order, installable = remainder.rsplit(":", 2)
        install_order = int(order)
    except ValueError as error:
        raise argparse.ArgumentTypeError(
            "artifact must be ROLE:PATH:ORDER:INSTALLABLE"
        ) from error
    if role not in VALID_ROLES:
        raise argparse.ArgumentTypeError(f"unsupported artifact role: {role}")
    artifact = Artifact(role, Path(path), install_order, installable.lower() == "true")
    if not artifact.path.is_file() or artifact.size_bytes == 0:
        raise argparse.ArgumentTypeError(f"artifact is missing or empty: {artifact.path}")
    return artifact


def read_version(path: Path) -> str:
    match = re.search(r'^#define VERSION "(\d+\.\d+\.\d+)"$', path.read_text(), re.M)
    if not match:
        raise ValueError(f"unable to read semantic version from {path}")
    return match.group(1)


def validate_hardware_variant(
    device_type: str,
    hardware_variant: str,
    *,
    kind: str = "firmware",
    version: str | None = None,
) -> None:
    if hardware_variant not in HARDWARE_VARIANTS[device_type]:
        if (
            device_type == "lkbx"
            and hardware_variant == "default"
            and kind == "migration"
            and version == LKBX_IDENTITY_BRIDGE_VERSION
        ):
            return
        supported = ", ".join(sorted(HARDWARE_VARIANTS[device_type]))
        raise RuntimeError(
            f"{device_type} hardware variant must be one of: {supported}; "
            "default is reserved for the LKBX 1.21.19 identity migration"
        )


def validate_upload_namespace(
    device_type: str,
    hardware_variant: str,
    build_sha: str,
    object_prefix: Any,
    kind: str = "firmware",
) -> str:
    if not isinstance(object_prefix, str) or not object_prefix.strip("/"):
        raise RuntimeError("upload response has no object prefix")
    normalized = object_prefix.strip("/")
    if device_type == "lkbx":
        parts = normalized.split("/")
        expected = [build_sha.lower()]
        if hardware_variant != "default":
            expected.append(hardware_variant)
        if kind == "migration":
            expected.append("migration")
        tail = parts[-len(expected) :]
        actual = [
            part.lower() if index == 0 else part
            for index, part in enumerate(tail)
        ]
        if len(parts) < len(expected) or actual != expected:
            raise RuntimeError(
                "LKBX upload object prefix is not scoped to the build, "
                "hardware variant, and release kind"
            )
    return object_prefix


def validate_bridge_reproducibility_report(
    args: argparse.Namespace, version: str
) -> None:
    report_path = getattr(args, "reproducibility_report", None)
    is_bridge = (
        args.device_type == "lkbx"
        and args.hardware_variant == "default"
        and args.kind == "migration"
        and version == LKBX_IDENTITY_BRIDGE_VERSION
    )
    if not is_bridge:
        if report_path is not None:
            raise RuntimeError(
                "a reproducibility report is valid only for the LKBX 1.21.19 bridge"
            )
        return
    if report_path is None:
        raise RuntimeError(
            "the LKBX 1.21.19 bridge requires a two-build reproducibility report"
        )
    try:
        report = json.loads(report_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise RuntimeError(f"unable to read reproducibility report: {error}") from error
    if (
        report.get("schemaVersion") != 1
        or report.get("candidateCommit", "").lower() != args.build_sha.lower()
        or report.get("sourceDateEpoch")
        != LKBX_IDENTITY_BRIDGE_SOURCE_DATE_EPOCH
    ):
        raise RuntimeError("bridge reproducibility report identity does not match")
    reported = report.get("artifacts")
    if not isinstance(reported, list):
        raise RuntimeError("bridge reproducibility report has no artifacts")
    by_name = {
        artifact.get("filename"): artifact
        for artifact in reported
        if isinstance(artifact, dict)
    }
    if set(by_name) != set(LKBX_IDENTITY_BRIDGE_ARTIFACTS) or len(by_name) != len(
        reported
    ):
        raise RuntimeError("bridge reproducibility report artifact set is invalid")
    published_by_name = {artifact.filename: artifact for artifact in args.artifact}
    if set(published_by_name) != set(LKBX_IDENTITY_BRIDGE_ARTIFACTS):
        raise RuntimeError("bridge publication artifact set is invalid")
    for filename, artifact in published_by_name.items():
        expected_role, expected_order, expected_installable = (
            LKBX_IDENTITY_BRIDGE_ARTIFACTS[filename]
        )
        if (
            artifact.role != expected_role
            or artifact.install_order != expected_order
            or artifact.installable != expected_installable
        ):
            raise RuntimeError(
                f"bridge publication metadata is invalid for {filename}"
            )
        metadata = by_name[filename]
        if (
            metadata.get("sha256") != artifact.sha256
            or metadata.get("sizeBytes") != artifact.size_bytes
        ):
            raise RuntimeError(
                f"bridge artifact does not match reproducibility report: {filename}"
            )


def json_bytes(value: Any) -> bytes:
    return (json.dumps(value, sort_keys=True, separators=(",", ":")) + "\n").encode()


def base64url(value: bytes) -> str:
    return base64.urlsafe_b64encode(value).rstrip(b"=").decode("ascii")


def read_der_length(value: bytes, offset: int) -> tuple[int, int]:
    length = value[offset]
    if length < 0x80:
        return length, offset + 1
    count = length & 0x7F
    if count == 0 or count > 2:
        raise RuntimeError("unsupported ECDSA DER length")
    return int.from_bytes(value[offset + 1 : offset + 1 + count], "big"), offset + 1 + count


def der_ecdsa_to_p1363(signature: bytes) -> bytes:
    if not signature or signature[0] != 0x30:
        raise RuntimeError("invalid ECDSA signature encoding")
    sequence_length, offset = read_der_length(signature, 1)
    if offset + sequence_length != len(signature):
        raise RuntimeError("invalid ECDSA signature length")
    values: list[bytes] = []
    for _ in range(2):
        if offset >= len(signature) or signature[offset] != 0x02:
            raise RuntimeError("invalid ECDSA signature integer")
        integer_length, offset = read_der_length(signature, offset + 1)
        integer = signature[offset : offset + integer_length]
        offset += integer_length
        integer = integer.lstrip(b"\x00")
        if len(integer) > 32:
            raise RuntimeError("ECDSA signature integer is too large")
        values.append(integer.rjust(32, b"\x00"))
    return b"".join(values)


def sign_provenance(track: str, claims: dict[str, Any]) -> str:
    private_key = os.environ.get("FIRMWARE_PROVENANCE_SIGNING_KEY_PEM", "").strip()
    if not private_key:
        raise RuntimeError("FIRMWARE_PROVENANCE_SIGNING_KEY_PEM is required")
    key_id, expected_fingerprint = PROVENANCE_KEYS[track]
    public_der = subprocess.run(
        ["openssl", "pkey", "-pubout", "-outform", "DER"],
        input=private_key.encode(), stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True,
    ).stdout
    if hashlib.sha256(public_der).hexdigest() != expected_fingerprint:
        raise RuntimeError("firmware provenance signing key does not match the selected track")
    header = {"alg": "ES256", "kid": key_id, "typ": "rad-fw-prov+jws"}
    signing_input = f"{base64url(json.dumps(header, sort_keys=True, separators=(',', ':')).encode())}.{base64url(json.dumps(claims, sort_keys=True, separators=(',', ':')).encode())}"
    import tempfile
    with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", prefix="rad-fw-key-", delete=True) as key_file:
        os.chmod(key_file.name, 0o600)
        key_file.write(private_key)
        key_file.flush()
        signature = subprocess.run(
            ["openssl", "dgst", "-sha256", "-sign", key_file.name],
            input=signing_input.encode(), stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True,
        ).stdout
    return f"{signing_input}.{base64url(der_ecdsa_to_p1363(signature))}"


def runtime_image_sha256(application: Artifact) -> str:
    content = application.content
    if len(content) < 56 or content[0] != 0xE9:
        raise RuntimeError("application is not an ESP app image")
    if content[23] != 1:
        return hashlib.sha256(content).hexdigest()
    expected = content[-32:]
    if hashlib.sha256(content[:-32]).digest() != expected:
        raise RuntimeError("application has an invalid appended image digest")
    return expected.hex()


def create_provenance(args: argparse.Namespace, version: str, manifest: Artifact, application: Artifact, path: Path, order: int) -> tuple[Artifact, str]:
    claims = {
        "schema": "rad.firmware.provenance.v1", "issuer": "research-and-desire",
        "track": args.track, "deviceType": args.device_type,
        "hardwareVariant": args.hardware_variant, "kind": args.kind,
        "version": version, "buildSha": args.build_sha, "manifestSha256": manifest.sha256,
        "applicationSha256": application.sha256, "runtimeImageSha256": runtime_image_sha256(application),
        "applicationSizeBytes": application.size_bytes,
        "issuedAt": datetime.now(timezone.utc).isoformat().replace("+00:00", "Z"),
    }
    token = sign_provenance(args.track, claims)
    path.write_bytes(json_bytes({"provenance": token}))
    return Artifact("provenance", path, order, False), token


def trusted_url(url: Any, hosts: frozenset[str], purpose: str) -> str:
    """Return url when it is plain https to one of hosts; raise otherwise.

    The message never repeats the address: a signed upload URL carries its own
    credential.
    """
    if not isinstance(url, str) or not url or url != url.strip():
        raise RuntimeError(f"{purpose} is not a valid address")
    try:
        parts = urllib.parse.urlsplit(url)
        port = parts.port
    except ValueError as error:
        raise RuntimeError(f"{purpose} is not a valid address") from error
    if (
        parts.scheme != "https"
        or parts.hostname not in hosts
        or parts.username is not None
        or parts.password is not None
        or port not in (None, 443)
    ):
        raise RuntimeError(f"{purpose} is not on a trusted host")
    return url


class TrustedRedirects(urllib.request.HTTPRedirectHandler):
    """Follow a redirect only to another address on the same host list."""

    def __init__(self, hosts: frozenset[str]):
        super().__init__()
        self.hosts = hosts

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        trusted_url(newurl, self.hosts, "redirect target")
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def open_trusted(
    request: urllib.request.Request | str, hosts: frozenset[str], purpose: str
):
    url = request.full_url if isinstance(request, urllib.request.Request) else request
    trusted_url(url, hosts, purpose)
    opener = urllib.request.build_opener(TrustedRedirects(hosts))
    return opener.open(request, timeout=120)


def request_json(url: str, token: str, payload: dict[str, Any]) -> dict[str, Any]:
    trusted_url(url, CONTROL_PLANE_HOSTS, "control plane URL")
    request = urllib.request.Request(
        url,
        data=json_bytes(payload),
        headers={
            "Authorization": f"Bearer {token}",
            "Content-Type": "application/json",
            "User-Agent": "rad-firmware-publisher/1",
        },
        method="POST",
    )
    try:
        with open_trusted(request, CONTROL_PLANE_HOSTS, "control plane URL") as response:
            return json.load(response)
    except urllib.error.HTTPError as error:
        detail = error.read().decode(errors="replace")
        raise ControlPlaneHttpError(error.code, detail) from error


def upload_file(url: str, content: bytes, content_type: str) -> None:
    request = urllib.request.Request(
        url,
        data=content,
        headers={"Content-Type": content_type, "x-upsert": "false"},
        method="PUT",
    )
    with open_trusted(request, ARTIFACT_HOSTS, "signed upload URL") as response:
        if response.status not in (200, 201):
            raise RuntimeError(f"signed upload returned HTTP {response.status}")


def verify_public_object(url: str, sha256: str, size_bytes: int) -> bytes:
    trusted_url(url, ARTIFACT_HOSTS, "public artifact URL")
    last_error: Exception | None = None
    for attempt in range(5):
        try:
            with open_trusted(url, ARTIFACT_HOSTS, "public artifact URL") as response:
                content = response.read()
            if len(content) != size_bytes:
                raise RuntimeError(f"size mismatch for {url}")
            if hashlib.sha256(content).hexdigest() != sha256:
                raise RuntimeError(f"SHA-256 mismatch for {url}")
            return content
        except (OSError, RuntimeError, urllib.error.URLError) as error:
            last_error = error
            time.sleep(2**attempt)
    raise RuntimeError(f"public object verification failed: {last_error}")


def validation_log_links(repository: str, run_id: str) -> dict[str, str]:
    """Return the build job's step links that point into this workflow run."""
    try:
        links = json.loads(os.environ.get("FIRMWARE_VALIDATION_LOG_LINKS") or "{}")
    except json.JSONDecodeError:
        return {}
    if not isinstance(links, dict):
        return {}
    prefix = f"https://github.com/{repository}/actions/runs/{run_id}/job/"
    return {
        layer: url
        for layer, url in links.items()
        if isinstance(url, str) and url.startswith(prefix) and url == url.strip()
    }


def validation_payload(release_id: str, layer: str, status: str, args: argparse.Namespace) -> dict[str, Any]:
    repository = os.environ.get("GITHUB_REPOSITORY", "")
    run_id = os.environ.get("GITHUB_RUN_ID", "")
    workflow_url = f"https://github.com/{repository}/actions/runs/{run_id}"
    attempt = os.environ.get("GITHUB_RUN_ATTEMPT", "")
    if attempt.isdecimal():
        workflow_url += f"/attempts/{attempt}"
    payload: dict[str, Any] = {
        "releaseId": release_id,
        "layer": layer,
        "deviceType": args.device_type,
        "repositorySha": args.build_sha,
        "status": status,
        "runner": os.environ.get("RUNNER_NAME", "github-actions"),
    }
    if repository and run_id:
        links = validation_log_links(repository, run_id)
        payload["workflowRunUrl"] = links.get(layer, workflow_url)
        if layer == "build":
            merged_pr = os.environ.get("FIRMWARE_MERGED_PR", "")
            payload["summary"] = {
                "event": os.environ.get("GITHUB_EVENT_NAME"),
                "mergedPr": int(merged_pr) if merged_pr.isdecimal() else None,
            }
    return payload


def validate_artifacts(artifacts: list[Artifact]) -> list[Artifact]:
    if len({artifact.filename for artifact in artifacts}) != len(artifacts):
        raise RuntimeError("artifact filenames must be unique")
    if len({artifact.install_order for artifact in artifacts}) != len(artifacts):
        raise RuntimeError("artifact install orders must be unique")

    applications = [
        artifact for artifact in artifacts if artifact.role == "application"
    ]
    filesystems = [
        artifact for artifact in artifacts if artifact.role == "filesystem"
    ]
    web_installers = [
        artifact for artifact in artifacts if artifact.role == "web-installer"
    ]
    if len(applications) != 1 or not applications[0].installable:
        raise RuntimeError("exactly one installable application artifact is required")
    if len(filesystems) > 1:
        raise RuntimeError("at most one filesystem artifact is allowed")
    if filesystems and not filesystems[0].installable:
        raise RuntimeError("the filesystem artifact must be installable")
    if len(web_installers) != 1 or any(
        artifact.installable for artifact in web_installers
    ):
        raise RuntimeError(
            "exactly one non-installable web-installer artifact is required"
        )

    installable = sorted(
        (artifact for artifact in artifacts if artifact.installable),
        key=lambda artifact: artifact.install_order,
    )
    if any(
        artifact.role not in {"application", "filesystem"}
        for artifact in installable
    ):
        raise RuntimeError("only application and filesystem artifacts may be installable")
    if filesystems and filesystems[0].install_order >= applications[0].install_order:
        raise RuntimeError("filesystem must be installed before application")
    return installable


def complete_release_artifacts(
    payload_artifacts: list[Artifact],
    manifest: Artifact,
    provenance: Artifact,
) -> list[Artifact]:
    """Return the artifacts the control plane must bind to the release."""
    return [*payload_artifacts, manifest, provenance]


def control_plane_urls(track: str) -> tuple[str, str]:
    """Return the release and upload hosts for a track.

    Both are fixed: the publish token is never sent to a host taken from the
    job environment. Staging artifacts are uploaded through the staging
    dashboard, which owns the staging Storage project.
    """
    upload_base_url = STAGING_UPLOAD_BASE_URL if track == "staging" else CONTROL_PLANE
    return CONTROL_PLANE, upload_base_url


def publish(args: argparse.Namespace) -> str:
    token = os.environ.get("FIRMWARE_PUBLISH_TOKEN", "").strip()
    if not token:
        raise RuntimeError("FIRMWARE_PUBLISH_TOKEN is required")
    if args.track not in PROJECT_REFS:
        raise RuntimeError("track must be main or staging")
    if not re.fullmatch(r"[0-9a-fA-F]{7,64}", args.build_sha):
        raise RuntimeError("build SHA must contain 7 to 64 hexadecimal characters")
    version = read_version(args.version_file)
    validate_hardware_variant(
        args.device_type,
        args.hardware_variant,
        kind=args.kind,
        version=version,
    )
    installable = validate_artifacts(args.artifact)
    validate_bridge_reproducibility_report(args, version)
    release_artifacts = [
        *installable,
        *(artifact for artifact in args.artifact if artifact.role == "web-installer"),
    ]

    metadata = [
        {
            "role": artifact.role,
            "filename": artifact.filename,
            "sha256": artifact.sha256,
            "sizeBytes": artifact.size_bytes,
            "installOrder": artifact.install_order,
            "installable": artifact.installable,
        }
        for artifact in sorted(args.artifact, key=lambda item: item.install_order)
    ]
    generated_dir = (
        Path(os.environ.get("RUNNER_TEMP", ".pio"))
        / "firmware-release"
        / args.hardware_variant
    )
    generated_dir.mkdir(parents=True, exist_ok=True)
    manifest_path = generated_dir / "manifest.json"
    release_path = generated_dir / "release.json"
    manifest_path.write_bytes(
        json_bytes(
            {
                "protocolVersion": 1,
                "deviceType": args.device_type,
                "hardwareVariant": args.hardware_variant,
                "track": args.track,
                "version": version,
                "buildSha": args.build_sha,
                "kind": args.kind,
                "artifacts": metadata,
            }
        )
    )
    release_path.write_bytes(
        json_bytes(
            {
                "protocolVersion": 1,
                "deviceType": args.device_type,
                "hardwareVariant": args.hardware_variant,
                "track": args.track,
                "version": version,
                "buildSha": args.build_sha,
                "kind": args.kind,
                "manifest": "manifest.json",
            }
        )
    )
    generated_order = max(item.install_order for item in args.artifact)
    manifest_artifact = Artifact("manifest", manifest_path, generated_order + 1, False)
    release_artifact = Artifact("release", release_path, generated_order + 2, False)
    application = next(item for item in installable if item.role == "application")
    provenance_artifact, provenance_token = create_provenance(
        args, version, manifest_artifact, application,
        generated_dir / "provenance.json", generated_order + 3,
    )
    generated = [manifest_artifact, release_artifact, provenance_artifact]
    release_artifacts = complete_release_artifacts(
        release_artifacts, manifest_artifact, provenance_artifact
    )
    all_artifacts = [*args.artifact, *generated]
    upload_request = {
        "track": args.track,
        "deviceType": args.device_type,
        "hardwareVariant": args.hardware_variant,
        "version": version,
        "buildSha": args.build_sha,
        "kind": args.kind,
        "storageProjectRef": PROJECT_REFS[args.track],
        "bucketId": f"{args.device_type}-firmware",
        "provenance": provenance_token,
        "artifacts": [
            {
                "role": artifact.role,
                "filename": artifact.filename,
                "sha256": artifact.sha256,
                "sizeBytes": artifact.size_bytes,
                "installOrder": artifact.install_order,
                "contentType": "application/json" if artifact.path.suffix == ".json" else "application/octet-stream",
            }
            for artifact in all_artifacts
        ],
    }
    base_url, upload_base_url = control_plane_urls(args.track)
    # Every release carries its signed provenance: devices refuse an update
    # without it, so a control plane that will not take it fails the job.
    signed = request_json(
        f"{upload_base_url}/api/internal/firmware/v1/uploads", token, upload_request
    )
    object_prefix = validate_upload_namespace(
        args.device_type,
        args.hardware_variant,
        args.build_sha,
        signed.get("objectPrefix"),
        args.kind,
    )
    by_name = {artifact.filename: artifact for artifact in all_artifacts}
    for upload in signed["uploads"]:
        filename = upload.get("filename")
        if upload.get("signedUrl"):
            trusted_url(
                upload["signedUrl"], ARTIFACT_HOSTS, f"signed upload URL for {filename}"
            )
        trusted_url(
            upload.get("publicUrl"), ARTIFACT_HOSTS, f"public URL for {filename}"
        )
    for upload in signed["uploads"]:
        artifact = by_name[upload["filename"]]
        content_type = "application/json" if artifact.path.suffix == ".json" else "application/octet-stream"
        if not upload.get("alreadyExists", False):
            signed_url = upload.get("signedUrl")
            if not signed_url:
                raise RuntimeError(
                    f"fresh upload has no signed URL: {artifact.filename}"
                )
            upload_file(signed_url, artifact.content, content_type)
        published_content = verify_public_object(
            upload["publicUrl"], upload["sha256"], upload["sizeBytes"]
        )
        if artifact.role == "provenance":
            artifact.path.write_bytes(published_content)

    uploads_by_name = {upload["filename"]: upload for upload in signed["uploads"]}
    canonical_provenance = signed.get("provenance")
    if not isinstance(canonical_provenance, str) or not canonical_provenance:
        raise RuntimeError("upload response has no canonical provenance")
    canonical_provenance_document = json.loads(provenance_artifact.content)
    if canonical_provenance_document.get("provenance") != canonical_provenance:
        raise RuntimeError(
            "canonical provenance token does not match the verified public object"
        )
    release_request = {
        "track": args.track,
        "deviceType": args.device_type,
        "hardwareVariant": args.hardware_variant,
        "version": version,
        "buildSha": args.build_sha,
        "kind": args.kind,
        "storageProjectRef": PROJECT_REFS[args.track],
        "bucketId": f"{args.device_type}-firmware",
        "objectPrefix": object_prefix,
        "provenance": canonical_provenance,
        "artifacts": [
            {
                "role": artifact.role,
                "objectPath": uploads_by_name[artifact.filename]["objectPath"],
                "publicUrl": uploads_by_name[artifact.filename]["publicUrl"],
                "sha256": uploads_by_name[artifact.filename]["sha256"],
                "sizeBytes": uploads_by_name[artifact.filename]["sizeBytes"],
                "required": artifact.installable,
                "installOrder": artifact.install_order,
            }
            for artifact in release_artifacts
        ],
    }
    published = request_json(f"{base_url}/api/internal/firmware/v1/releases", token, release_request)
    release_id = published["releaseId"]
    if published.get("lifecycle") == "failed":
        # A release published again after it broke off. The dashboard never
        # offers a failed release, whatever is reported for it afterwards.
        raise RuntimeError(
            f"release {release_id} is already marked as failed; "
            "release this code again under a new version"
        )
    try:
        for layer in ("build", "unit", "integration"):
            request_json(
                f"{base_url}/api/internal/firmware/v1/validations",
                token,
                validation_payload(release_id, layer, "success", args),
            )
    except Exception:
        request_json(
            f"{base_url}/api/internal/firmware/v1/validations",
            token,
            validation_payload(release_id, "integration", "failed", args),
        )
        raise
    output = os.environ.get("GITHUB_OUTPUT")
    if output:
        with open(output, "a", encoding="utf-8") as handle:
            handle.write(f"release_id={release_id}\n")
    return release_id


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--device-type", required=True, choices=("dtt", "lkbx", "ossm", "radr"))
    parser.add_argument(
        "--hardware-variant", required=True, choices=("default", "r2", "r8")
    )
    parser.add_argument("--track", required=True, choices=("main", "staging"))
    parser.add_argument("--build-sha", required=True)
    parser.add_argument("--version-file", required=True, type=Path)
    parser.add_argument("--kind", default="firmware", choices=("firmware", "migration"))
    parser.add_argument("--reproducibility-report", type=Path)
    parser.add_argument("--artifact", action="append", required=True, type=parse_artifact)
    args = parser.parse_args()
    try:
        release_id = publish(args)
        print(f"Published validating release {release_id}")
        return 0
    except Exception as error:
        print(f"Publication failed: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())

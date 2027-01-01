#!/usr/bin/env python3
"""Add firmware that the installer knows but the Gitee mirror lacks.

The list, upstream paths and digests come from firmware.rs, so a new card
cannot ship without its files being mirrored (#938). Existing files are only
replaced when their digest differs from the one built into the client.
"""
import argparse
import hashlib
import re
import sys
import urllib.request
from pathlib import Path

BLOB = re.compile(
    r'name:\s*"(?P<name>[\w.\-]+)",\s*sha256:\s*"(?P<sha>[0-9A-Fa-f]{64})",\s*'
    r'origin:\s*FirmwareOrigin::(?P<origin>\w+)(?:\(\s*"(?P<path>[\w./\-]+)"\s*,?\s*\))?'
)
QUALCOMM = {
    "qualcomm-firmware.txt": "LICENSES/LICENSE.QualcommAtheros_ath10k",
    "qualcomm-notice.txt": "ath12k/WCN7850/hw2.0/Notice.txt",
}


def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest().upper()


def fetch(urls: list[str]) -> bytes:
    errors = []
    for url in urls:
        try:
            request = urllib.request.Request(url, headers={"User-Agent": "curl/8"})
            with urllib.request.urlopen(request, timeout=60) as reply:
                return reply.read()
        except OSError as error:
            errors.append(f"{url}: {error}")
    sys.exit("download failed: " + "; ".join(errors))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=Path("rust/crates/nekodrop-core/src/firmware.rs"))
    parser.add_argument("--mirror", type=Path, required=True, help="checkout of the firmware-v1 branch")
    args = parser.parse_args()

    source = args.source.read_text(encoding="utf-8")
    commit = re.search(r'LINUX_FIRMWARE_COMMIT: &str = "([0-9a-f]{40})"', source).group(1)
    itlwm = re.search(r'FORBIDDEN_ITLWM_COMMIT: &str = "([0-9a-f]{40})"', source).group(1)
    blobs = [m.groupdict() for m in BLOB.finditer(source)]
    if len(blobs) < 50:
        sys.exit(f"only {len(blobs)} firmware entries found in {args.source}")

    def linux(path: str) -> list[str]:
        return [
            f"https://gitlab.com/kernel-firmware/linux-firmware/-/raw/{commit}/{path}",
            "https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/plain/"
            f"{path}?id={commit}",
        ]

    folder = args.mirror / "firmware"
    if not folder.is_dir():
        sys.exit(f"{folder} is missing; refusing to build a mirror from nothing")
    added = []
    for blob in blobs:
        name, sha = blob["name"], blob["sha"].upper()
        target = folder / name
        if target.is_file() and digest(target.read_bytes()) == sha:
            continue
        if blob["origin"] == "LinuxFirmware":
            urls = linux(blob["path"])
        elif blob["origin"] == "ForbiddenItlwm":
            urls = [f"https://raw.githubusercontent.com/retropineaple/ForbiddenItlwm/{itlwm}/itlwm/firmware/{name}"]
        else:
            # Upstream states no licence, so we do not redistribute it.
            print(f"skipped {name}: {blob['origin']}")
            continue
        data = fetch(urls)
        if digest(data) != sha:
            sys.exit(f"{name}: SHA-256 mismatch (got {digest(data)}, expected {sha})")
        target.write_bytes(data)
        added.append(name)
        print(f"added {name} ({len(data)} bytes)")

    if any((folder / name).is_file() for name in ("amss.bin", "board-2.bin")):
        for name, path in QUALCOMM.items():
            if not (args.mirror / name).is_file():
                (args.mirror / name).write_bytes(fetch(linux(path)))
        readme = args.mirror / "README.md"
        text = readme.read_text(encoding="utf-8")
        if "qualcomm-firmware.txt" not in text:
            text = text.replace("[Realtek](rtlwifi-firmware.txt)",
                                "[Realtek](rtlwifi-firmware.txt) · [Qualcomm](qualcomm-firmware.txt)（[声明](qualcomm-notice.txt)）")
            text = text.replace("Intel、MediaTek 和 Realtek：", "Intel、MediaTek、Realtek 和 Qualcomm：")
            readme.write_text(text, encoding="utf-8", newline="\n")

    files = sorted((p for p in folder.iterdir() if p.is_file()), key=lambda p: p.name)
    sums = "".join(f"{digest(p.read_bytes()).lower()}  firmware/{p.name}\n" for p in files)
    (args.mirror / "SHA256SUMS").write_text(sums, encoding="utf-8", newline="\n")
    print(f"{len(added)} added, {len(files)} files on the mirror")


if __name__ == "__main__":
    main()

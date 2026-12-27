#!/usr/bin/env python3
"""Update FetchContent externals and git submodules to their latest stable tags."""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
import time
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent

# Externals managed via dolphin_fetchcontent_declare() in Externals/<name>/CMakeLists.txt.
# Each entry maps the external directory name to a regex matching valid release tags.
FETCHCONTENT_TAG_PATTERNS: dict[str, str] = {
    "glslang": r"^\d+\.\d+\.\d+$",
    "liblzma": r"^v\d+\.\d+\.\d+$",
    "lz4": r"^v\d+\.\d+\.\d+$",
    "mGBA": r"^\d+\.\d+\.\d+$",
    "SDL": r"^release-\d+\.\d+\.\d+$",
    "zlib-ng": r"^\d+\.\d+\.\d+$",
}

# Submodules that must NOT be automatically updated (merged from keep_submodules.txt).
PINNED_SUBMODULES: dict[str, str] = {
    "Externals/Qt": "Prebuilt Windows Qt binary blob pinned for Dolphin CI",
    "Externals/FFmpeg-bin": "Prebuilt Windows FFmpeg binary blob pinned for Dolphin CI",
    "Externals/SFML/SFML": "Pinned at 3.0.2; newer commits introduce breaking API changes",
    "Externals/imgui/imgui": "Tightly coupled with Dolphin UI & ImPlot; skipped per request",
    "Externals/implot/implot": "Tightly coupled with pinned ImGui version; skipped per request",
    "Externals/tinygltf/tinygltf": "Pinned at c5641f2; newer release branch rewrote API to tiny_gltf_v3.c/.h",
    "Externals/rcheevos/rcheevos": "Pinned at 926e460; newer commits dropped rc_runtime_types.h",
    "Externals/curl/curl": "Pinned at curl-8_15_0 (cfbfb65); >= 8.16 requires mbedTLS >= 3.2.0 (bundled is 2.28.0)",
    "Externals/libusb/libusb": "Pinned at 15a7ebb; newer commits require generated version_describe.h",
}

GENERIC_TAG_RE = re.compile(r"^(?:v|release-)?\d+(?:\.\d+)+$")
GIT_REPO_RE = re.compile(r"^\s*GIT_REPOSITORY\s+(\S+)", re.MULTILINE)
GIT_TAG_RE = re.compile(r"^([ \t]*GIT_TAG[ \t]+)(\S+)", re.MULTILINE)
MAX_TAG_AGE_DAYS = 180


def version_key(tag: str) -> tuple[int, ...]:
    return tuple(int(part) for part in re.findall(r"\d+", tag))


def get_latest_tag(repo_url: str, pattern: str | re.Pattern[str]) -> str | None:
    result = subprocess.run(
        ["git", "ls-remote", "--tags", "--refs", repo_url],
        capture_output=True,
        text=True,
    )
    if result.returncode != 0:
        return None
    regex = re.compile(pattern) if isinstance(pattern, str) else pattern
    tags = []
    for line in result.stdout.splitlines():
        parts = line.split()
        if len(parts) < 2:
            continue
        tag = parts[1].removeprefix("refs/tags/")
        if regex.match(tag):
            tags.append(tag)
    if not tags:
        return None
    return max(tags, key=version_key)


def update_fetchcontent(dry_run: bool) -> list[str]:
    changes: list[str] = []
    for name, pattern in FETCHCONTENT_TAG_PATTERNS.items():
        cmake_path = REPO_ROOT / "Externals" / name / "CMakeLists.txt"
        if not cmake_path.is_file():
            print(f"[skip] {name}: {cmake_path} not found")
            continue

        content = cmake_path.read_text(encoding="utf-8")
        repo_match = GIT_REPO_RE.search(content)
        tag_match = GIT_TAG_RE.search(content)
        if not repo_match or not tag_match:
            print(f"[skip] {name}: missing GIT_REPOSITORY or GIT_TAG")
            continue

        repo_url = repo_match.group(1)
        current_tag = tag_match.group(2)
        latest_tag = get_latest_tag(repo_url, pattern)
        if not latest_tag:
            print(f"[skip] {name}: no tags matched /{pattern}/ in {repo_url}")
            continue

        if current_tag == latest_tag:
            print(f"[ok]   {name}: {current_tag}")
            continue

        msg = f"{name}: {current_tag} -> {latest_tag}"
        changes.append(msg)
        if dry_run:
            print(f"[dry]  {msg}")
        else:
            new_content = (
                content[: tag_match.start(2)]
                + latest_tag
                + content[tag_match.end(2) :]
            )
            cmake_path.write_text(new_content, encoding="utf-8")
            print(f"[upd]  {msg}")

    return changes


def get_submodules() -> list[tuple[str, str]]:
    result = subprocess.run(
        ["git", "config", "--file", ".gitmodules", "--get-regexp", r"^submodule\..*\.path$"],
        cwd=REPO_ROOT,
        capture_output=True,
        text=True,
    )
    if result.returncode != 0:
        return []

    submodules: list[tuple[str, str]] = []
    for line in result.stdout.splitlines():
        parts = line.split(maxsplit=1)
        if len(parts) != 2:
            continue
        key, path = parts
        name = key.removeprefix("submodule.").removesuffix(".path")
        url_res = subprocess.run(
            ["git", "config", "--file", ".gitmodules", "--get", f"submodule.{name}.url"],
            cwd=REPO_ROOT,
            capture_output=True,
            text=True,
        )
        url = url_res.stdout.strip()
        if url:
            submodules.append((path, url))
    return submodules


def is_tag_stale(repo_path: str, tag: str, max_age_days: int = MAX_TAG_AGE_DAYS) -> bool:
    result = subprocess.run(
        ["git", "-C", repo_path, "log", "-1", "--format=%ct", tag],
        cwd=REPO_ROOT,
        capture_output=True,
        text=True,
    )
    if result.returncode != 0 or not result.stdout.strip():
        return False
    tag_timestamp = int(result.stdout.strip())
    age_days = (time.time() - tag_timestamp) / 86400
    return age_days > max_age_days


def update_submodules(dry_run: bool) -> None:
    submodules = get_submodules()
    if not submodules:
        print("[skip] no submodules found in .gitmodules")
        return

    for path, url in submodules:
        if path in PINNED_SUBMODULES:
            print(f"[pin]  {path} ({PINNED_SUBMODULES[path]})")
            continue

        latest_tag = get_latest_tag(url, GENERIC_TAG_RE)
        if latest_tag:
            if dry_run:
                print(f"[dry]  {path}: would fetch tag {latest_tag} (or --remote if >{MAX_TAG_AGE_DAYS}d old)")
                continue
            fetch = subprocess.run(
                ["git", "-C", path, "fetch", "--depth=1", "origin", "tag", latest_tag],
                cwd=REPO_ROOT,
            )
            if fetch.returncode != 0:
                print(f"[warn] {path}: failed to fetch tag {latest_tag}")
                continue
            if is_tag_stale(path, latest_tag):
                print(f"[head] {path}: tag {latest_tag} is older than {MAX_TAG_AGE_DAYS} days, updating --remote --depth=1...")
                res = subprocess.run(
                    ["git", "submodule", "update", "--remote", "--depth=1", path],
                    cwd=REPO_ROOT,
                )
                if res.returncode != 0:
                    print(f"[warn] {path}: failed to update")
            else:
                print(f"[tag]  {path}: updating to {latest_tag}...")
                subprocess.run(
                    ["git", "-C", path, "checkout", latest_tag],
                    cwd=REPO_ROOT,
                )
        else:
            if dry_run:
                print(f"[dry]  {path}: no release tag found, would update --remote --depth=1")
                continue
            print(f"[head] {path}: no release tag found, updating --remote --depth=1...")
            res = subprocess.run(
                ["git", "submodule", "update", "--remote", "--depth=1", path],
                cwd=REPO_ROOT,
            )
            if res.returncode != 0:
                print(f"[warn] {path}: failed to update")


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Update FetchContent externals and git submodules to latest stable tags."
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Show what would change without modifying files or submodules.",
    )
    parser.add_argument(
        "--only-fetchcontent",
        action="store_true",
        help="Only update Externals/*/CMakeLists.txt GIT_TAG values.",
    )
    parser.add_argument(
        "--only-submodules",
        action="store_true",
        help="Only update git submodules.",
    )
    args = parser.parse_args()

    do_fetchcontent = not args.only_submodules
    do_submodules = not args.only_fetchcontent

    if do_fetchcontent:
        update_fetchcontent(args.dry_run)
    if do_submodules:
        update_submodules(args.dry_run)

    return 0


if __name__ == "__main__":
    sys.exit(main())

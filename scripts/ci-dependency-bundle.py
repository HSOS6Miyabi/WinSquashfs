#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Verified native dependency bundles stored on the latest published product Release."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import tempfile
from urllib.error import HTTPError
from urllib.request import Request, urlopen
import uuid
import zipfile

MANIFEST = "bundle-info/manifest.json"
META = ("bundle-info/LICENSE", "bundle-info/THIRD-PARTY.md")
LIMIT = 2 * 1024 ** 3
MANIFEST_LIMIT = 64 * 1024 ** 2
MAX_FILES = 100000
SPECS = {
    "erofs-x64": ("archivefs-erofs-", {
        "erofs": ("winsqfs-erofs.dll", "tools/mkfs.erofs.exe",
                  "tools/fsck.erofs.exe", "licenses/erofs-utils.txt",
                  "licenses/erofs-utils-commit.txt")}),
    "native-x64": ("archivefs-native-x64-v2-", {
        "native": ("winsqfs-native.dll", "winsqfs-shell.dll",
                   "tools/mksquashfs.exe", "tools/unsquashfs.exe",
                   "licenses/msys2-versions.txt"),
        "native-tests": ("pack-shell.exe",)}),
}
for arch in ("x86", "arm64"):
    SPECS["decoders-" + arch] = (
        "archivefs-native-decoders-v1-" + arch + "-", {
            "decoder-cache-" + arch: (
                "winsqfs-native.dll", "winsqfs-erofs.dll",
                "tools/archivefs-tar2sqfs.exe", "tools/gensquashfs.exe",
                "tools/rdsquashfs.exe", "tools/sqfs2tar.exe",
                "tools/sqfsdiff.exe", "tools/mkfs.erofs.exe",
                "tools/fsck.erofs.exe", "licenses/erofs-utils.txt",
                "licenses/erofs-utils-commit.txt")})
for arch in ("x64", "x86", "arm64"):
    SPECS["dwarfs-" + arch] = (
        "archivefs-dwarfs-complete-v3-" + arch + "-", {
            "dwarfs-install": (
                "bin/mkdwarfs.exe", "lib/cmake/dwarfs/dwarfs-config.cmake",
                "licenses/dwarfs.txt"),
            "vcpkg-installed": ()})

def asset_name(kind, key):
    prefix, _ = SPECS[kind]
    if (not key.startswith(prefix) or len(key) > 180 or
            not re.fullmatch(r"[a-z0-9-]+-[0-9a-f]{64}", key)):
        raise ValueError("Invalid dependency cache key")
    return "archivefs-dependency-" + key + ".zip"

def safe_name(name, kind):
    parts = name.split("/")
    if (any(not p or p in (".", "..") or p[-1] in " ." or
            any(c in p for c in '\\:<>|"*?') or
            re.fullmatch(r"(?:CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\..*)?",
                         p, re.I) for p in parts)
            or any(ord(c) < 32 for c in name)):
        raise ValueError("Unsafe bundle path: " + name)
    if name not in (*META, MANIFEST) and (
            len(parts) < 2 or parts[0] not in SPECS[kind][1]):
        raise ValueError("Unexpected bundle path: " + name)

def required_files(kind, files):
    required = set(META)
    for folder, names in SPECS[kind][1].items():
        required.update(folder + "/" + name for name in names)
        if not any(name.startswith(folder + "/") for name in files):
            raise ValueError("Missing dependency component: " + folder)
    if not required.issubset(files) or any(
            files[name]["size"] <= 0 for name in required):
        raise ValueError("Missing or empty dependency component")

def digest_file(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()

def pack(root, kind, key, output, source, commit):
    asset_name(kind, key)
    if not re.fullmatch(r"[0-9a-f]{40}", commit):
        raise ValueError("Invalid source commit")
    entries = {name: source / name.split("/")[-1] for name in META}
    for folder in SPECS[kind][1]:
        directory = root / folder
        if not directory.is_dir() or directory.is_symlink():
            raise ValueError("Missing dependency directory: " + folder)
        for file in directory.rglob("*"):
            if file.is_symlink():
                raise ValueError("Symbolic links are not dependency files")
            if file.is_file():
                entries[file.relative_to(root).as_posix()] = file
    files = {}
    seen = set()
    for name, file in sorted(entries.items()):
        safe_name(name, kind)
        if name.casefold() in seen or not file.is_file() or file.is_symlink():
            raise ValueError("Duplicate or invalid bundle file: " + name)
        seen.add(name.casefold())
        files[name] = {"size": file.stat().st_size, "sha256": digest_file(file)}
    required_files(kind, files)
    if len(files) > MAX_FILES or sum(f["size"] for f in files.values()) > LIMIT:
        raise ValueError("Dependency bundle exceeds its size limit")
    manifest = {"format": 1, "kind": kind, "key": key,
                "source_commit": commit, "files": files}
    manifest_data = json.dumps(manifest, sort_keys=True).encode("utf-8")
    if len(manifest_data) > MANIFEST_LIMIT:
        raise ValueError("Dependency manifest exceeds its size limit")
    output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(output, "w", compression=zipfile.ZIP_DEFLATED,
                         compresslevel=6) as archive:
        for name, file in sorted(entries.items()):
            archive.write(file, name)
        archive.writestr(MANIFEST, manifest_data)
    print("Packed", output.name, output.stat().st_size, "bytes")

def unpack(bundle, root, kind, key):
    asset_name(kind, key)
    root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".dependency-", dir=root) as tmp:
        stage = Path(tmp)
        with zipfile.ZipFile(bundle) as archive:
            infos = archive.infolist()
            if (len(infos) > MAX_FILES + 1 or
                    sum(info.file_size for info in infos) > LIMIT):
                raise ValueError("Dependency bundle exceeds its size limit")
            seen = set()
            for info in infos:
                name = info.filename
                safe_name(name, kind)
                mode = stat.S_IFMT(info.external_attr >> 16)
                if (info.is_dir() or mode not in (0, stat.S_IFREG) or
                        name.casefold() in seen):
                    raise ValueError("Invalid or duplicate archive entry")
                seen.add(name.casefold())
            if archive.getinfo(MANIFEST).file_size > MANIFEST_LIMIT:
                raise ValueError("Invalid dependency manifest")
            manifest = json.loads(archive.read(MANIFEST))
            if (manifest["format"], manifest["kind"], manifest["key"]) != (1, kind, key):
                raise ValueError("Dependency manifest does not match cache key")
            if not re.fullmatch(r"[0-9a-f]{40}", manifest["source_commit"]):
                raise ValueError("Invalid dependency source commit")
            files = manifest["files"]
            if set(files) != {i.filename for i in infos} - {MANIFEST}:
                raise ValueError("Bundle contents do not match manifest")
            required_files(kind, files)
            for name, meta in files.items():
                if archive.getinfo(name).file_size != meta["size"]:
                    raise ValueError("Incorrect file size: " + name)
                out = stage / name
                out.parent.mkdir(parents=True, exist_ok=True)
                with archive.open(name) as src, out.open("xb") as dst:
                    shutil.copyfileobj(src, dst)
                if digest_file(out) != meta["sha256"]:
                    raise ValueError("Incorrect file digest: " + name)
        # Do not modify existing files until the whole archive is verified.
        for folder in SPECS[kind][1]:
            target = root / folder
            if target.is_symlink() or (target.exists() and
                    (not target.is_dir() or any(target.iterdir()))):
                raise ValueError("Dependency destination is not empty: " + folder)
        for folder in SPECS[kind][1]:
            target = root / folder
            if target.exists():
                target.rmdir()
            (stage / folder).rename(target)
    print("Verified and restored", bundle.name)

def api_json(path):
    headers = {"Accept": "application/vnd.github+json",
               "User-Agent": "WinArchiveFSPro-CI",
               "X-GitHub-Api-Version": "2022-11-28"}
    token = os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN")
    if token:
        headers["Authorization"] = "Bearer " + token
    with urlopen(Request("https://api.github.com/" + path, headers=headers),
                 timeout=30) as response:
        return json.load(response)

def get_release(repo):
    if not re.fullmatch(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+", repo):
        raise ValueError("Invalid repository name")
    try:
        release = api_json("repos/" + repo + "/releases/latest")
    except HTTPError as exc:
        if exc.code == 404:
            return None
        raise
    if (release["draft"] or release["prerelease"] or
            not re.fullmatch(r"v[0-9]+\.[0-9]+\.[0-9]+", release["tag_name"])):
        raise ValueError("Dependency cache source must be the latest published product Release")
    return release

def find_asset(repo, name):
    release = get_release(repo)
    if release is None:
        return None
    page = 1
    while True:
        assets = api_json("repos/" + repo + "/releases/" + str(release["id"])
                          + "/assets?per_page=100&page=" + str(page))
        for asset in assets:
            if asset["name"] == name:
                if (asset["state"] != "uploaded" or
                        not re.fullmatch(r"sha256:[0-9a-f]{64}",
                                         asset.get("digest") or "") or
                        not 0 < asset["size"] <= LIMIT):
                    raise ValueError("Invalid dependency release asset metadata")
                return asset
        if len(assets) < 100:
            return None
        page += 1

def download(repo, name, asset, path):
    url = asset["browser_download_url"]
    prefix = "https://github.com/" + repo + "/releases/download/"
    if (not url.startswith(prefix) or not url.endswith("/" + name) or
            "/" not in url[len(prefix):]):
        raise ValueError("Unexpected dependency asset URL")
    size = 0
    digest = hashlib.sha256()
    request = Request(url + "?download=1&nonce=" + uuid.uuid4().hex,
                      headers={"User-Agent": "WinArchiveFSPro-CI"})
    with urlopen(request, timeout=90) as src, path.open("wb") as dst:
        while chunk := src.read(1024 ** 2):
            size += len(chunk)
            if size > asset["size"]:
                raise ValueError("Dependency asset is larger than its declared size")
            digest.update(chunk)
            dst.write(chunk)
    if size != asset["size"] or "sha256:" + digest.hexdigest() != asset["digest"]:
        raise ValueError("Dependency release asset SHA-256 mismatch")

def output(name, value):
    print(name + "=" + value)
    if os.environ.get("GITHUB_OUTPUT"):
        with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as f:
            f.write(name + "=" + value + "\n")

def verify(path):
    with zipfile.ZipFile(path) as archive:
        if archive.getinfo(MANIFEST).file_size > MANIFEST_LIMIT:
            raise ValueError("Invalid dependency manifest")
        manifest = json.loads(archive.read(MANIFEST))
    kind, key = manifest["kind"], manifest["key"]
    if path.name != asset_name(kind, key):
        raise ValueError("Incorrect dependency bundle filename")
    source_commit = manifest["source_commit"]
    if not re.fullmatch(r"[0-9a-f]{40}", source_commit):
        raise ValueError("Invalid dependency source commit")
    with tempfile.TemporaryDirectory() as tmp:
        unpack(path, Path(tmp), kind, key)
    return kind, key, source_commit

def validate_release_sources(repo, release, sources):
    if len(sources) != 1:
        raise ValueError("Dependency bundles must share one source commit")
    source = next(iter(sources))
    target = release.get("target_commitish", "")
    if not re.fullmatch(r"[0-9a-f]{40}", target):
        raise ValueError("Latest product Release must target a full source commit")
    comparison = api_json("repos/" + repo + "/compare/" + target + "..." + source)
    if comparison.get("status") not in ("ahead", "identical"):
        raise ValueError("Dependency bundle source predates the latest product Release")

def publish(directory, repo):
    ref = os.environ.get("GITHUB_REF", "")
    if ref != "refs/heads/main" and not ref.startswith("refs/tags/v"):
        raise ValueError("Only main-branch or release-tag validation can publish bundles")
    paths = sorted(directory.glob("archivefs-dependency-*.zip"))
    if not paths:
        print("No new dependency bundles")
        return
    verified = {path: verify(path) for path in paths}
    release = get_release(repo)
    if release is None:
        raise ValueError("A published product Release is required before dependency bundles can be published")
    validate_release_sources(repo, release, {item[2] for item in verified.values()})
    def gh(*args):
        subprocess.run(["gh", *args, "--repo", repo], check=True)
    tag = release["tag_name"]
    for path, (kind, key, _) in verified.items():
        asset = find_asset(repo, path.name)
        if asset is None:
            gh("release", "upload", tag, str(path))
            asset = find_asset(repo, path.name)
            if (asset is None or asset["size"] != path.stat().st_size or
                    asset["digest"] != "sha256:" + digest_file(path)):
                raise ValueError("Published dependency bundle failed verification")
        else:
            print("Keeping existing dependency bundle:", path.name)
        with tempfile.TemporaryDirectory() as tmp:
            restored = Path(tmp) / path.name
            download(repo, path.name, asset, restored)
            unpack(restored, Path(tmp) / "restored", kind, key)
        print("Published dependency bundle verified by download and restoration:", path.name)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("restore", "prepare", "publish"))
    parser.add_argument("kind", nargs="?", choices=SPECS)
    parser.add_argument("key", nargs="?")
    parser.add_argument("--root", type=Path, default=Path("artifacts"))
    args = parser.parse_args()
    repo = os.environ["GITHUB_REPOSITORY"]
    if args.command == "publish":
        publish(args.root / "dependency-bundles", repo)
        return
    if args.kind is None or args.key is None:
        parser.error("restore and prepare require kind and key")
    name = asset_name(args.kind, args.key)
    if args.command == "restore":
        try:
            asset = find_asset(repo, name)
            hit = False
            if asset:
                with tempfile.TemporaryDirectory() as tmp:
                    path = Path(tmp) / name
                    download(repo, name, asset, path)
                    unpack(path, args.root, args.kind, args.key)
                hit = True
            output("hit", str(hit).lower())
        except (OSError, ValueError, KeyError, TypeError, RuntimeError, zipfile.BadZipFile) as exc:
            print("Latest product Release cache unavailable:", exc)
            output("hit", "false")
    else:
        try:
            asset = find_asset(repo, name)
        except (OSError, ValueError, KeyError, TypeError) as exc:
            print("Latest product Release lookup unavailable:", exc)
            asset = None
        force = os.environ.get("ARCHIVEFS_FORCE_DEPENDENCY_BUNDLE", "").lower() == "true"
        if asset and not force:
            print("Latest product Release already contains", name)
            output("bundle", "")
        else:
            path = args.root / "dependency-bundles" / name
            pack(args.root, args.kind, args.key, path, Path.cwd(), os.environ["GITHUB_SHA"])
            output("bundle", path.resolve().as_posix())

if __name__ == "__main__":
    main()

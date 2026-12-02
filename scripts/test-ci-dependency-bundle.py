#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

spec = importlib.util.spec_from_file_location(
    "bundle", Path(__file__).with_name("ci-dependency-bundle.py"))
bundle = importlib.util.module_from_spec(spec)
spec.loader.exec_module(bundle)

class BundleTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.source = self.root / "source"
        self.source.mkdir()
        for name in ("LICENSE", "THIRD-PARTY.md"):
            (self.source / name).write_text("License test", encoding="utf-8")

    def make(self, kind="erofs-x64"):
        prefix, directories = bundle.SPECS[kind]
        key = prefix + "a" * 64
        root = self.root / ("input-" + kind)
        for folder, names in directories.items():
            if not names:
                marker = root / folder / ".bundle-test"
                marker.parent.mkdir(parents=True, exist_ok=True)
                marker.write_bytes(folder.encode())
            for name in names:
                path = root / folder / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes((folder + "/" + name).encode())
        path = self.root / bundle.asset_name(kind, key)
        bundle.pack(root, kind, key, path, self.source, "b" * 40)
        return kind, key, root, path

    def rewrite(self, original, change):
        path = self.root / "modified.zip"
        with zipfile.ZipFile(original) as src, zipfile.ZipFile(path, "w") as dst:
            for name in src.namelist():
                dst.writestr(name, change(name, src.read(name)))
        return path

    def test_roundtrip_all_architectures(self):
        for kind in bundle.SPECS:
            with self.subTest(kind=kind):
                kind, key, src, path = self.make(kind)
                dest = self.root / ("output-" + kind)
                bundle.unpack(path, dest, kind, key)
                actual = {f.relative_to(dest).as_posix(): f.read_bytes()
                          for f in dest.rglob("*") if f.is_file()}
                expected = {f.relative_to(src).as_posix(): f.read_bytes()
                            for f in src.rglob("*") if f.is_file()}
                self.assertEqual(expected, actual)
                bundle.verify(path)

    def test_wrong_key(self):
        kind, key, _, path = self.make()
        dest = self.root / "output"
        with self.assertRaises(ValueError):
            bundle.unpack(path, dest, kind, key[:-1] + "b")
        self.assertFalse((dest / "erofs").exists())

    def test_file_digest_mismatch(self):
        kind, key, _, path = self.make()
        changed = self.rewrite(path, lambda name, data:
                               b"x" * len(data) if name.endswith(".dll") else data)
        with self.assertRaisesRegex(ValueError, "digest"):
            bundle.unpack(changed, self.root / "output", kind, key)

    def test_traversal_and_case_collision(self):
        kind, key, _, path = self.make()
        for unsafe in ("../outside", "erofs/../../outside",
                       "erofs/C:\\outside", "erofs/WINSQFS-EROFS.DLL"):
            with self.subTest(unsafe=unsafe):
                changed = self.rewrite(path, lambda _, data: data)
                with zipfile.ZipFile(changed, "a") as archive:
                    archive.writestr(unsafe, b"x")
                with self.assertRaises(ValueError):
                    bundle.unpack(changed, self.root / "output", kind, key)
                self.assertFalse((self.root / "outside").exists())

    def test_large_manifest_is_bounded_but_allows_realistic_dependency_sets(self):
        kind, key, _, path = self.make()
        def padded(name, data):
            if name != bundle.MANIFEST:
                return data
            manifest = json.loads(data)
            manifest["padding"] = "x" * (2 * 1024 ** 2)
            return json.dumps(manifest, sort_keys=True).encode("utf-8")
        changed = self.rewrite(path, padded)
        bundle.unpack(changed, self.root / "large-manifest", kind, key)
        with patch.object(bundle, "MANIFEST_LIMIT", 1024):
            with self.assertRaisesRegex(ValueError, "manifest"):
                bundle.unpack(changed, self.root / "too-large-manifest", kind, key)

    def test_existing_destination_is_preserved(self):
        kind, key, _, path = self.make()
        dest = self.root / "output"
        (dest / "erofs").mkdir(parents=True)
        original = dest / "erofs" / "keep"
        original.write_bytes(b"original")
        with self.assertRaisesRegex(ValueError, "not empty"):
            bundle.unpack(path, dest, kind, key)
        self.assertEqual(b"original", original.read_bytes())

    def test_release_asset_hash_is_checked(self):
        data = b"dependency data"
        name = "cache.zip"
        repo = "owner/repo"
        asset = {"browser_download_url": "https://github.com/owner/repo/releases/download/" +
                 "v1.2.3/" + name, "size": len(data),
                 "digest": "sha256:" + hashlib.sha256(data).hexdigest()}
        target = self.root / name
        with patch.object(bundle, "urlopen", return_value=io.BytesIO(data)):
            bundle.download(repo, name, asset, target)
        self.assertEqual(data, target.read_bytes())
        with patch.object(bundle, "urlopen", return_value=io.BytesIO(b"x" * len(data))):
            with self.assertRaisesRegex(ValueError, "SHA-256"):
                bundle.download(repo, name, asset, target)

    def test_release_metadata(self):
        name = "cache.zip"
        release = {"tag_name": "v1.2.3", "id": 123,
                   "draft": False, "prerelease": False}
        asset = {"name": name, "state": "uploaded", "size": 10,
                 "digest": "sha256:" + "a" * 64}
        with patch.object(bundle, "api_json", side_effect=[release, [asset]]):
            self.assertEqual(asset, bundle.find_asset("owner/repo", name))
        with patch.object(bundle, "api_json", side_effect=[release, []]):
            self.assertIsNone(bundle.find_asset("owner/repo", name))
        asset["digest"] = None
        with patch.object(bundle, "api_json", side_effect=[release, [asset]]):
            with self.assertRaises(ValueError):
                bundle.find_asset("owner/repo", name)
        prerelease = {"tag_name": "v1.2.4-rc1", "id": 124,
                      "draft": False, "prerelease": True}
        with patch.object(bundle, "api_json", return_value=prerelease):
            with self.assertRaisesRegex(ValueError, "latest published product Release"):
                bundle.get_release("owner/repo")

    def test_release_target_must_precede_dependency_source(self):
        target = "c" * 40
        source = "d" * 40
        release = {"target_commitish": target}
        with patch.object(bundle, "api_json", return_value={"status": "ahead"}) as api:
            bundle.validate_release_sources("owner/repo", release, {source})
            api.assert_called_once_with(
                "repos/owner/repo/compare/" + target + "..." + source)
        with patch.object(bundle, "api_json", return_value={"status": "identical"}):
            bundle.validate_release_sources("owner/repo",
                                            {"target_commitish": source},
                                            {source})
        with patch.object(bundle, "api_json", return_value={"status": "behind"}):
            with self.assertRaisesRegex(ValueError, "predates"):
                bundle.validate_release_sources("owner/repo", release, {source})
        with self.assertRaisesRegex(ValueError, "one source commit"):
            bundle.validate_release_sources("owner/repo", release,
                                            {source, "e" * 40})
        with self.assertRaisesRegex(ValueError, "full source commit"):
            bundle.validate_release_sources("owner/repo",
                                            {"target_commitish": "main"},
                                            {source})

    def test_publish_requires_published_product_release(self):
        _, _, _, _ = self.make()
        with patch.dict(os.environ, {"GITHUB_REF": "refs/heads/main"}), \
                patch.object(bundle, "get_release", return_value=None):
            with self.assertRaisesRegex(ValueError, "published product Release"):
                bundle.publish(self.root, "owner/repo")

    def test_publish_downloads_and_restores_asset(self):
        _, _, _, path = self.make()
        data = path.read_bytes()
        repo = "owner/repo"
        asset = {"browser_download_url": "https://github.com/" + repo +
                 "/releases/download/v1.2.3/" + path.name,
                 "size": len(data), "digest": "sha256:" + hashlib.sha256(data).hexdigest()}
        with patch.dict(os.environ, {"GITHUB_REF": "refs/heads/main"}), \
                patch.object(bundle, "get_release", return_value={"id": 123, "tag_name": "v1.2.3",
                                                                  "draft": False, "prerelease": False}), \
                patch.object(bundle, "find_asset", side_effect=[None, asset]), \
                patch.object(bundle, "validate_release_sources") as validate, \
                patch.object(bundle.subprocess, "run") as gh, \
                patch.object(bundle, "urlopen", return_value=io.BytesIO(data)):
            bundle.publish(self.root, repo)
            validate.assert_called_once()
            gh.assert_called_once_with(["gh", "release", "upload", "v1.2.3",
                                        str(path), "--repo", repo], check=True)
        with patch.dict(os.environ, {"GITHUB_REF": "refs/heads/feature"}):
            with self.assertRaisesRegex(ValueError, "main-branch"):
                bundle.publish(self.root, repo)

if __name__ == "__main__":
    unittest.main()

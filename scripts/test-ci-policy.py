#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Validate CI scheduling and persistent-cache invariants."""
from pathlib import Path

def read(path):
    return Path(path).read_text(encoding="utf-8")

def require(text, needle, message):
    if needle not in text:
        raise SystemExit(message)

native = read(".github/workflows/windows-native.yml")
architectures = read(".github/workflows/windows-architectures.yml")
unc = read(".github/workflows/unc-filter-hosted.yml")
bundle = read("scripts/ci-dependency-bundle.py")
release = read("scripts/release.sh")
seed = read(".github/workflows/seed-dependency-cache.yml")

require(
    native,
    "native-windows-core-${{ github.head_ref || github.ref_name }}-${{ needs.mode.outputs.full == 'true' && format('full-{0}', github.run_id) || 'quick' }}",
    "windows-core must share quick validation by source branch while isolating full validation",
)
require(
    native,
    "'publication' || format('run-{0}', github.run_id)",
    "only formal publications may share a workflow-level concurrency group",
)
require(
    native,
    "cancel-in-progress: ${{ startsWith(github.ref, 'refs/tags/v') || (github.ref == 'refs/heads/main'",
    "a newer formal publication must cancel the older publication",
)
require(
    native,
    "cancel-in-progress: ${{ needs.mode.outputs.full != 'true' }}",
    "only quick windows-core validation may cancel an older run",
)
require(
    native,
    "needs.release.result == 'success' || needs.release.result == 'skipped'",
    "dependency bundles must wait for product publication when a release is requested",
)
require(
    native,
    "unc-kernel-live, release]",
    "dependency publication must depend on the release job",
)
require(
    native,
    "if: ${{ always() && needs.publish-dependency-bundles.result == 'success' && needs.erofs-native.result == 'success' }}",
    "published dependency verification must survive a deliberately skipped release job and require its EROFS producer",
)
require(
    native,
    "cache_key: ${{ steps.erofs.outputs.cache-primary-key }}",
    "EROFS producer must export its Linux-computed cache key",
)
require(
    native,
    "EROFS_KEY: ${{ needs.erofs-native.outputs.cache_key }}",
    "Windows cache verification must use the EROFS producer key instead of recomputing it",
)
require(
    native,
    "!(github.ref == 'refs/heads/main' &&",
    "release-candidate must exclude formal main-branch publication",
)
require(
    architectures,
    "group: native-architecture-${{ github.ref }}-${{ github.run_id }}",
    "architecture validation runs must be isolated by workflow run",
)
require(
    architectures,
    "cancel-in-progress: false",
    "architecture validation must not cancel another full or release run",
)
require(
    unc,
    "group: unc-filter-hosted-${{ github.ref }}-${{ github.run_id }}",
    "hosted UNC validation runs must be isolated by workflow run",
)
require(
    unc,
    "cancel-in-progress: false",
    "hosted UNC validation must not cancel another full or release run",
)
require(
    bundle,
    'api_json("repos/" + repo + "/releases/latest")',
    "persistent dependency bundles must restore from the latest product Release",
)
if "ci-dependencies-v1" in bundle:
    raise SystemExit("legacy dependency prerelease cache policy returned")
require(
    native,
    "Reject stale main publication before scheduling expensive jobs",
    "main publication must reject stale source before expensive jobs",
)
require(
    native,
    "main_commit=\"$(git ls-remote origin refs/heads/main",
    "mode must compare publication source with the current remote main head",
)
require(
    release,
    "git ls-remote origin refs/heads/main",
    "main-branch publication must verify the current remote head",
)
require(
    release,
    "Main branch advanced after this publication run started",
    "stale main-branch publication must fail before modifying a Release",
)
if "mkdwarfs.exe --version" in native or "mkdwarfs.exe --version" in seed:
    raise SystemExit("DwarFS cache verification must not use the unsupported --version option")
require(
    native,
    "mkdwarfs.exe --help",
    "native cache verification must execute restored mkdwarfs with a supported option",
)
require(
    seed,
    "mkdwarfs.exe --help",
    "seed cache verification must execute restored mkdwarfs with a supported option",
)
require(
    seed,
    "if info.file_size > 64 * 1024 ** 2:",
    "seed dependency validation must accept bounded multi-megabyte manifests",
)

print("PASS CI scheduling, publication ordering, source freshness and latest-Release cache policy")

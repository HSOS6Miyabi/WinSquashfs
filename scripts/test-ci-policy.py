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

require(
    native,
    "group: native-build-${{ github.ref }}-${{",
    "native workflow must separate quick, full and release validation lanes",
)
require(
    native,
    "&& 'release' || (((github.event_name == 'push' && contains(github.event.head_commit.message, '[full-ci]')) || (github.event_name == 'workflow_dispatch' && inputs.full_validation)) && 'full' || 'quick')",
    "native workflow must distinguish formal publication, development full validation and quick validation",
)
require(
    native,
    "cancel-in-progress: ${{ !(startsWith(github.ref, 'refs/tags/v')",
    "development lanes must be replaceable while formal publication remains non-cancelling",
)

require(
    native,
    "native-windows-core-${{ github.ref }}-${{ needs.mode.outputs.full == 'true' && format('full-{0}', github.run_id) || 'quick' }}",
    "windows-core must isolate full validation from quick validation",
)
require(
    native,
    "cancel-in-progress: ${{ needs.mode.outputs.full != 'true' }}",
    "windows-core must keep quick validation replaceable inside the workflow",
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
    release,
    "git ls-remote origin refs/heads/main",
    "main-branch publication must verify the current remote head",
)
require(
    release,
    "Main branch advanced after this publication run started",
    "stale main-branch publication must fail before modifying a Release",
)

print("PASS CI scheduling, publication ordering, source freshness and latest-Release cache policy")

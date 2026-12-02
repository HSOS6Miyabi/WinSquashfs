#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail

repo_root="$(cd "$(dirname "$0")/.." && pwd)"
root="$(mktemp -d)"
trap 'rm -rf "$root"' EXIT
mkdir -p "$root/scripts" "$root/bin" "$root/output"

cp "$repo_root/scripts/release.sh" "$root/scripts/release.sh"
cat > "$root/scripts/package-release.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
mkdir -p "$2"
for arch in x64 x86 arm64; do
  printf '%s setup\n' "$arch" > "$2/WinArchiveFSPro-Setup-$arch.exe"
  printf '%s portable\n' "$arch" > "$2/WinArchiveFSPro-portable-$arch.zip"
done
(
  cd "$2"
  sha256sum WinArchiveFSPro-Setup-x64.exe WinArchiveFSPro-portable-x64.zip \
    WinArchiveFSPro-Setup-x86.exe WinArchiveFSPro-portable-x86.zip \
    WinArchiveFSPro-Setup-arm64.exe WinArchiveFSPro-portable-arm64.zip > SHA256SUMS.txt
)
EOF
chmod +x "$root/scripts/package-release.sh"

cat > "$root/Directory.Build.props" <<'EOF'
<Project>
  <PropertyGroup>
    <Version>0.2.3</Version>
  </PropertyGroup>
</Project>
EOF
printf '# test release\n' > "$root/RELEASE_NOTES.md"

cat > "$root/bin/git" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
case "$1 $2" in
  "rev-parse HEAD") printf '%s\n' '1111111111111111111111111111111111111111' ;;
  "ls-remote origin") printf '%s\trefs/heads/main\n' "${MOCK_MAIN_TARGET:-1111111111111111111111111111111111111111}" ;;
  "ls-remote --tags") exit 0 ;;
  *) echo "Unexpected git invocation: $*" >&2; exit 2 ;;
esac
EOF
chmod +x "$root/bin/git"

cat > "$root/bin/gh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
printf '%s\n' "$*" >> "$MOCK_GH_LOG"
if [[ "$1" == api && "$2" == --paginate ]]; then
  if [[ "${MOCK_PUBLISHED:-0}" == 1 ]]; then
    printf '123\tfalse\t%s\t%s\n' "${MOCK_PRERELEASE:-false}" "${MOCK_TARGET:-1111111111111111111111111111111111111111}"
  fi
  exit 0
fi
if [[ "$1" == release && "$2" == create ]]; then
  exit 0
fi
if [[ "$1" == release && "$2" == upload ]]; then
  exit 0
fi
if [[ "$1" == release && "$2" == view && "$*" == *"--json databaseId"* ]]; then
  printf '123\n'
  exit 0
fi
if [[ "$1" == api && "$2" == repos/*/releases/123/assets ]]; then
  python3 - <<'PY'
import hashlib,json,os
names=[
  "WinArchiveFSPro-Setup-x64.exe","WinArchiveFSPro-portable-x64.zip",
  "WinArchiveFSPro-Setup-x86.exe","WinArchiveFSPro-portable-x86.zip",
  "WinArchiveFSPro-Setup-arm64.exe","WinArchiveFSPro-portable-arm64.zip",
  "SHA256SUMS.txt",
]
assets=[]
for name in names:
    path=os.path.join("release",name)
    if os.environ.get("MOCK_PUBLISHED")=="1":
        data=name.encode()
    else:
        data=open(path,"rb").read()
    assets.append({"name":name,"state":"uploaded","size":len(data),
                   "digest":"sha256:"+hashlib.sha256(data).hexdigest()})
if os.environ.get("MOCK_CACHE_ASSET")=="1":
    cache_names=[
      "archivefs-dependency-archivefs-erofs-"+"a"*64+".zip",
      "archivefs-dependency-archivefs-native-x64-v2-"+"b"*64+".zip",
      "archivefs-dependency-archivefs-native-decoders-v1-x86-windows-2025-"+"c"*64+".zip",
      "archivefs-dependency-archivefs-native-decoders-v1-arm64-windows-11-arm-"+"d"*64+".zip",
      "archivefs-dependency-archivefs-dwarfs-complete-v3-x64-"+"e"*64+".zip",
      "archivefs-dependency-archivefs-dwarfs-complete-v3-x86-"+"f"*64+".zip",
      "archivefs-dependency-archivefs-dwarfs-complete-v3-arm64-"+"0"*64+".zip",
    ]
    for name in cache_names:
        assets.append({"name":name,"state":"uploaded","size":1,
                       "digest":"sha256:"+"0"*64})
if os.environ.get("MOCK_INVALID_CACHE_ASSET")=="1":
    assets.append({"name":"archivefs-dependency-archivefs-unknown-"+"a"*64+".zip",
                   "state":"uploaded","size":1,"digest":"sha256:"+"0"*64})
if os.environ.get("MOCK_UNEXPECTED_ASSET")=="1":
    assets.append({"name":"unexpected.bin","state":"uploaded",
                   "size":1,"digest":"sha256:"+"0"*64})
print(json.dumps(assets))
PY
  exit 0
fi
if [[ "$1" == release && "$2" == edit ]]; then
  exit 0
fi
if [[ "$1" == release && "$2" == view ]]; then
  printf '{"tagName":"v0.2.3","isDraft":false,"isPrerelease":false,"url":"test","assets":[]}\n'
  exit 0
fi
echo "Unexpected gh invocation: $*" >&2
exit 2
EOF
chmod +x "$root/bin/gh"

run_case(){
  local cache="$1"
  local invalid_cache="$2"
  local unexpected="$3"
  local published="${4:-0}"
  local prerelease="${5:-false}"
  local target="${6:-1111111111111111111111111111111111111111}"
  local main_target="${7:-1111111111111111111111111111111111111111}"
  rm -rf "$root/release"
  : > "$root/gh.log"
  (
    cd "$root"
    PATH="$root/bin:$PATH" \
    GITHUB_REF=refs/heads/main \
    GITHUB_REPOSITORY=owner/repo \
    PUBLISH_FROM_MAIN=true \
    MOCK_GH_LOG="$root/gh.log" \
    MOCK_CACHE_ASSET="$cache" \
    MOCK_INVALID_CACHE_ASSET="$invalid_cache" \
    MOCK_UNEXPECTED_ASSET="$unexpected" \
    MOCK_PUBLISHED="$published" \
    MOCK_PRERELEASE="$prerelease" \
    MOCK_TARGET="$target" \
    MOCK_MAIN_TARGET="$main_target" \
    bash scripts/release.sh
  )
}

run_case 0 0 0
grep -q 'release upload v0.2.3' "$root/gh.log"
grep -q 'release edit v0.2.3' "$root/gh.log"

run_case 1 0 0
grep -q 'release edit v0.2.3' "$root/gh.log"

if run_case 0 1 0; then
  echo "Product release accepted an unknown dependency cache kind" >&2
  exit 1
fi

if run_case 0 0 1; then
  echo "Product release accepted an unrelated asset" >&2
  exit 1
fi
if grep -q 'release edit v0.2.3' "$root/gh.log"; then
  echo "Release was published after the asset-set validation failed" >&2
  exit 1
fi

run_case 1 0 0 1 false
if grep -q 'release upload v0.2.3' "$root/gh.log" || grep -q 'release edit v0.2.3' "$root/gh.log"; then
  echo "Already-published valid release was modified" >&2
  exit 1
fi

if run_case 0 0 1 1 false; then
  echo "Already-published release accepted an unrelated asset" >&2
  exit 1
fi
if run_case 0 0 0 1 true; then
  echo "Product release accepted prerelease state" >&2
  exit 1
fi
if run_case 0 0 0 1 false 2222222222222222222222222222222222222222; then
  echo "Product release accepted a different target commit" >&2
  exit 1
fi
if run_case 0 0 0 0 false 1111111111111111111111111111111111111111 2222222222222222222222222222222222222222; then
  echo "Product release accepted a stale main-branch run" >&2
  exit 1
fi
if grep -Eq 'release (create|upload|edit) v0.2.3' "$root/gh.log"; then
  echo "Stale main-branch run modified the Release" >&2
  exit 1
fi

echo "PASS product release requires the current main commit, seven user assets, accepts all seven known dependency cache kinds and rejects unknown or unrelated files"

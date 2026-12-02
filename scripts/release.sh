#!/usr/bin/env bash
set -euo pipefail

version="$(python3 -c 'import xml.etree.ElementTree as E; print(E.parse("Directory.Build.props").findtext("./PropertyGroup/Version"))')"
[[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
tag="v$version"
commit="$(git rev-parse HEAD)"
if [[ "$GITHUB_REF" != "refs/tags/$tag" ]]; then
  [[ "$GITHUB_REF" == "refs/heads/main" && "${PUBLISH_FROM_MAIN:-false}" == true ]] || {
    echo "Release requires the matching version tag or an explicit main-branch publication"
    exit 1
  }
fi

tag_refs="$(git ls-remote --tags origin "refs/tags/$tag" "refs/tags/$tag^{}")"
if [[ -n "$tag_refs" ]]; then
  tag_commit="$(printf '%s\n' "$tag_refs" | tail -1 | cut -f1)"
  [[ "$tag_commit" == "$commit" ]] || { echo "Existing tag targets a different commit"; exit 1; }
fi

assets_to_publish=()
for arch in x64 x86 arm64; do
  assets_to_publish+=("WinArchiveFSPro-Setup-$arch.exe" "WinArchiveFSPro-portable-$arch.zip")
done
assets_to_publish+=("SHA256SUMS.txt")

verify_asset_names(){
  local json="$1"
  local actual_count actual allowed expected
  actual_count="$(jq 'length' <<< "$json")"
  [[ "$actual_count" -eq "${#assets_to_publish[@]}" ]] || {
    echo "Product release contains $actual_count assets; expected ${#assets_to_publish[@]}" >&2
    jq -r '.[].name' <<< "$json" >&2
    return 1
  }
  while IFS= read -r actual; do
    allowed=false
    for expected in "${assets_to_publish[@]}"; do
      if [[ "$actual" == "$expected" ]]; then allowed=true; break; fi
    done
    [[ "$allowed" == true ]] || {
      echo "Unexpected product release asset: $actual" >&2
      return 1
    }
  done < <(jq -r '.[].name' <<< "$json")
}

release_info="$(gh api --paginate "repos/$GITHUB_REPOSITORY/releases?per_page=100" --jq ".[] | select(.tag_name == \"$tag\") | [.id, .draft, .prerelease, .target_commitish] | @tsv")"
if [[ -n "$release_info" ]]; then
  IFS=upload_paths=()
for name in "${assets_to_publish[@]}"; do upload_paths+=("release/$name"); done

if [[ -z "$release_info" ]]; then
  gh release create "$tag" --repo "$GITHUB_REPOSITORY" --target "$commit" --draft \
    --title "WinArchiveFSPro $tag" --notes-file RELEASE_NOTES.md
fi
gh release upload "$tag" --repo "$GITHUB_REPOSITORY" --clobber \
  "${upload_paths[@]}"
release_id="$(gh release view "$tag" --repo "$GITHUB_REPOSITORY" --json databaseId --jq .databaseId)"
assets="$(gh api "repos/$GITHUB_REPOSITORY/releases/$release_id/assets")"
for name in "${assets_to_publish[@]}"; do
  size="$(stat -c %s "release/$name")"
  digest="sha256:$(sha256sum "release/$name" | cut -d' ' -f1)"
  jq -e --arg name "$name" --arg digest "$digest" --argjson size "$size" \
    'any(.[]; .name == $name and .state == "uploaded" and .size == $size and ((.digest // "") == "" or .digest == $digest))' \
    <<< "$assets" >/dev/null
done
verify_asset_names "$assets"
gh release edit "$tag" --repo "$GITHUB_REPOSITORY" --draft=false --latest
gh release view "$tag" --repo "$GITHUB_REPOSITORY" --json isDraft,isPrerelease,tagName,url,assets --jq '{tagName,isDraft,isPrerelease,url,assets:[.assets[].name]}'
\t' read -r release_id draft prerelease target <<< "$release_info"
  [[ "$target" == "$commit" ]] || { echo "Existing release targets a different commit"; exit 1; }
  if [[ "$draft" == false ]]; then
    [[ "$prerelease" == false ]] || { echo "Existing product release is marked as a prerelease"; exit 1; }
    assets="$(gh api "repos/$GITHUB_REPOSITORY/releases/$release_id/assets")"
    verify_asset_names "$assets"
    echo "$tag is already published and its asset set is valid."
    exit 0
  fi
fi

bash scripts/package-release.sh output release "$version"
upload_paths=()
for name in "${assets_to_publish[@]}"; do upload_paths+=("release/$name"); done

if [[ -z "$release_info" ]]; then
  gh release create "$tag" --repo "$GITHUB_REPOSITORY" --target "$commit" --draft \
    --title "WinArchiveFSPro $tag" --notes-file RELEASE_NOTES.md
fi
gh release upload "$tag" --repo "$GITHUB_REPOSITORY" --clobber \
  "${upload_paths[@]}"
release_id="$(gh release view "$tag" --repo "$GITHUB_REPOSITORY" --json databaseId --jq .databaseId)"
assets="$(gh api "repos/$GITHUB_REPOSITORY/releases/$release_id/assets")"
for name in "${assets_to_publish[@]}"; do
  size="$(stat -c %s "release/$name")"
  digest="sha256:$(sha256sum "release/$name" | cut -d' ' -f1)"
  jq -e --arg name "$name" --arg digest "$digest" --argjson size "$size" \
    'any(.[]; .name == $name and .state == "uploaded" and .size == $size and ((.digest // "") == "" or .digest == $digest))' \
    <<< "$assets" >/dev/null
done
actual_count="$(jq 'length' <<< "$assets")"
[[ "$actual_count" -eq "${#assets_to_publish[@]}" ]] || {
  echo "Product release contains $actual_count assets; expected ${#assets_to_publish[@]}" >&2
  jq -r '.[].name' <<< "$assets" >&2
  exit 1
}
while IFS= read -r actual; do
  allowed=false
  for expected in "${assets_to_publish[@]}"; do
    if [[ "$actual" == "$expected" ]]; then allowed=true; break; fi
  done
  [[ "$allowed" == true ]] || {
    echo "Unexpected product release asset: $actual" >&2
    exit 1
  }
done < <(jq -r '.[].name' <<< "$assets")
gh release edit "$tag" --repo "$GITHUB_REPOSITORY" --draft=false --latest
gh release view "$tag" --repo "$GITHUB_REPOSITORY" --json isDraft,isPrerelease,tagName,url,assets --jq '{tagName,isDraft,isPrerelease,url,assets:[.assets[].name]}'

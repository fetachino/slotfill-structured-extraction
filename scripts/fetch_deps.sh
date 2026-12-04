#!/usr/bin/env bash
# Pre-download build dependencies into deps_cache/ with pinned hashes.
# Use this when CMake's internal downloader cannot reach the network, then:
#   cmake -B build -DDEPS_CACHE_DIR=deps_cache ...
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p deps_cache
cd deps_cache

fetch() {
  local url="$1" out="$2" want="$3"
  if [ -f "$out" ]; then
    got=$(sha256sum "$out" | cut -d' ' -f1)
    if [ "$got" = "$want" ]; then echo "cached: $out"; return; fi
    echo "hash mismatch for cached $out; re-downloading"
  fi
  curl -L --fail -o "$out" "$url"
  got=$(sha256sum "$out" | cut -d' ' -f1)
  if [ "$got" != "$want" ]; then echo "error: $out hash mismatch" >&2; exit 1; fi
}

fetch https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz \
  json.tar.xz d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d
fetch https://github.com/yhirose/cpp-httplib/archive/refs/tags/v0.15.3.zip \
  httplib.zip ead4fe8f6c9cba406c82dc55e3ed49174b43b643e3418a43311d00739637fbf4
fetch https://github.com/doctest/doctest/archive/refs/tags/v2.4.11.zip \
  doctest.zip 6745e17682d6e2be1ea31ec8bf1814a3d7cb17d61d120e5f2ee5a075926634ad
echo "deps ready in deps_cache/"

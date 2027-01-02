#!/bin/bash
# Fetches SPIRV-Cross (Apache-2.0), which writes the shaders' texts, into third_party/SPIRV-Cross, which git ignores. SPIRV_CROSS=/path/or/url: from somewhere else.
set -eu; cd "$(dirname "$0")/../third_party"
commit=57e4efcc84112abcd426dc5ec248b5339bee04f2
[ "$(git -C SPIRV-Cross rev-parse HEAD 2>/dev/null)" = $commit ] && exit
rm -rf SPIRV-Cross; git init -q SPIRV-Cross
git -C SPIRV-Cross fetch -q --depth=1 "${SPIRV_CROSS:-https://github.com/KhronosGroup/SPIRV-Cross.git}" $commit
git -C SPIRV-Cross -c advice.detachedHead=false checkout -q FETCH_HEAD; echo "third_party/SPIRV-Cross: $commit"

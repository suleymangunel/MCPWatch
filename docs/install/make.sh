#!/bin/sh
# Fills docs/install/ from a firmware build: the bootloader, the partition table and the app, named
# with the version from PROJECT_VER (CMakeLists.txt), and manifest.json for ESP Web Tools with the
# offsets from build/flash_args. Used by the release workflow; locally after `idf.py build` to try
# the page:  sh docs/install/make.sh && (cd docs && python3 -m http.server 8000)
# The files it writes are not kept in git.
set -e
cd "$(dirname "$0")/../.."
v=$(sed -n 's/^set(PROJECT_VER "\(.*\)")$/\1/p' CMakeLists.txt)
[ -n "$v" ] || { echo "make.sh: PROJECT_VER not found in CMakeLists.txt" >&2; exit 1; }
[ -f build/flash_args ] || { echo "make.sh: build the firmware first (idf.py build)" >&2; exit 1; }
d=docs/install
rm -f "$d"/*.bin
parts=""
for f in bootloader/bootloader.bin partition_table/partition-table.bin mcpwatch.bin; do
    off=$(awk -v f="$f" '$2 == f { print $1 }' build/flash_args)
    [ -n "$off" ] || { echo "make.sh: $f not in build/flash_args" >&2; exit 1; }
    name=$(basename "$f" .bin)-$v.bin
    cp "build/$f" "$d/$name"
    parts="$parts${parts:+,
}        { \"path\": \"$name\", \"offset\": $((off)) }"
done
cat > "$d/manifest.json" <<EOF
{
  "name": "MCPWatch",
  "version": "$v",
  "new_install_prompt_erase": true,
  "builds": [
    {
      "chipFamily": "ESP32-S3",
      "parts": [
$parts
      ]
    }
  ]
}
EOF
echo "docs/install: MCPWatch $v"

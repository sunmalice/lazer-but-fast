#!/usr/bin/env bash
# Package the patched osu.Framework with the matching upstream Linux x86_64 client.
set -euo pipefail

if [[ $# != 3 && ! ( $# == 4 && $4 == --diagnostics ) ]]; then
    echo "Usage: $0 UPSTREAM.AppImage FRAMEWORK_RELEASE_DIR OUTPUT.AppImage [--diagnostics]" >&2
    exit 2
fi

base=$1
release=$2
output=$3
if [[ -e "$output" || -L "$output" ]]; then
    echo "Refusing to overwrite $output" >&2
    exit 1
fi

# This offset, launcher and dependency set belong to the 2026.1223.1-lazer-fast release.
expected=e02ce0a013b391ab727ed4720a52bca1aa3545267a37aac1bd583553f758698b
offset=944632
if [[ "$(sha256sum < "$base" | cut -d' ' -f1)" != "$expected" ]]; then
    echo 'Expected the original 2026.1223.1-lazer-fast Linux x86_64 AppImage.' >&2
    exit 1
fi

tmp=$(mktemp -d -- "$(dirname -- "$output")/.package-XXXXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
root="$tmp/AppDir"
unsquashfs -no-progress -o "$offset" -d "$root" "$base"

for suffix in dll pdb xml; do
    install -m 644 "$release/osu.Framework.$suffix" "$root/usr/bin/osu.Framework.$suffix"
done

# Supply a per-launch default. Explicit values from the caller take precedence.
sed -i '/^export OSU_EXTERNAL_UPDATE_PROVIDER=1$/a export OSU_SDLGPU_PRESENT_MODE="${OSU_SDLGPU_PRESENT_MODE:-immediate}"' "$root/AppRun"
grep -q '^export OSU_SDLGPU_PRESENT_MODE=' "$root/AppRun"
if [[ ${4:-} == --diagnostics ]]; then
    sed -i '/^export OSU_EXTERNAL_UPDATE_PROVIDER=1$/a export OSU_FRAME_TIMINGS="${OSU_FRAME_TIMINGS:-1}"' "$root/AppRun"
    grep -q '^export OSU_FRAME_TIMINGS=' "$root/AppRun"
    sed -i 's/^Name=.*/Name=lazer-but-fast (Immediate, diagnostics)/' "$root/lazer-but-fast.desktop"
else
    sed -i 's/^Name=.*/Name=lazer-but-fast (Immediate)/' "$root/lazer-but-fast.desktop"
fi

head -c "$offset" "$base" > "$tmp/build.AppImage"
mksquashfs "$root" "$tmp/payload" -noappend -no-progress -all-root -no-xattrs -comp zstd -Xcompression-level 6 -b 131072
cat "$tmp/payload" >> "$tmp/build.AppImage"
chmod 755 "$tmp/build.AppImage"
"$tmp/build.AppImage" --appimage-offset | grep -Fxq "$offset"
cmp "$release/osu.Framework.dll" <(unsquashfs -cat -o "$offset" "$tmp/build.AppImage" usr/bin/osu.Framework.dll)
mv -- "$tmp/build.AppImage" "$output"
sha256sum -- "$output"

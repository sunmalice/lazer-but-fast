#!/usr/bin/env bash
# Package the patched osu.Framework with the matching upstream Linux x86_64 client.
set -euo pipefail

if [[ $# != 5 && ! ( $# == 6 && $6 == --diagnostics ) ]]; then
    echo "Usage: $0 UPSTREAM.AppImage FRAMEWORK_RELEASE_DIR GAME_RELEASE_DIR AUDIO_DIR OUTPUT.AppImage [--diagnostics]" >&2
    exit 2
fi

base=$1
release=$2
game=$3
audio=$4
output=$5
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
    install -m 644 "$game/osu.Game.$suffix" "$root/usr/bin/osu.Game.$suffix"
done

bin="$root/usr/bin"
# Optional offline calibration data stays in the local package. Never ship this in a public release.
if [[ -n ${LAZER_AUDIO_PROFILE:-} ]]; then
    install -m 644 -- "$LAZER_AUDIO_PROFILE" "$bin/beatmap-audio.tsv"
fi
ruleset_dir=$(realpath "$game/../../../..")
for rule in Osu Catch Taiko Mania; do
    project="osu.Game.Rulesets.$rule"
    for suffix in dll pdb xml; do
        install -m 644 "$ruleset_dir/$project/bin/Release/net10.0/$project.$suffix" "$bin/"
    done
done
# The managed interop assemblies supply declarations for the pinned game and rulesets.
# Remove all three native engines and use only SDL for output and FFmpeg for decoding.
rm -- "$bin/libbass.so" "$bin/libbass_fx.so" "$bin/libbassmix.so"
sed -i '/native\/libbass.*\.so": {$/,+2d' "$bin/lazer.deps.json"
install -m 755 "$audio/liblazeraudio.so" "$audio/libSoundTouch.so.2" "$bin/"
ln -s libSDL3.so "$bin/libSDL3.so.0"
install -Dm644 "$audio/COPYING.LGPLv2.1" "$root/usr/share/licenses/lazer-audio/COPYING.LGPLv2.1"
install -Dm644 "$(dirname "$0")/../audio/README.md" "$root/usr/share/licenses/lazer-audio/README.md"

# Supply a per-launch default. Explicit values from the caller take precedence.
sed -i '/^export OSU_EXTERNAL_UPDATE_PROVIDER=1$/a export OSU_SDLGPU_PRESENT_MODE="${OSU_SDLGPU_PRESENT_MODE:-immediate}"' "$root/AppRun"
grep -q '^export OSU_SDLGPU_PRESENT_MODE=' "$root/AppRun"
if [[ ${6:-} == --diagnostics ]]; then
    sed -i '/^export OSU_EXTERNAL_UPDATE_PROVIDER=1$/a export OSU_FRAME_TIMINGS="${OSU_FRAME_TIMINGS:-1}"' "$root/AppRun"
    grep -q '^export OSU_FRAME_TIMINGS=' "$root/AppRun"
    sed -i 's/^Name=.*/Name=lazer-but-fast (Immediate, SDL audio, diagnostics)/' "$root/lazer-but-fast.desktop"
else
    sed -i 's/^Name=.*/Name=lazer-but-fast (Immediate, SDL audio)/' "$root/lazer-but-fast.desktop"
fi

head -c "$offset" "$base" > "$tmp/build.AppImage"
mksquashfs "$root" "$tmp/payload" -noappend -no-progress -all-root -no-xattrs -comp zstd -Xcompression-level 6 -b 131072
cat "$tmp/payload" >> "$tmp/build.AppImage"
chmod 755 "$tmp/build.AppImage"
"$tmp/build.AppImage" --appimage-offset | grep -Fxq "$offset"
cmp "$release/osu.Framework.dll" <(unsquashfs -cat -o "$offset" "$tmp/build.AppImage" usr/bin/osu.Framework.dll)
cmp "$game/osu.Game.dll" <(unsquashfs -cat -o "$offset" "$tmp/build.AppImage" usr/bin/osu.Game.dll)
cmp "$audio/liblazeraudio.so" <(unsquashfs -cat -o "$offset" "$tmp/build.AppImage" usr/bin/liblazeraudio.so)
for rule in Osu Catch Taiko Mania; do
    project="osu.Game.Rulesets.$rule"
    cmp "$bin/$project.dll" <(unsquashfs -cat -o "$offset" "$tmp/build.AppImage" "usr/bin/$project.dll")
done
mv -- "$tmp/build.AppImage" "$output"
sha256sum -- "$output"

#!/usr/bin/env bash
# Run in a scratch directory with patched fw/ and game/ checkouts.
set -euo pipefail
base=$1
expected=e02ce0a013b391ab727ed4720a52bca1aa3545267a37aac1bd583553f758698b
[[ $(sha256sum < "$base" | cut -d' ' -f1) == "$expected" ]] || { echo "Unexpected upstream AppImage" >&2; exit 1; }
project=game/osu.Game/osu.Game.csproj
grep -q '<PackageReference Include="ppy.osu.Framework"' "$project"
grep -q '<PackageReference Include="ppy.osu.Game.Resources"' "$project"
test -f fw/osu.Framework/osu.Framework.csproj
unsquashfs -no-progress -o 944632 -d base "$base" usr/bin/osu.Game.Resources.dll usr/bin/libSDL3.so
sed -i 's|<PackageReference Include="ppy.osu.Framework".*|<ProjectReference Include="../../fw/osu.Framework/osu.Framework.csproj" />\r|;s|<PackageReference Include="ppy.osu.Game.Resources".*|<Reference Include="osu.Game.Resources" HintPath="../../base/usr/bin/osu.Game.Resources.dll" />\r|' "$project"

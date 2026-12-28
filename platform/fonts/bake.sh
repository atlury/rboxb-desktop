#!/bin/bash
# Developer-only ASCII atlas regeneration from the two local OFL faces.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd -P)
source "$here/../packages.sh"
[[ $# == 2 ]] || fail_build 'Usage: bake.sh NOTO_SANS.ttf NOTO_SANS_MONO.ttf'
[[ $(sha_file "$1") == fb53504de62e767a54695416123d68d67f71c9b69722175184ad56e7dd13547b ]] || fail_build "Wrong sans face $1"
[[ $(sha_file "$2") == 3c874b97ce11dc54de004c81df02c8f0974033ed1b113377130cbdd71d478f11 ]] || fail_build "Wrong mono face $2"
select_compiler
umask 077
pkg=$(mktemp -d "$here/.bake.XXXXXXXX")
trap 'trap "" HUP INT TERM; rm -rf -- "$pkg"' EXIT
trap 'exit 1' HUP INT TERM
cp "$here/bake.blood" "$pkg/"
cat >"$pkg/package.blood" <<'PACKAGE'
Package { name:"atlas",entry:"atlas.main",caps:[.Env,.Stdio],
    ffi:Ffi { symbols:["FT_Init_FreeType","FT_Done_FreeType","FT_New_Face","FT_Done_Face",
        "FT_Set_Pixel_Sizes","FT_Set_Var_Design_Coordinates","FT_Load_Char","memmove"] } }
PACKAGE
blood_in "$pkg" build --release --emit ir -o ir
# Standalone static FreeType build with external codecs disabled.
ft=${RBD_FREETYPE_A:-$(pkg-config --variable=libdir freetype2)/libfreetype.a}
[[ -f $ft ]] || fail_build 'Set RBD_FREETYPE_A to a standalone static FreeType archive'
bounded 120 clang -O2 -Wno-override-module "$pkg"/ir/*.ll "$ft" -lm -lpthread -ldl -o "$pkg/bake"
bounded 30 "$pkg/bake" "$1" "$2" >"$pkg/ui.rba"
chmod 644 "$pkg/ui.rba"
mv -f "$pkg/ui.rba" "$here/ui.rba"

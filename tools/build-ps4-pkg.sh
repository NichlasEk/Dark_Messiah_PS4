#!/usr/bin/env bash
set -euo pipefail

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
recomp_dir="$(cd -- "$script_dir/.." && pwd)"

export OO_PS4_TOOLCHAIN="${OO_PS4_TOOLCHAIN:-/opt/openorbis/OpenOrbis/PS4Toolchain}"
export DOTNET_BUNDLE_EXTRACT_BASE_DIR="$recomp_dir/build-ps4/.dotnet_extract"
mkdir -p "$DOTNET_BUNDLE_EXTRACT_BASE_DIR"
CREATE_FSELF="$OO_PS4_TOOLCHAIN/bin/linux/create-fself"
PKGTOOL="$OO_PS4_TOOLCHAIN/bin/linux/PkgTool.Core"
CREATE_GP4="$OO_PS4_TOOLCHAIN/bin/linux/create-gp4"
SAMPLE_DIR="$OO_PS4_TOOLCHAIN/samples/graphics"

TITLE="Dark Messiah (Recomp)"
VERSION="01.00"
TITLE_ID="DMMM00001"
CONTENT_ID="IV0000-${TITLE_ID}_00-DARKMESSIAHRECOM"

ELF="$recomp_dir/build-ps4/dark_messiah_recomp.elf"
EBOOT="$recomp_dir/build-ps4/eboot.bin"
if [[ ! -f "$ELF" ]]; then
    echo "ERROR: $ELF not found. Build build-ps4 first." >&2
    exit 1
fi

"$CREATE_FSELF" -in="$ELF" -out="$recomp_dir/build-ps4/dark_messiah_recomp.oelf" --eboot="$EBOOT" --paid 0x3800000000000011
ls -lh "$EBOOT"

STAGE="$recomp_dir/build-ps4/pkg"
rm -rf "$STAGE"
mkdir -p "$STAGE/sce_sys/about" "$STAGE/sce_module"

cp "$EBOOT" "$STAGE/eboot.bin"
cp "$SAMPLE_DIR/sce_module/libc.prx" "$STAGE/sce_module/libc.prx"
cp "$SAMPLE_DIR/sce_module/libSceFios2.prx" "$STAGE/sce_module/libSceFios2.prx"
cp "$SAMPLE_DIR/sce_sys/about/right.sprx" "$STAGE/sce_sys/about/right.sprx"

GP4_FILES="eboot.bin sce_sys/about/right.sprx sce_sys/param.sfo sce_sys/icon0.png sce_module/libc.prx sce_module/libSceFios2.prx"
if [[ -f "$recomp_dir/assets/icon0.png" ]]; then
    cp "$recomp_dir/assets/icon0.png" "$STAGE/sce_sys/icon0.png"
else
    cp "$SAMPLE_DIR/sce_sys/icon0.png" "$STAGE/sce_sys/icon0.png"
fi
if [[ -f "$recomp_dir/assets/pic1.png" ]]; then
    cp "$recomp_dir/assets/pic1.png" "$STAGE/sce_sys/pic1.png"
    GP4_FILES="$GP4_FILES sce_sys/pic1.png"
fi

SFO="$STAGE/sce_sys/param.sfo"
"$PKGTOOL" sfo_new "$SFO"
"$PKGTOOL" sfo_setentry "$SFO" APP_TYPE --type Integer --maxsize 4 --value 1
"$PKGTOOL" sfo_setentry "$SFO" APP_VER --type Utf8 --maxsize 8 --value "$VERSION"
"$PKGTOOL" sfo_setentry "$SFO" ATTRIBUTE --type Integer --maxsize 4 --value 0
"$PKGTOOL" sfo_setentry "$SFO" CATEGORY --type Utf8 --maxsize 4 --value "gd"
"$PKGTOOL" sfo_setentry "$SFO" CONTENT_ID --type Utf8 --maxsize 48 --value "$CONTENT_ID"
"$PKGTOOL" sfo_setentry "$SFO" DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
"$PKGTOOL" sfo_setentry "$SFO" SYSTEM_VER --type Integer --maxsize 4 --value 0
"$PKGTOOL" sfo_setentry "$SFO" TITLE --type Utf8 --maxsize 128 --value "$TITLE"
"$PKGTOOL" sfo_setentry "$SFO" TITLE_ID --type Utf8 --maxsize 12 --value "$TITLE_ID"
"$PKGTOOL" sfo_setentry "$SFO" VERSION --type Utf8 --maxsize 8 --value "$VERSION"

(
    cd "$STAGE"
    "$CREATE_GP4" -out pkg.gp4 --content-id="$CONTENT_ID" \
        --files "$GP4_FILES"
    "$PKGTOOL" pkg_build pkg.gp4 .
    "$PKGTOOL" pkg_validate "${CONTENT_ID}.pkg"
)

ls -lh "$STAGE/${CONTENT_ID}.pkg"
sha256sum "$STAGE/${CONTENT_ID}.pkg"

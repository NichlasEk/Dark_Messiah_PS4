#!/usr/bin/env bash
set -euo pipefail

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
recomp_dir="$(cd -- "$script_dir/.." && pwd)"

PS4_IP="${PS4_IP:-192.168.32.242}"
PS4_FTP="ftp://${PS4_IP}:2121"
PKG="$recomp_dir/build-ps4/pkg/IV0000-DMMM00001_00-DARKMESSIAHRECOM.pkg"
PAK="$recomp_dir/data/dm-spirv-ps4.pak"
GCN_PAK="$recomp_dir/data/dm-gcn.pak"
GAME_DIR="$recomp_dir/data/Dark Messiah Might and Magic Single Player"
RECON_DIR="$recomp_dir/data/dll_analysis/reconstructed"

echo "[deploy] Testing GoldHEN FTP at $PS4_FTP ..."
curl -sf --connect-timeout 5 "$PS4_FTP/" >/dev/null || {
    echo "ERROR: Cannot reach PS4 GoldHEN FTP at $PS4_FTP (override with PS4_IP=...)" >&2
    exit 1
}

if [[ -f "$PKG" ]]; then
    echo "[deploy] Uploading fPKG -> /data/pkg/ ..."
    curl --ftp-create-dirs -T "$PKG" "$PS4_FTP/data/pkg/$(basename "$PKG")"
fi

if [[ -f "$PAK" ]]; then
    echo "[deploy] Uploading $(basename "$PAK") -> /data/darkmessiah/dm-spirv-atlas1.pak ..."
    curl --ftp-create-dirs -T "$PAK" "$PS4_FTP/data/darkmessiah/dm-spirv-atlas1.pak"
fi

if [[ -f "$GCN_PAK" ]]; then
    echo "[deploy] Uploading $(basename "$GCN_PAK") -> /data/darkmessiah/dm-gcn-atlas1.pak ..."
    curl --ftp-create-dirs -T "$GCN_PAK" "$PS4_FTP/data/darkmessiah/dm-gcn-atlas1.pak"
fi

if [[ "${1:-}" == "--sync-game" ]]; then
    echo "[deploy] Uploading reconstructed DLLs -> /data/darkmessiah/reconstructed/ ..."
    for dll in "$RECON_DIR"/*.dll; do
        [[ -f "$dll" ]] || continue
        echo "  -> /data/darkmessiah/reconstructed/$(basename "$dll")"
        curl -sf --ftp-create-dirs -T "$dll" "$PS4_FTP/data/darkmessiah/reconstructed/$(basename "$dll")"
    done
    echo "[deploy] Syncing Dark Messiah Steam data -> /data/darkmessiah/ ..."
    (
        cd "$GAME_DIR"
        find . -type f | sort | while IFS= read -r rel; do
            rel="${rel#./}"
            enc="${rel// /%20}"
            echo "  -> /data/darkmessiah/$rel"
            curl -sf --ftp-create-dirs -T "$rel" "$PS4_FTP/data/darkmessiah/$enc"
        done
    )
else
    echo "[deploy] Tip: run './tools/deploy-ps4.sh --sync-game' to also upload your Steam game files to /data/darkmessiah/"
fi

echo "[deploy] Done! Install /data/pkg/$(basename "$PKG") via GoldHEN Package Installer and launch!"

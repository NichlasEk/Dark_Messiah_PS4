# UI Flow 1 — physical test pending, 2026-12-08

Repo: `/run/media/nichlas/Liteon500MB/Dark_Messiah_PS4`, branch `main`.

User requests cursor hidden in video/scenes, gamma calibration only until first
save, and manual gamma access via Options. Implemented shared cursor visibility
state (ShowCursor counter, SetCursor handle/NULL, active Bink lifetimes, FPS
mode), connected to PS4 Vulkan/software presentation and Wayland.

Gamma root cause: RegCreateKeyExA always reported NEW_KEY, causing the original
engine reader to overwrite saved defaults. It now reports EXISTING_KEY in our
flat logical-key store; missing values still take the original default path.
No gamma/Options panel code or user settings were patched.

Tests pass: actual registry block + extracted engine reader in fresh/restarted
processes, subsequent gamma saves, nested cursor/video behavior; isolated native
starts show fresh gamma panel present and saved panel absent. Real movie run
hides cursor and releases video count on close. Main menu cursor is visible;
l00 scene cursor is hidden even ignoring FPS-mode suppression. Scene run exits
normally. Native evidence is not physical proof. Linux and PS4 builds pass.

## Exact delivered package

FTP: `/data/pkg/DarkMessiah-UI-Flow1-20261208.pkg` on `192.168.32.242:2121`.
Local: `build-ps4/ui-flow/package/IV0000-DMMM00001_00-DARKMESSIAHRECOM.pkg`
SHA256: `23912f31b65426a668c83b92a3610594d9305532fae1aa37ddbcb7b18aa3044e`
167378944 bytes, 29 package checks, full FTP readback verified.
Artifacts/scripts/logs are under `build-ps4/ui-flow/` (ignored).

## Next step

User installs UI Flow 1 and verifies no pointer over movies/scenes, pointer
returns in menus, startup skips already-saved gamma, and Options still permits
gamma adjustment. The console already has mm_gamma_already_set=1; do not delete
it to force a first-run test without user request. No live config/save changes.

Accepted rollback: `/data/pkg/DarkMessiah-Load-Fast2-20261208.pkg`, SHA256
`e059574b7a9f0b8f8a9961e20ba2d9bcafe7dd6aca60d71fb21451a79f42ad6a`.
Loading is accepted as fast enough; no further performance work is pending.

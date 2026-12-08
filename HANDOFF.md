# Load Fast 2 — ready for physical test, 2026-12-08

Repo: `/run/media/nichlas/Liteon500MB/Dark_Messiah_PS4`, branch `main`.

The FLS correction is implemented and tested. Direct handlers for kernel32
TLS/FLS/error imports and a fingerprinted materialsystem CRT getter shortcut
avoid repeated dispatch when thread data already exists. Current IAT targets
are validated on each access; unknown targets and missing state use original
initialization. No TLS/FLS values are cached.

Native ABBA mean map-start -> lightmaps: 9.355 -> 8.703 s (7.0% shorter than
Load Fast 1), CPU 9.302 -> 8.667 s; all four exits zero and identical read work.
98304 exact CPU comparisons, thread isolation and boundary/fallback tests pass.
Linux/PS4 builds and 29 package checks pass. A separate debugger run confirms
actual FLS guard acceptance and nonzero fast return. Native tests do not prove
physical speedup or measure final scene visibility.

## Exact delivered candidate

FTP: `192.168.32.242:2121/data/pkg/DarkMessiah-Load-Fast2-20261208.pkg`
Local: `build-ps4/load-fast2-fls/package/IV0000-DMMM00001_00-DARKMESSIAHRECOM.pkg`
SHA256: `e059574b7a9f0b8f8a9961e20ba2d9bcafe7dd6aca60d71fb21451a79f42ad6a`
167378944 bytes; full FTP readback verified. Diagnostics enabled.
Evidence: `build-ps4/load-fast2-fls/` contains differential/build/package logs,
`comparison.json`, `summary.json`, adoption debugger evidence and `delivery.json`.
Superseded TLS-only experiment remains local under `build-ps4/load-fast2/`;
it was never uploaded. Preserve older exact packages as rollback.

## Next step

User installs the delivered package and repeats the same physical load.
When they say the scene is visible, collect `/data/darkmessiah/dm_ps4.log` over
FTP before any app restart (startup overwrites it). Compare map-start ->
lightmaps with Load Fast 1, check same read work and CPU-clock validity, and
keep user-visible completion separate from marker timing.

Accepted Load Fast 1 baseline: `build-ps4/load-fast1/physical/user-faster.log`,
27.079 s elapsed / 20.471 s process CPU in first map-start -> lightmaps interval;
user confirmed clearly faster than Profile 2 (32.627 s).
Rollback: `/data/pkg/DarkMessiah-Load-Fast1-20261207.pkg`, SHA256
`6f041ad147cd0f3142c4c44669b4dcda6c441012de700318478db3b7323009f3`.

After physical evaluation, the next separate experiment is bounded archive
caching/read-ahead; existing VPK stdio buffers are already 64 KB. Measure read
patterns before changing them. Do not mix an unmeasured I/O change into this
candidate or replace the exact physically accepted artifacts with rebuilds.

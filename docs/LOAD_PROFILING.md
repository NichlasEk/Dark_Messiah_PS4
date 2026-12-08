# Loading diagnostics

Install `DarkMessiah-Load-Fast2-20261208.pkg` from `/data/pkg` on the PS4.
Upload and full FTP readback are verified. On 2026-12-08 the user accepted
physical loading as fast enough; the instructions below are for future profiling.
This CPU optimization candidate retains the working Profile 2 diagnostics.
Repeat the same loading action as the baseline; the Profile 2 package remains
available for comparison. The physically accepted Load Fast 1 package is the
rollback for Load Fast 2.
It contains the matched Render Test 2 shaders and enables diagnostics by default.
First start to the menu and verify `[load-sample]` / `[load-total]` records
are present over FTP. Profile 1 used stderr and produced no diagnostic records
on the physical PS4; Profile 2 uses the established direct PS4 writer.
Then perform the slow load normally. Once the scene is visible,
wait about ten seconds and collect `/data/darkmessiah/dm_ps4.log` over FTP.
**Collect before restarting the app:** startup overwrites this log.
The original Render Test 2 package remains the visual rollback.

## Building and reading

- Diagnostic build: `cmake -S . -B build-ps4 -DDM_LOAD_PROFILE_DEFAULT=ON`, then
  build and package normally (or use `DM_PKG_STAGE` for a separate artifact).
- Normal default: `-DDM_LOAD_PROFILE_DEFAULT=OFF`. `DM_LOAD_PROFILE=1` enables
  diagnostics on Linux; `DM_LOAD_PROFILE=0` overrides the build default.
- Summary: `python3 tools/analyze-load-profile.py <downloaded-log>`.
- Accounting regression: `python3 tests/test_load_profile.py`.

`[load-sample]` provides monotonic microseconds since diagnostic initialization,
process CPU microseconds since process start, CPU-clock validity and Present count.
Use differences between snapshots for intervals. Process CPU sums every thread
and may exceed elapsed time. The reporter emits a snapshot every two seconds,
even while rendering stops. CPU validity/missing counters must be checked on PS4.

Markers include DLL loading/attachment, LauncherMain, first Present, Spawn Server,
material loading begin/end, the engine's Game started message, renderer init and
lightmap upload announcement. `first-present-after-map-marker` can be a loading
screen: it is deliberately not labelled as loading completion. Engine messages
also are not proof that the final scene is visible. User observation supplies
that boundary.

`[load-total]` counters are cumulative, with calls, wall and thread-CPU microseconds,
bytes, unavailable CPU-clock samples and longest completed call:

| Kind | Coverage |
| --- | --- |
| path | Case-insensitive host path resolution |
| open | Host file opens in Win32 and Steam/VPK bridges |
| read-lock | Win32 ReadFile's shared-lock acquisition |
| steam-lock | Shared Steam bridge lock acquisition, including non-read operations |
| read | Win32 disk-backed fread, excluding its explicit seek |
| vpk-read | VPK index/archive fread calls |
| loose-read | Steam bridge loose-file fread calls |
| seek | Explicit Win32 file-pointer and Steam/VPK fseek calls |
| memory-copy | Win32 memory-backed ReadFile work |
| steam-open | Logical Steam file open, including VPK lookup and nested path/open work |
| dll | Whole PE loading, including direct I/O, allocation, copy and relocation |

Counters sum across threads and some scopes nest. **Do not add all wall times
or subtract their sum from elapsed time.** Read wall minus thread CPU includes
scheduling and stdio waiting, not exclusively physical-disk latency. Byte counts
are bytes returned by stdio, potentially from its buffer/OS cache, not raw device
traffic. In-flight operations enter the totals only when complete; snapshots
read atomic counters without stopping worker threads.

This is scoped game-file instrumentation, not a kernel-wide I/O tracer. Bink,
audio and shader-cache reads are not all covered by the read counters. Linux's
warm filesystem cache does not model PS4 storage. The diagnostic clocks/counters
also introduce overhead; this package is for attribution, not an FPS comparison.

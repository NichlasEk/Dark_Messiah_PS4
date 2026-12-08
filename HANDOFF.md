# Intro Gap Fix 2 — accepted, performance work complete

Repo `/run/media/nichlas/Liteon500MB/Dark_Messiah_PS4`, branch `main`.

**2026-12-08 — Intro Gap Fix 2 accepted by the user.** The user considers the
result sufficient and requested commit/push. Performance work stops here.
The delivered package remains unchanged (SHA256
`fb3167fd31025119c535caa42e11883c8e72c9463a3191f4081c630eadb415c2`).
Acceptance is qualitative; no new Fix 2 physical timing or helper-adoption log
was retrieved. The measured 17.492 s interval belongs to Fix 1.

Delivered: `/data/pkg/DarkMessiah-Intro-Gap-Fix2-20261208.pkg`, 167378944 bytes.
Preserved rollback: `/data/pkg/DarkMessiah-Intro-Gap-Fix1-20261208.pkg`, SHA256
`f6c649c2d569fa3dcb91ed95598332fc3f39b3d345fc09f7abc98a11e4d5c207`.
Load Fast 2 and UI Flow 1 also remain preserved. No live cfg/save edits.

Included work: movie/init/COM/texture load profiling; fingerprinted exact-output
intensity row optimization; fused BGR/intensity rows with two helpers plus the
caller for large images, original final row preserving guest state. Thread
creation failure and post-shutdown calls fall back to serial operation.

Validation: full 16777216-color output and CPU/x87 comparisons; complete-row,
stride, rounding, fallback and concurrent-caller tests; native linked-function
checks; Linux/PS4 builds; 29 package checks and full FTP readback. Native worker
benchmark is not a physical speedup measurement. All detailed experiments and
limitations are in EXPERIMENT.md; local artifacts under build-ps4/intro-gap/.

No further optimization or console test is requested. If the user reopens the
investigation, retrieve the current log before restarting. Remaining repeated
~4.28 s guest path was not optimized. Keep generated game code/data local.

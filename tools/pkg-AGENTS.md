# PS4 package staging: nexHEN agent guide

This directory is the generated PS4 package staging area. It is deleted and
recreated by `tools/build-ps4-pkg.sh`; the canonical copy of this file is
`tools/pkg-AGENTS.md`. `AGENTS.md` is deliberately not listed in `pkg.gp4` and
is not shipped inside the game package.

Use the nexHEN services only on a console the user owns and has explicitly put
in scope. The current development console has normally been
`192.168.32.242`, but never assume that address is still correct. Set it once:

```sh
export PS4_HOST=192.168.32.242
```

## Service map

| Purpose | Service | Port | Input |
| --- | --- | ---: | --- |
| Debug a payload or attach to a known process | `gdbsrv` | 2159 | GDB remote protocol |
| Run a flat PS4 BIN payload | `binldr` | 9090 | raw TCP or HTTP POST |
| Run an ELF/SELF payload | `elfldr` | 9021 | raw file, console path, URL, or HTTP upload |
| Read kernel logs live | `klogsrv` | 3232 | TCP text stream |
| Retrieve files and nexHEN logs | `ftpsrv` | 2121 | FTP |
| Install a PKG | PS4 package server | 12800 | package-installer protocol |

Do not send a `.pkg` to 9090. Do not send `eboot.bin` merely because its name
ends in `.bin`: OpenOrbis `eboot.bin` is a signed/fSELF application image, not
a flat byte-zero-entry payload. Install it through the package workflow. Use
`build-ps4/dark_messiah_recomp.elf` as the matching local symbol file.

## Before a console experiment

1. Record `git status --short`, the artifact path, size, and SHA-256.
2. Confirm that nexHEN is loaded after the latest full boot.
3. In nexHEN Settings > Services, enable the service needed for the test.
4. Probe only that service. A listening port proves service availability, not
   that a payload ran or that a debugger attached.
5. Start the kernel-log capture before sending or attaching when diagnosing a
   crash:

   ```sh
   nc "$PS4_HOST" 3232 | tee nexhen-klog.txt
   ```

Before rebooting after a failure, retrieve the current files under
`/data/nexHEN/logs/` over FTP, especially `bootstrapper.txt`, `daemon.txt`, and
`shellui.txt`. A reboot can replace the evidence needed to diagnose the run.

## BIN loader: port 9090

Only use a flat x86-64 PS4 payload whose entry point is byte zero, normally a
`.bin` produced by a PS4 payload SDK. Prefer HTTP because it returns a status:

```sh
PAYLOAD=/absolute/path/to/payload.bin
sha256sum "$PAYLOAD"
curl --fail --show-error --max-time 30 \
  --data-binary @"$PAYLOAD" "http://$PS4_HOST:9090/payload"
```

The compatible raw-TCP form is:

```sh
nc -q0 "$PS4_HOST" 9090 < "$PAYLOAD"
```

`curl` success or a completed `nc` transfer proves only that the receiver
accepted the bytes. Require payload-specific output, a log marker, a newly
opened port, or visible console behavior before reporting execution as passed.
Do not automatically retry after a timeout or partial upload; inspect the
console and logs first because the previous copy may already be running.

For a normal payload ELF, use the ELF loader instead:

```sh
nc -q0 "$PS4_HOST" 9021 < /absolute/path/to/payload.elf
```

## GDB server: port 2159

Use GDB 15 when available; upstream explicitly tests that version. A separate
payload can be uploaded, started, and debugged with an unstripped matching ELF:

```sh
gdb-multiarch
```

Then enter:

```gdb
set architecture i386:x86-64
set pagination off
set confirm off
target extended-remote 192.168.32.242:2159
file /absolute/path/to/payload.elf
remote put /absolute/path/to/payload.elf /user/temp/payload.elf
set remote exec-file /user/temp/payload.elf
start
```

Substitute the value of `PS4_HOST` in the `target` command. Useful commands are
`break`, `tbreak`, `continue`, `next`, `step`, `bt`, `info registers`, `x`, and
`detach`. Prefer `detach` when finished so the target can resume cleanly.

To attach to an already running application, first obtain its exact PID from a
separate, trusted PS4 process-list tool. This gdbsrv does not implement GDB's OS
process-list query, so do not guess a PID. Launch the installed game normally,
then use:

```gdb
set architecture i386:x86-64
set pagination off
target extended-remote 192.168.32.242:2159
file /absolute/path/to/the/exact/unstripped.elf
attach DECIMAL_PID
```

For Dark Messiah, the host symbol candidate is
`build-ps4/dark_messiah_recomp.elf`, and it must match the installed PKG build.
Launching that application ELF with `remote put` is not equivalent to launching
the installed title: `/app0`, packaged modules, SFO identity, and application
lifecycle are different. Use remote launch for standalone payload tests and PID
attach for the installed game.

For an attached process, this gdbsrv currently reports a zero relocation offset
instead of discovering the application's ASLR base. Registers and raw memory can
still be inspected, but symbolic breakpoints and backtraces may be wrong until a
trusted process-map tool supplies the runtime mapping. Use the exact ELF's
section addresses plus that mapping and load symbols with `add-symbol-file`; do
not invent or reuse an address from an earlier launch.

Only one ptrace-style tool can own a process at a time. Disable FPS sampling,
cheat scanning, or other process-inspection features if attach returns busy or
permission errors. If GDB disconnects while the title remains stopped, reconnect
and detach/continue when safe; otherwise collect logs before restarting.

Known upstream limitation: symbols from dynamic Sony libraries are not loaded
correctly. Treat even a named backtrace as provisional until the exact
application ELF and its current runtime mapping have been verified.

## Evidence and reporting

Keep these gates separate in every report:

- artifact built and hashed;
- service reachable;
- bytes accepted by the loader;
- debugger attached or payload process started;
- expected behavior observed on the physical PS4.

Never call a port probe, FTP upload, emulator run, or GDB connection a physical
gameplay pass. Save the command transcript, nexHEN logs, kernel log, exact
artifact hash, and whether the console required a reboot.

Reference implementations:

- nexHEN service ports: `build/nexhen-dev/README.md`
- nexHEN service configuration: `build/nexhen-dev/docs/configuration.md`
- BIN loader: <https://github.com/ps-payload-dev/binldr>
- GDB server: <https://github.com/ps5-payload-dev/gdbsrv>

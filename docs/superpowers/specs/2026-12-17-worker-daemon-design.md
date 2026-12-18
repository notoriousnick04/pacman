# Pacman Worker (install daemon) - Design

- **Date:** 2026-12-17
- **Status:** Draft, awaiting approval
- **Builds on:** `2026-12-16-web-setup-and-downloads-design.md` (M2)

## Intent and why

The store app is sandboxed: it can download a PKG but cannot drive the console's
installer. A small privileged companion - a payload loaded through GoldHEN's
PayLoader server - can. With it, a finished `.pkg` installs automatically, and
the install survives closing the store. Same architecture as
PS4-Download-Manager's daemon and DPI's payload.

## Goals

- `START WORKER` action in the app: sends the embedded worker payload to
  `127.0.0.1:9090` (GoldHEN PayLoader).
- The worker runs independently: installs PKGs from `/data/pkg/` on command and
  keeps working after the store closes.
- File-based IPC under `/data/pacman/worker/`: heartbeat, inbox commands,
  result files.
- The app shows worker state (RUNNING / NOT RUNNING, last install result).
- Installing a downloaded `.pkg` becomes one button press (or automatic on
  DONE - builder's choice, see below).

## Non-goals

- Background downloads (worker installs only; transfers stay in the store).
- Multiple workers, auto-restart after reboot, worker UI.
- Installing from arbitrary paths: the worker only accepts files under
  `/data/pkg/`.

## Anti-goals

- The worker never touches the network or the download queue.
- The app never blocks on the worker: commands are fire-and-forget files.

## Constraints

- Payloads run with HEN privileges and are loaded via binloader on port 9090;
  if the user disabled the PayLoader server, the app must say so clearly.
- The payload is a separate ELF built from this repo (payload-style link, like
  DPI's `Payload/`), embedded in the PKG as an asset.
- BGFT sees the global VFS: a path `/data/x.pkg` must be given as
  `/user/data/x.pkg`.
- `/data/pacman/worker/` is the only IPC location.
- Worker must be defensive: unknown commands ignored, results always written.

## Approaches considered

- **A. Payload companion via binloader (chosen).** Proven by PS4-Download-Manager
  and DPI; no second app to install; the worker gets the privileges installs need.
- **B. Separate worker PKG app (null-store style).** Also works, but the user
  must install and launch a second app, and it is another full PKG to maintain.
  Rejected: more user steps for the same result.

## Parts decided

- Human partner: installs only (no background downloads) for now.

## My calls

- Payload delivered from the app to `127.0.0.1:9090` with the raw ELF bytes.
- IPC protocol is line-based text files (no JSON):
  - `worker/heartbeat` - worker rewrites with its PID + seconds counter every 2 s.
  - `worker/inbox/<n>.cmd` - one line: `install <path>` or `stop`.
  - `worker/results/<n>.txt` - `ok <detail>` / `err <message>`.
- The app treats the worker as RUNNING if the heartbeat file changed within 10 s.
- Install flow inside the worker mirrors DPI's payload: init AppInstUtil, init
  BGFT, register a storage task for the PKG, start it; the system finishes the
  install (the worker reports the register/start result and exits only on
  `stop`).
- Worker command lifetime: runs until reboot or `stop`.
- The install action appears on the downloads screen for DONE `.pkg` jobs:
  "X INSTALL" when a worker is running.
- The worker payload lives at `worker/` in the repo with its own Makefile.

## Settled after builder review (my calls)

1. An `ok` result means the install task started; the app keeps the job, its
   file and the INSTALL action (the system notification reports the finish).
   Nothing under `/data/pkg` is deleted by the app.
2. Command numbers are `max(existing in inbox/results) + 1`, so a stale result
   can never answer a new command; the app deletes a result after reading it.
   Pending inbox commands survive worker restarts and run in order.
3. Single instance: the worker exits at once if the heartbeat is fresh, and
   the app refuses to resend the payload while a worker is alive.
4. Queue persistence across app restarts is out of scope (known limitation:
   files stay in `/data/pkg` and the system installer can still install them).
5. The app disables INSTALL while a command is unanswered; the worker handles
   the inbox strictly in order.

## What is left to the builder

- Payload entry/link details for the OpenOrbis toolchain, exact install call
  sequence and error mapping, binloader send buffering, heartbeat cadence.
- Whether a DONE download auto-sends the install command or waits for X.

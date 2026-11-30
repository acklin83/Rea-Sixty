# Session 2026-11-30: select() crash from OBS Mode

## Finding
Crash reports `ExcUserFault_REAPER-2026-11-30-162208.ips` and
`…-2026-11-26-171447.ips`: EXC_GUARD from `__darwin_check_fd_set_overflow` in
`ws::Client::connect`, called by `obs::Manager::workerLoop`. Both came 72 s and
18 s after REAPER started, while the project loaded. Loading pushes the
process-wide fd numbers past 1023, and OBS Mode retries its connection every
3 s (`kRetryMs`); the three corpses on 30.11. are 3 s apart. REAPER survived
this time (ran until 16:41:35); on 17.08.2026 the same fault killed it.

Same trap as 17.08. (`sslcore-fd-setsize-kills-reaper`). OBS Mode and DynaMount
were written after that fix and used select() again.

## Change
- `WsClient.cpp`: connect, send and read wait with poll() (WSAPoll on Windows).
- `DynaMountClient.cpp`: connect waits with poll().
- `tools/check_no_select.py` + CI step: fails on `::select(`, `FD_SET(`,
  `fd_set` or `<sys/select.h>` in `extension/src` and `extension/orc`.
- `tests/test_ws_high_fd.cpp`: handshake, a frame, and a refused connect, all on
  fd numbers above 1100. It cannot tell old from new code (the fault is gated
  per binary); the CI grep is the guard.

## State
Built, 52/52 ctest, dylib deployed on the Mac Studio. ORC compiles the same
files and gets the fix with its next build.

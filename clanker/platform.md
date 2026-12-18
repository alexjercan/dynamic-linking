# Clanker platform layer

`modules/agent/platform.h` is the interface for the standalone app's OS
services. The build selects separate process, file, and socket source files.
The generic hot-reload loader in `src/` is not part of this interface or of
the Windows port.

- **Process:** The agent manager, connection probes, and dictation share
  process launch and nonblocking streams. The caller sets the environment,
  working directory, and stream redirection. Inspecting the leader's exit
  must not release ownership of the process tree. Callers can request a
  graceful stop before forcing shutdown and reaping.
- **Files:** Paths are UTF-8 at the interface. The backend owns path lookup,
  safe regular-file access, desktop opening, private state directories,
  exclusive locks, and atomic replacement. Workspace names, JSON, and the
  file preview cache stay in the shared code.
- **Sockets:** The backend owns nonblocking TCP sockets. A listener binds
  only to IPv4 loopback on a system-assigned port. HTTP parsing, request
  limits, authorization, and MCP dispatch stay in the shared code.

Linux uses POSIX processes, private XDG state, and POSIX sockets. The Windows
process backend uses Win32 process handles, overlapped input, and Job Objects.
Closing stdin requests a graceful stop; terminating the job stops the process
tree. The launcher accepts native `.exe` programs, not batch files or `.cmd`
shims. The loopback socket backend uses Winsock. The file backend uses Unicode
Win32 paths and stores private workspace state under Local AppData.

On x86-64 Linux, cross-compile and test the Windows platform layer with MinGW and Wine:

```fish
nix develop .#windows --command env TMPDIR=/tmp python3 tests/test_windows_platform.py
```

This test runs a fake harness and checks workspace I/O. For the packaged Windows
app, see [packaging](packaging.md). The preview's GUI smoke test runs under Wine.
Real harness sessions still need native Windows testing.

The extraction changes the in-memory state layout but not the saved JSON.
Restart a running Linux loader to load the new module. Subsequent reloads with
compatible state work as before.

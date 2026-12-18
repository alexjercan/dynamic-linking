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
backend is not implemented yet. It needs Win32 process handles and Job
Objects, UTF-16 paths and private state under Local AppData, and Winsock. Also
check the standalone host's resource lookup, Raylib and DLL packaging, and the
actual Windows harness commands. Start with a fake harness under Wine, then
verify process-tree cleanup and real harness launch on Windows before release.

The extraction changes the in-memory state layout but not the saved JSON.
Restart a running Linux loader to load the new module. Subsequent reloads with
compatible state work as before.

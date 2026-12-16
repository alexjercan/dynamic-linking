# Clanker

Clanker is a native 2D dashboard that can change while it runs. It should feel
like a small game: a responsive canvas for text, images, and visual tools,
with a chat panel that can ask a coding agent to build or change those tools.
The first goal is to edit a module, see it update in the same window, and keep
the work already on screen.

## Recommended stack

- **Host:** C, Linux, raylib, and `dlopen`. The existing example proves live
  swaps. A small host gives us less code that needs a restart.
- **Modules:** C initially, C++ where useful, and a shared C ABI. Clang can
  rebuild one small target quickly. C++ is useful inside modules, but no C++
  objects, exceptions, or allocator ownership cross the boundary.
- **Build:** Nix, Clang, and compiler depfiles. Keep the current dev shell.
  Compile small targets in a background process and use depfiles to track
  headers. Add a bigger build system only if the targets need it.
- **UI:** raylib plus raygui for the first controls. Prototype the dashboard
  and chat first. Treat multiline editing, selection, and Unicode as separate
  UI work, not features raylib gives us for free.

Rust is an option for a future build worker or agent adapter. Native Rust plugin
loading still needs an `unsafe` FFI boundary and a stable external ABI. Rust
and C++ can help with resource ownership, but neither makes a bad native plugin
safe for the host to load.

## What stays fixed

The host owns the raylib window, the frame loop, and the final module swap. It
starts a last-known-good runtime module. Build rules, file watching, command
parsing, the target registry, and the chat UI should live outside the fixed host
so they can change without reopening the window. Start with one runtime module.
Split out the build worker or agent adapter when there is a reason to do so.

Use one entry point and a shared header for a versioned C interface. Check the
version and required callbacks before activation. Modules can define any private
code they need. The host swaps modules between frames and does not unload them
while any callback or worker can still enter their code. Changes to the host
or an incompatible host ABI still require a restart.

## Register, build, reload

- Start with a small command set, not a scripting language: `register`,
  `build`, `status`, and `reset-state`. `register` names a target and lists its
  source files and dependencies. Keep the registry and last-known-good
  artifacts outside module memory so a reload does not lose them.
- Read commands from stdin without blocking drawing. Later, give the chat
  panel and the agent adapter the same command API. A Claude, Codex, or AGY
  harness runs as a subprocess: it edits workspace files and requests a build
  or new target. It does not get a pointer into the host or a raw shell-command
  field in the build API.
- Watch registered sources and their headers. Use file changes to schedule
  builds and an explicit command to retry. Compile off the frame thread, show
  diagnostics, and write each build to a fresh filename. Use a generation
  number for artifact identity; timestamps can help detect edits but are not
  reliable unique IDs.
- Keep the current generation active until the replacement builds, loads,
  passes ABI checks, and accepts its state. Keep the last good generation on
  ordinary build, load, or migration errors. For module-to-module dependencies,
  start by rebuilding affected targets and activating them together. Loading a
  new parent `.so` is not enough to replace a dependency the linker already
  has loaded.

## State and recovery

Keep persistent state outside module globals. Start with a host-owned, versioned
data snapshot, not a dump of C structs or pointers. The new module migrates a
copy of the old snapshot to its current schema. Commit the new code and state
together; if migration fails, retain the old pair. Added fields can take
defaults and removed ones can be ignored. Changes in meaning need an explicit
migration. Keep a last-good checkpoint and let `reset-state` start fresh without
closing the window.

The goal is to avoid restarts during normal edits, not to promise that the
process cannot crash. In-process native modules have the host's permissions and
can crash it despite validation. Only load trusted code after review. If
unreviewed agent output needs to run, give it a restricted subprocess and
exchange data rather than loading it into the window process.

## First milestones

1. Replace manual `make module` with background rebuilds. Prove that a broken
   edit leaves the current view up and that the next valid edit appears in the
   same window.
2. Add runtime target registration and dependency tracking. Prove that a new
   target and a changed dependency can be loaded without restarting.
3. Keep a counter or draft text across reloads. Add a schema field, test a
   failed migration, and reset the state from the app.
4. Add the chat panel and one harness adapter. Have it propose a small visual
   change, show the build result, and activate it after review.

Keep the current raylib example as a reference until the new runtime passes the
first milestone. Then remove the example instead of maintaining two loaders.

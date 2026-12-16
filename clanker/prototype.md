# Run the loader (Linux)

From the repository root:

```fish
nix develop --command fish
make
./build/clanker
```

The app starts with no modules. Click **Add module** on the empty screen or
**+** in the status bar to select a trusted `.c` file. The picker starts in the
working directory and uses the default compiler. It watches the selected source
and `module.h`. Use the terminal for custom compiler flags or more watched files.
Module frame updates pause while the picker is open. Builds continue.

The status bar stays visible. Its dot turns green when a module is running.
Hover over **Modules active** to see registered sources and their build states.
The picker and status bar are part of the loader, so edits to them still require
rebuilding and restarting Clanker. The modules themselves still hot reload.

To register from the terminal instead, type the command below in the terminal
where the loader runs. For an included module, see [Chat](chat.md).

```text
register module.c module.h
```

The first path is the source. The rest are additional files to watch. Save an
edit to any watched file to rebuild its module. If a build fails, the last
working version stays active. Build diagnostics appear in the terminal.

Register a different source to add another module. Active modules update in
registration order. Use the same source path in later commands:

- `status`: List registrations and show whether each has a running module.
- `reload module.c`: Rebuild with the current compiler and watch list.
- `re-register module.c module.h`: Replace the watch list and build command.
  This takes the same arguments as `register`.
- `unregister module.c`: Stop updates immediately and discard any pending build
  result. The source files are not changed.

A failed first build or a missing file leaves the registration in place.
Missing watched files delay builds until they return. A failed replacement
leaves any working module active. Registrations are not saved across restarts.

## Custom compiler and flags

Put `--` after the watch list, then give a compiler and its arguments. Enter
this as one line:

```text
register view.cpp module.h -- c++ -shared -fPIC {source} -o {output} -lraylib
```

The host replaces `{source}` with the source path and `{output}` with a fresh
`.so` path. Each placeholder must appear once as a separate argument. The host
passes arguments directly, without a shell. Add options such as `-I`, `-L`,
`-D`, and `-l` as needed. Separate tokens with spaces or tabs. Stdin does not
support quoting or paths with whitespace.

A different language can work if the build emits a shared object that exports
the Clanker C ABI. Stdin uses a structured registration function that a future
agent adapter can call. There is no separate external API yet. Only accept
compiler commands and modules from trusted callers: both can run local code.

## Tests

With Python 3 and Xvfb available, run this from the repository root:

```fish
nix develop --command python3 tests/test_reload.py
```

With `xdotool` also available, test the two add buttons:

```fish
nix develop --command python3 tests/test_loader_ui.py
```

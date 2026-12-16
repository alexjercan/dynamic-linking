# Run the loader (Linux)

From the repository root:

```fish
nix develop --command fish
make
./build/clanker
```

The app starts with no modules. Register the first module in the terminal.
The file picker appears only after you register the optional status bar.

## Optional status bar

Register the status bar manually. Nothing loads it at startup:

```text
register modules/status/status.c src/module.h src/command.h src/ui.h
```

Once loaded, it draws above ordinary modules and includes itself in the module
count. Hover over **Modules active** to see registered sources and build states.
The status bar and its file picker use the same Gruber Darker palette as Chat.
Click **+** to browse from the working directory and register a trusted `.c`
file. The default build watches that file and `src/module.h`. It does not detect
other headers. Use a terminal command for extra watched files or compiler flags.
The picker pauses regular module frames while open, but builds continue. Escape
closes the picker, not the application.

Edits to `modules/status/status.c`, including the picker, hot reload. Rebuild
and restart the loader after changing the module interface in `src/module.h`.

To register from the terminal instead, type the command below in the terminal
where the loader runs. For an included module, see [Chat](chat.md).

```text
register module.c src/module.h
```

The first path is the source. The rest are additional files to watch. Save an
edit to any watched file to rebuild its module. If a build fails, the last
working version stays active. Build diagnostics appear in the terminal.

Register a different source to add another module. Active modules update in
registration order. Use the same source path in later commands:

- `status`: List registrations and show whether each has a running module.
- `reload module.c`: Rebuild with the current compiler and watch list.
- `re-register module.c src/module.h`: Replace the watch list and build command.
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
register view.cpp src/module.h -- c++ -Isrc -shared -fPIC {source} -o {output} -lraylib
```

The host replaces `{source}` with the source path and `{output}` with a fresh
`.so` path. Each placeholder must appear once as a separate argument. The host
passes arguments directly, without a shell. Add options such as `-I`, `-L`,
`-D`, and `-l` as needed. Separate tokens with spaces or tabs. Stdin does not
support quoting or paths with whitespace.

A different language can work if the build emits a shared object that exports
the Clanker C ABI. The terminal parser and modules use the same commands from
`src/command.h`. Module commands run after the frame. Only accept compiler
commands and modules from trusted callers: both can run local code.

## Tests

With Python 3 and Xvfb available, run this from the repository root:

```fish
nix develop --command python3 tests/test_reload.py
```

With `xdotool` also available, test the picker and status bar hot reload:

```fish
nix develop --command python3 tests/test_loader_ui.py
```

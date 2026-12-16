# Run the loader (Linux)

From the repository root:

```fish
nix develop path:. --command fish
make
./build/clanker
```

The app starts with no modules. Type this in the terminal where it runs:

```text
register module.c module.h
```

The first path is the source. The rest are additional files to watch. Save an
edit to any watched file to rebuild its module. If a build fails, the last
working version stays active. Build diagnostics appear in the terminal.

Register a different source to add another module. Active modules update in
registration order. Registrations last until the app exits.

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
nix develop path:. --command python3 tests/test_reload.py
```

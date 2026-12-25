# Clanker conventions

- **No fallbacks.** Report failures. Do not silently substitute a different
  configuration, implementation, or behavior.
- **No backward compatibility.** Update producers, consumers, and tests
  together. Do not keep old interfaces, aliases, or compatibility paths.
- **No magic strings.** Use named constants or defines for commands, paths,
  protocol keys and values, and other strings that control behavior.
- **Use `aids.h`.** Use its string slices, builders, and containers where
  applicable. Convert to C strings at API boundaries that require them.
- **Keep the loader generic.** `src/main.c` must not import or link a specific
  module, set up its resources, or register it by default. It starts empty.
- Keep C sources and headers under `modules/<name>/` for each module, and
  register every new `.c` or `.h` file in the matching `*_SRC` / `*_HDR` list
  in `Makefile` in the same commit so builds and hot reload watch it. Keep
  Clanker documentation under `clanker/`.
- **Test bug fixes properly.** Prove a new regression test fails on the old
  code first; if the fix changes memory ownership or persisted state, also run
  it under ASan/UBSan across a restart. Wait for the exact event a test needs
  rather than a prior state, and reproduce load-sensitive flakes by slowing the
  suspected step before changing the test.

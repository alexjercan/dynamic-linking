# Raylib hot reload (Linux)

From the repository root, enter the Clang shell and start the app:

```fish
nix develop path:. --command fish
cd examples/raylib-hot-reload
make
./build/loader
```

Leave the window open. In a second terminal, enter the same shell and example
directory. Change the text in `module.c`, then run `make module`. The text
updates in the same window. Press Escape to close the app.

`loader.c` owns the window and frame loop. It calls `app_update()` from the
shared object between `BeginDrawing()` and `EndDrawing()`. Both components
use the same shared raylib library.

`make module` compiles a new `.so` under a unique name and points
`build/current.so` at it only after the build succeeds. The loader checks
that link between frames and keeps the previous module if the new one cannot
load or does not export `app_update`. Old builds stay in `build/`; you can
remove that directory after closing the app.

Keep the interface in `module.h` unchanged during a hot reload. This example
does not preserve module-local state or reload dependencies of the module.

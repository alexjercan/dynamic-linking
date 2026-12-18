# Build the standalone Clanker app

The standalone window and package definition are in `projects/clanker/`.
The executable links against `agents.so` at build time. It does not watch C
files, run the compiler, or draw the development loader's status bar. `make run`
still starts the development loader with hot reload. See the [platform layer](platform.md)
for the Windows port boundary.

## Nix package

On Linux, build or run from the repository:

```fish
nix build .#clanker
nix run .#clanker
```

The package includes `bin/clanker`, `lib/agents.so`, the Iosevka Term font and
license, and the Pi MCP extension. Nix supplies Raylib and the other shared
libraries. The executable finds resources relative to its install location.
The working directory is still the initial workspace, not a resource path.

## Portable Linux AppImage

Build on Linux with Nix. The resulting file can run on a matching Linux
architecture without Nix:

```fish
make clanker-appimage
./build/Clanker.AppImage
```

The AppImage contains the app, its resources, shared libraries, and Mesa for
software rendering. The launcher needs user namespaces. If FUSE is not
available, run it with extraction instead:

```fish
env APPIMAGE_EXTRACT_AND_RUN=1 ./build/Clanker.AppImage
```

Install and sign in to the harness CLIs you use (Pi, Claude Code, or AGY)
separately. They must be on `PATH`. The AppImage uses its own `/nix` mount, so
use the regular Nix package if your harness CLIs are installed through Nix.

## GitHub Actions

[Clanker CI](../.github/workflows/ci.yml) runs on branch pushes, pull requests,
and manual runs. The Linux job runs offline regressions and smoke-tests the
Nix app and AppImage. Download the `clanker-linux-x86_64` artifact from a
successful run. Extract its tar archive to retain the AppImage's executable
permission. The Windows job tests the process and socket backends under Wine;
it does not produce a Windows app. CI does not publish GitHub Releases.

Run the Linux regressions locally without installing agent CLIs:

```fish
nix develop .#ci --command env TMPDIR=/tmp make test-linux
```

## Smoke tests

These tests open the app in Xvfb from a working directory with no app resources:

```fish
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_clanker_app.py result/bin/clanker
nix develop .#ci --command env TMPDIR=/tmp APPIMAGE_EXTRACT_AND_RUN=1 python3 tests/test_clanker_app.py build/Clanker.AppImage
```

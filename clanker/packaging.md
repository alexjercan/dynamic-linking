# Build standalone Clanker and Office

The standalone window and package definition are in `projects/clanker/`.
The executable links against `agents.so` at build time. It does not watch C
files, run the compiler, or draw the development loader's status bar. `make clanker`
builds it as `build/clanker`. `make run-clanker` starts the development loader,
`build/linker`, with hot reload. See the [platform layer](platform.md)
for the Windows port boundary.

Office links against `office.so`. The `make install-office` target installs
the executable, library, and resources under `PREFIX`. See [Office](office.md)
for the folder picker and hot reload.

## Nix package

On Linux, build or run from the repository:

```fish
nix build .#clanker
nix run .#clanker
```

The Clanker package includes `bin/clanker`, `lib/agents.so`, the Iosevka Term
font and license, the Pi MCP extension, and the
[Clanker Review extension](browser-extension.md) with its native host.
Nix supplies Raylib and the other shared
libraries. The executable finds resources relative to its install location.
The working directory is still the initial workspace, not a resource path.

```fish
nix build .#office
nix run .#office
```

The Office package includes `bin/office` and `lib/office.so`. Under
`share/office` it includes the Iosevka Term font and license, Office art,
themes, prompts, and skills, the Pi MCP extension, the Linux AGY policy, and the
[Clanker Review extension](browser-extension.md) with its native host.

## Portable Linux AppImage

Build on Linux with Nix. The resulting file can run on a matching Linux
architecture without Nix:

```fish
make clanker-appimage
./build/Clanker.AppImage
make office-appimage
./build/Office.AppImage
```

Each AppImage contains its app, resources, shared libraries, and Mesa for
software rendering. The launcher needs user namespaces. If FUSE is not
available, run it with extraction instead:

```fish
env APPIMAGE_EXTRACT_AND_RUN=1 ./build/Clanker.AppImage
env APPIMAGE_EXTRACT_AND_RUN=1 ./build/Office.AppImage
```

Install and sign in to the harness CLIs you use (Codex, Pi, Claude Code, or AGY)
separately. They must be on `PATH`. The AppImage uses its own `/nix` mount, so
use the regular Nix package if your harness CLIs are installed through Nix.

## Windows preview

Extract `Clanker-Windows-x86_64.zip` and open `Clanker/bin/clanker.exe`, or
extract `Office-Windows-x86_64.zip` and open `Office/bin/office.exe`. Keep the
rest of the extracted folder in place. Each archive contains the library of its
app (`agents.dll` or `office.dll`), Raylib, the other runtime DLLs, the font,
and the Pi MCP extension. The Office archive also has the Office art, themes,
prompts, and skills. Windows stores workspace metadata under
`%LOCALAPPDATA%\clanker` and `%LOCALAPPDATA%\clanker-office`. Browser review is
not available on Windows.

Install and sign in to a harness separately. Put native harness executables on
`PATH`. For Codex, use a native `codex.exe` with app-server support. If it is
not on `PATH`, set `CLANKER_CODEX_ENTRY` to its absolute path. For npm-installed
Pi, put `node.exe` on `PATH` and set `CLANKER_PI_ENTRY` to the absolute path of
`@earendil-works/pi-coding-agent/dist/bundle/cli.js` under your global npm
modules directory. Clanker runs that entry point directly with Node; it does not
execute `.cmd` shims. The Office uses the same variables. Restart the app after
changing the environment. Real Windows harness sessions and microphone capture
are not yet verified. The Windows ZIPs do not include a recorder.

CI builds both archives with MSYS2 UCRT64. In that shell, with the packages and
the llhttp sources from the workflow:

```sh
make -j2 CC=gcc clanker-windows office-windows
python projects/package-windows.py clanker --prefix "$MINGW_PREFIX"
python projects/package-windows.py office --prefix "$MINGW_PREFIX"
```

## GitHub Actions

[Clanker and Office CI](../.github/workflows/ci.yml) runs on branch pushes, pull
requests, and manual runs. Linux tests the Nix package and the AppImage of both
apps. Windows builds both ZIPs with MSYS2 UCRT64; Wine tests the platform code
and launches each packaged app from a separate workspace. All x86-64 packages
are available as artifacts. Extract the Linux artifact's tar archive to retain
the executable permission of the AppImages. A pushed `v*-preview.*` tag
publishes both apps as one GitHub prerelease only after all checks pass.

The prerelease also has the [Clanker Review extension](browser-extension.md):
`Clanker-Review-Chromium.zip` and `Clanker-Review-Firefox.xpi`. The extension
version comes from the tag: `v0.1.0-preview.14` becomes `0.1.0.14`. Mozilla
signs the Firefox file as an unlisted add-on. Signing needs the
`AMO_JWT_ISSUER` and `AMO_JWT_SECRET` repository secrets, which are the API key
and secret from the Mozilla add-ons developer hub. Without them, the release
job fails. Build the unsigned archives locally:

```fish
make extension-zips
```

Build the Linux apps and loader from the source checkout:

```fish
nix develop .#ci --command make -j4 all clanker office
```

GNU Make stores per-source objects and header dependencies under `build/obj`.
Clanker and Office reuse the objects they have in common. Use `-j` to set the
number of parallel build jobs. Windows builds use `build/windows/obj` with
their own compiler flags.

Run the Linux regressions locally without installing agent CLIs:

```fish
nix develop .#ci --command env TMPDIR=/tmp make test-linux
```

The runner starts one job per two available CPUs, with a minimum of one and
a maximum of four. Set `TEST_JOBS` to choose a job count. Use `TEST_JOBS=1`
for a serial run:

```fish
nix develop .#ci --command env TMPDIR=/tmp make test-linux TEST_JOBS=1
```

## Smoke tests

These tests open the app in Xvfb from a working directory with no app resources:

```fish
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_clanker_app.py result/bin/clanker
nix develop .#ci --command env TMPDIR=/tmp APPIMAGE_EXTRACT_AND_RUN=1 python3 tests/test_clanker_app.py build/Clanker.AppImage
```

Build the Office package and test the installed executable and the AppImage:

```fish
nix build .#office
make office-appimage
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_office_app.py result/bin/office
nix develop .#ci --command env TMPDIR=/tmp APPIMAGE_EXTRACT_AND_RUN=1 python3 tests/test_office_app.py build/Office.AppImage
```

Test a Windows archive under Wine. The name of the archive selects the app:

```fish
nix develop .#windows --command env TMPDIR=/tmp python3 tests/test_windows_app.py build/Office-Windows-x86_64.zip
```

When writing or updating installed-app smoke tests:

- Stage every input the `install-*` target copies into the test fixture, including license files.
- Ensure fake harness backends accept installed `share/<app>/...` resource paths, not just source-tree paths. Currently `tests/fixtures/fake_chat_backend.py` only accepts workspace paths for fake Pi and AGY, so installed-app tests use the Claude config until that fixture is updated.
- Keep `lib/*.so` next to `bin/<app>` in missing-resource tests so the dynamic loader starts the binary and reaches the app's resource check.

"""Cross-compile the Windows platform backends and test them under Wine."""

import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def main():
    with tempfile.TemporaryDirectory(prefix="clanker-windows-") as temporary:
        work = Path(temporary)
        executable = work / "process tést.exe"
        voice = work / "voice.exe"
        subprocess.run([
            "x86_64-w64-mingw32-gcc", "-std=c17", "-Wall", "-Wextra", "-Werror", "-O2", "-municode",
            "tests/fixtures/windows_platform.c", "modules/agent/platform_process_windows.c",
            "modules/agent/platform_socket_windows.c", "modules/agent/platform_file_windows.c",
            "modules/agent/state_writer.c", "-pthread", "-static",
            "-o", executable, "-lbcrypt", "-lws2_32", "-lshell32", "-lole32", "-luuid", "-ladvapi32",
        ], cwd=ROOT, check=True, timeout=60)
        subprocess.run([
            "x86_64-w64-mingw32-gcc", "-std=c17", "-Wall", "-Wextra", "-Werror", "-O2",
            "tests/fixtures/windows_voice.c", "-o", voice,
        ], cwd=ROOT, check=True, timeout=60)
        env = os.environ | {
            "WINEPREFIX": str(work / "wine"),
            "WINEDEBUG": os.environ.get("WINEDEBUG", "-all"),
            "WINEDLLOVERRIDES": "mscoree,mshtml=",
        }
        try:
            subprocess.run(["wine", str(executable)], cwd=work, env=env, check=True, timeout=90)
            subprocess.run(["wine", str(voice)], cwd=work, env=env, check=True, timeout=90)
        finally:
            subprocess.run(["wineserver", "-w"], env=env, check=True, timeout=30)


if __name__ == "__main__":
    main()

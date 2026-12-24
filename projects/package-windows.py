"""Package a Windows app: its executable, resources, and transitive MSYS2 DLLs."""

import argparse
from pathlib import Path
import re
import subprocess
import zipfile

SYSTEM_DLLS = frozenset("""
    advapi32 avicap32 avrt bcrypt bcryptprimitives cfgmgr32 combase comdlg32
    crypt32 dnsapi dwmapi dwrite gdi32 gdiplus imm32 iphlpapi kernel32 msimg32
    msvcrt ncrypt normaliz ntdll ole32 oleaut32 opengl32 psapi rpcrt4 secur32
    setupapi shcore shell32 shlwapi ucrtbase user32 userenv usp10 uxtheme
    version winhttp winmm wldap32 ws2_32 wsock32 xmllite
""".split())
# The library of each app. Its folder in the archive has the capitalized name of the app.
LIBRARIES = {"clanker": "agents.dll", "office": "office.dll"}
DLL_NAME = re.compile(r"DLL Name:\s*(\S+)")


def system_dll(name):
    return name.removesuffix(".dll") in SYSTEM_DLLS or name.startswith(("api-ms-win-", "ext-ms-win-"))


def package(product, app, prefix, output, objdump):
    folder, share = product.capitalize(), app / "share" / product
    binary = app / "bin"
    needed = {name: binary / name for name in (f"{product}.exe", LIBRARIES[product])}
    installed = {path.name.lower(): path for path in (prefix / "bin").glob("*.dll")}
    pending = list(needed.values())
    while pending:
        image = pending.pop()
        imports = subprocess.check_output([objdump, "-p", image], text=True)
        for name in DLL_NAME.findall(imports):
            name = name.lower()
            if name in needed or system_dll(name):
                continue
            if name not in installed:
                raise SystemExit(f"Missing runtime DLL {name} (imported by {image.name})")
            needed[name] = installed[name]
            pending.append(installed[name])

    resources = [path for path in share.rglob("*") if path.is_file()]
    for relative in ("assets/Iosevka-Term.ttf", "assets/Iosevka-LICENSE.md", "modules/agent/agent-mcp.ts",
                     "modules/agent/agy-policy/windows/.agents/hooks.json",
                     "modules/agent/agy-policy/windows/.agents/deny.json"):
        if not (share / relative).is_file():
            raise SystemExit(f"Missing app resource {relative}")
    output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(output, "w", zipfile.ZIP_DEFLATED) as archive:
        for name, path in sorted(needed.items()):
            archive.write(path, f"{folder}/bin/{name}")
        for path in sorted(resources):
            archive.write(path, f"{folder}/{path.relative_to(app).as_posix()}")
        licenses = prefix / "share/licenses"
        for path in sorted(licenses.rglob("*")):
            if path.is_file():
                archive.write(path, f"{folder}/licenses/{path.relative_to(licenses).as_posix()}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("name", choices=LIBRARIES)
    parser.add_argument("--app", type=Path, default=Path("build/windows"))
    parser.add_argument("--prefix", type=Path, required=True)
    parser.add_argument("--output", type=Path, help="default: build/<Name>-Windows-x86_64.zip")
    parser.add_argument("--objdump", default="objdump")
    args = parser.parse_args()
    output = args.output or Path(f"build/{args.name.capitalize()}-Windows-x86_64.zip")
    package(args.name, args.app, args.prefix, output, args.objdump)


if __name__ == "__main__":
    main()

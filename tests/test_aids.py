"""Empty lists and texts of aids.h under the address and undefined behavior sanitizers."""

from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parent.parent


def main():
    with TemporaryDirectory(prefix="aids-") as work:
        program = Path(work) / "test-aids"
        subprocess.run(["clang", "-std=c17", "-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address,undefined",
                        "-fno-sanitize-recover=undefined", f"-I{ROOT / 'vendor'}",
                        ROOT / "tests/fixtures/aids.c", "-o", program], check=True)
        subprocess.run([program], check=True, timeout=30)
    print("PASS: aids.h appends and copies empty text without a null pointer")


if __name__ == "__main__":
    main()

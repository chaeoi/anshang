from hashlib import sha256
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile


ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build" / "Anshang"
DIST = ROOT / "dist"


def main():
    DIST.mkdir(exist_ok=True)
    archive = DIST / "Anshang-Windows-x64.zip"
    pending = archive.with_suffix(".zip.tmp")
    files = ("Anshang.exe", "fonts/LXGWWenKai-Regular.ttf", "fonts/OFL.txt")
    with ZipFile(pending, "w", compression=ZIP_DEFLATED) as package:
        for name in files:
            package.write(BUILD / name, f"Anshang/{name}")
        package.write(ROOT / "README.md", "Anshang/README.md")
    with ZipFile(pending) as package:
        invalid = package.testzip()
        if invalid:
            raise RuntimeError(f"Corrupt ZIP entry: {invalid}")
    pending.replace(archive)
    digest = sha256(archive.read_bytes()).hexdigest()
    (DIST / "SHA256SUMS").write_text(f"{digest}  {archive.name}\n", encoding="ascii")
    print(f"Packaged {archive.name}")


if __name__ == "__main__":
    main()

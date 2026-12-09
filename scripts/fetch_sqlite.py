import hashlib
from pathlib import Path
import sys
import urllib.request
from zipfile import ZipFile


AMALGAMATION = "sqlite-amalgamation-3550000"
URL = f"https://www.sqlite.org/2026/{AMALGAMATION}.zip"
SHA3_256 = "d1ae05ff834bde94ce8d795034d3727ea12fae09711b96703539ba580b824214"


def main(dest):
    dest.mkdir(parents=True, exist_ok=True)
    archive = dest / f"{AMALGAMATION}.zip"
    if not archive.is_file():
        with urllib.request.urlopen(URL, timeout=30) as response:
            payload = response.read()
        if hashlib.sha3_256(payload).hexdigest() != SHA3_256:
            raise RuntimeError("SQLite archive checksum mismatch")
        archive.write_bytes(payload)

    if hashlib.sha3_256(archive.read_bytes()).hexdigest() != SHA3_256:
        raise RuntimeError("Cached SQLite archive checksum mismatch")
    with ZipFile(archive) as source:
        for name in ("sqlite3.c", "sqlite3.h"):
            target = dest / name
            content = source.read(f"{AMALGAMATION}/{name}")
            if not target.is_file() or target.read_bytes() != content:
                target.write_bytes(content)


if __name__ == "__main__":
    main(Path(sys.argv[1]))

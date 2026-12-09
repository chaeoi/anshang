#!/usr/bin/env bash
set -euo pipefail

cd -- "$(dirname -- "$0")/.."
target=x86_64-w64-mingw32
object_dir=build/obj
portable_dir=build/Anshang
version=${1:-}

calver='^([2-9][0-9]{3})\.([1-9]|1[0-2])\.([1-9][0-9]{0,9})$'
if [[ -z "$version" ]]; then
    version=0.0.0
    if git rev-parse --verify --quiet HEAD >/dev/null; then
        while IFS= read -r tag; do
            if [[ "$tag" =~ $calver ]]; then
                version=$tag
                break
            fi
        done < <(git tag --points-at HEAD --sort=-version:refname)
    fi
fi

if [[ "$version" == 0.0.0 ]]; then
    year=0
    month=0
    sequence=0
elif [[ "$version" =~ $calver ]] && (( BASH_REMATCH[3] <= 4294967295 )); then
    year=${BASH_REMATCH[1]}
    month=${BASH_REMATCH[2]}
    sequence=${BASH_REMATCH[3]}
else
    printf 'Invalid version: %s\n' "$version" >&2
    exit 1
fi

sequence_high=$((sequence >> 16))
sequence_low=$((sequence & 65535))
mkdir -p "$object_dir" "$portable_dir/data"
cat > "$object_dir/version.h" <<VERSION
#define ANSHANG_VERSION "$version"
#define ANSHANG_FILE_VERSION $year,$month,$sequence_high,$sequence_low
VERSION
sed "s/@WINDOWS_VERSION@/$year.$month.$sequence_high.$sequence_low/" \
    assets/windows/app.manifest.in > "$object_dir/app.manifest"

sqlite_dir="$object_dir/sqlite"
python3 scripts/fetch_sqlite.py "$sqlite_dir"
"${target}-gcc" -O2 -D_WIN32_WINNT=0x0A00 -DSQLITE_THREADSAFE=0 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_TEMP_STORE=3 \
    -c "$sqlite_dir/sqlite3.c" -o "$object_dir/sqlite.o"

"${target}-windres" --codepage=65001 -I src -I assets/windows -I "$object_dir" \
    assets/windows/app.rc "$object_dir/app-res.o"
"${target}-g++" -std=c++17 -O2 -Wall -Wextra -Wpedantic -Wno-missing-field-initializers \
    -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0A00 \
    -I "$sqlite_dir" -municode -mwindows -static -s \
    src/main.cpp src/storage.cpp src/settings.cpp src/font.cpp src/painter.cpp \
    "$object_dir/app-res.o" "$object_dir/sqlite.o" \
    -o "$portable_dir/Anshang.exe" -lgdiplus -lgdi32 -lshell32 -lcomctl32

printf 'Built %s (%s)\n' "$portable_dir/Anshang.exe" "$version"

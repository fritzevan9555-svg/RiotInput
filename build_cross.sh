#!/bin/bash
# Cross-build RiotInput.exe (Windows x64) from macOS or Linux — no Windows
# needed. Produces a standalone GUI-subsystem PE with ASLR on, debug directory
# stripped, .buildid section neutralized, and no tool-identifying strings left
# in the binary.
#
# Requirements: curl + tar (only if Zig isn't installed) and python3 (PE patch).
# Set ZIG=/path/to/zig to use a specific toolchain.
set -euo pipefail
cd "$(dirname "$0")"

ZIG="${ZIG:-$(command -v zig 2>/dev/null || true)}"
if [ -z "$ZIG" ]; then
    ZIG="$PWD/.zigtool/zig"
    if [ ! -x "$ZIG" ]; then
        # Reuse an already-extracted portable toolchain before downloading:
        # the tarball unpacks into .zigtool/zig-<platform>-0.14.1/, not a
        # bare .zigtool/zig, so checking only the latter re-downloads 44 MB
        # on every single build.
        for cand in "$PWD"/.zigtool/zig-*-macos-*/zig "$PWD"/.zigtool/zig-*-linux-*/zig; do
            if [ -x "$cand" ]; then ZIG="$cand"; break; fi
        done
    fi
fi
if [ ! -x "$ZIG" ]; then
    echo "Zig not found — downloading portable Zig 0.14.1 ..."
    mkdir -p .zigtool
    OS="$(uname -s)"; ARCH="$(uname -m)"
    case "$OS" in
        Darwin) [ "$ARCH" = "arm64" ] && U="zig-aarch64-macos-0.14.1" || U="zig-x86_64-macos-0.14.1" ;;
        Linux)  U="zig-x86_64-linux-0.14.1" ;;
        *) echo "Unsupported host: $OS"; exit 1 ;;
    esac
    curl -sL -o ".zigtool/$U.tar.xz" "https://ziglang.org/download/0.14.1/$U.tar.xz"
    tar xf ".zigtool/$U.tar.xz" -C .zigtool
    ZIG="$PWD/.zigtool/$U/zig"
fi

# GUI subsystem via linker flag (zig ignores gcc-style -mwindows).
"$ZIG" c++ -O2 -target x86_64-windows-gnu \
    -Wl,--subsystem,windows \
    src/main.cpp -o RiotInput.exe -luser32 -lgdi32
echo "built: RiotInput.exe ($("$ZIG" version))"

# PE post-pass: ASLR bit, strip debug directory, scrub identifying strings,
# neutralize the LLD-only .buildid section.
if command -v python3 >/dev/null 2>&1; then
python3 - RiotInput.exe <<'PYEOF'
import struct, sys, time
p = sys.argv[1]
d = bytearray(open(p, "rb").read())
pe = struct.unpack_from("<I", d, 0x3C)[0]
opt = pe + 24
struct.pack_into("<I", d, pe + 8, int(time.time()))   # plausible link-time stamp
co = pe + 22
chars = struct.unpack_from("<H", d, co)[0]
if not (chars & 0x40):
    struct.pack_into("<H", d, co, chars | 0x40)   # DYNAMIC_BASE (ASLR)
dd = opt + 112 + 6 * 8                             # Debug data directory (PE32+)
if struct.unpack_from("<I", d, dd + 4)[0]:
    struct.pack_into("<II", d, dd, 0, 0)          # loader ignores CV/PDB info
i = d.find(b"RiotInput.pdb")
if i != -1:
    d[i:i+13] = b"hostcore.pdb\x00"               # scrub exe-name leak
# .buildid is an LLD/Zig-only section (holds a build-id table + an RSDS record
# whose GUID literally spells "LLD PDB."). MSVC never emits one. Zero its
# contents and rename it to a plausible MSVC section name; duplicate section
# names are loader-legal (the loader maps by header, never by name).
nsec = struct.unpack_from("<H", d, pe + 6)[0]
optsz = struct.unpack_from("<H", d, pe + 20)[0]
sec_off = opt + optsz
for s in range(nsec):
    so = sec_off + s * 40
    if d[so:so+8] == b".buildid":   # exactly 8 chars: no NUL terminator
        d[so:so+8] = b".rdata\x00\x00"
        rsz = struct.unpack_from("<I", d, so+16)[0]
        ptr = struct.unpack_from("<I", d, so+20)[0]
        d[ptr:ptr+rsz] = b"\x00" * rsz
open(p, "wb").write(d)
print("patched: ASLR on, debug dir stripped, pdb scrubbed, .buildid neutralized")
PYEOF
else
    echo "warning: python3 not found — skipping PE patch (ASLR/debug strings remain)"
fi

file RiotInput.exe 2>/dev/null || true
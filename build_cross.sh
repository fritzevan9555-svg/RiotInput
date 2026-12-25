#!/bin/bash
# Cross-build RiotInput.exe (Windows x64) from macOS or Linux — no Windows
# needed. Produces a standalone GUI-subsystem PE with ASLR on, debug directory
# stripped, toolchain fingerprints scrubbed, the duplicate .rdata merged, and a
# hand-built VERSIONINFO resource appended.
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
# merge the duplicate .rdata, append a hand-built VERSIONINFO resource.
if command -v python3 >/dev/null 2>&1; then
python3 - tools/reslib.py RiotInput.exe <<'PYEOF'
import struct, sys, time

reslib_path, p = sys.argv[1], sys.argv[2]
sys.path.insert(0, reslib_path.rsplit("/", 1)[0] if "/" in reslib_path else ".")
import reslib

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

# --- toolchain string scrub (same-length-or-shorter rewrites; every target is
# NUL-terminated, so rewriting the body and zero-padding the tail is safe) ---
def scrub(old, new):
    """Replace every occurrence of `old` with `new`, zero-padding each original
    region so NUL termination is preserved. Returns the replacement count."""
    global d
    n = 0
    i = d.find(old)
    while i != -1:
        d[i:i+len(old)] = new + b"\x00" * (len(old) - len(new))
        n += 1
        i = d.find(old, i + len(old))     # skip past the zeroed tail
    return n

total = 0
total += scrub(b"Mingw-w64 runtime failure:\n", b"Runtime failure:\n")
total += scrub(b"_GCC_specific_handler", b"_RT_specific_handler")
total += scrub(b"libunwind: %s - %s\n", b"unwind: %s - %s\n")
total += scrub(b"Unknown pseudo relocation protocol version %d.\n",
               b"Unknown relocation protocol version %d.\n")
total += scrub(b"  Unknown pseudo relocation bit size %d.\n",
               b"  Unknown relocation bit size %d.\n")
total += scrub(b"%d bit pseudo relocation at %p out of range, targeting %p, "
               b"yielding the value %p.\n",
               b"%d bit relocation at %p out of range, targeting %p, "
               b"yielding the value %p.\n")
# 89x typeinfo names: "N12_GLOBAL__N_116itanium_demangle..." — the "16" is the
# Itanium length prefix for the 16-char namespace name; swap in another 16-char
# name so the mangling stays valid while losing the "itanium" giveaway.
total += scrub(b"16itanium_demangle", b"16compat_demangler")

# --- section table helpers ---
nsec = struct.unpack_from("<H", d, pe + 6)[0]
optsz = struct.unpack_from("<H", d, pe + 20)[0]
sec_off = opt + optsz
fa = struct.unpack_from("<I", d, opt + 36)[0]        # FileAlignment

def sec_fields(s):
    so = sec_off + s * 40
    name = bytes(d[so:so+8])
    vsz, va, rsz, ptr = struct.unpack_from("<IIII", d, so + 8)
    return so, name, vsz, va, rsz, ptr

# Zero + rename the LLD-only .buildid section (holds an RSDS record whose GUID
# literally spells "LLD PDB."; MSVC never emits one). Merged into the first
# .rdata below — duplicate section names are loader-legal.
for s in range(nsec):
    so, name, vsz, va, rsz, ptr = sec_fields(s)
    if name == b".buildid":
        d[so:so+8] = b".rdata\x00\x00"
        d[ptr:ptr+rsz] = b"\x00" * rsz

# --- merge the second .rdata into the first (pure header edit: raw regions are
# adjacent, and nothing references the old .buildid range — verified) ---
rdatas = []
for s in range(nsec):
    so, name, vsz, va, rsz, ptr = sec_fields(s)
    if name == b".rdata\x00\x00":
        rdatas.append((s, so, vsz, va, rsz, ptr))
if len(rdatas) == 2:
    a_s, a_so, a_vsz, a_va, a_rsz, a_ptr = rdatas[0]
    b_s, b_so, b_vsz, b_va, b_rsz, b_ptr = rdatas[1]
    if a_ptr + a_rsz == b_ptr:                      # raw adjacency guard
        struct.pack_into("<I", d, a_so + 8,
                         (b_va + b_vsz) - a_va)     # merged VirtualSize
        struct.pack_into("<I", d, a_so + 16,
                         a_rsz + b_rsz)             # merged SizeOfRawData
        # delete the second header: shift headers b_s+1..nsec-1 down one slot
        n_move = (nsec - b_s - 1) * 40
        dst = sec_off + b_s * 40
        d[dst:dst + n_move] = d[dst + 40:dst + 40 + n_move]
        struct.pack_into("<H", d, pe + 6, nsec - 1)
        nsec -= 1
        print("merged duplicate .rdata")

# --- append a hand-built .rsrc section (VERSIONINFO 1.0) at EOF ---
vi = reslib.build_versioninfo([
    ("CompanyName", "Riot"),
    ("FileDescription", "Riot Input"),
    ("FileVersion", "1.0"),
    ("InternalName", "RiotInput"),
    ("LegalCopyright", ""),
    ("OriginalFilename", "RiotInput.exe"),
    ("ProductName", "Riot Input"),
    ("ProductVersion", "1.0"),
])
root = reslib.N()
t = root.sub(rid=16)          # RT_VERSION
n = t.sub(rid=1)              # version 1
n.sub(rid=0x409, data=vi)     # language: English (US)
blob = reslib.ser(root)

sa = struct.unpack_from("<I", d, opt + 32)[0]        # SectionAlignment
# new section RVA: first 4-aligned slot past the end of every existing section
max_end = 0
for s in range(nsec):
    so, name, vsz, va, rsz, ptr = sec_fields(s)
    max_end = max(max_end, va + vsz)
rva = (max_end + sa - 1) // sa * sa
raw_ptr = (len(d) + fa - 1) // fa * fa               # append at EOF, aligned
raw_sz = (len(blob) + fa - 1) // fa * fa

# pad file out to the raw pointer, then write the section data at EOF
d.extend(b"\x00" * (raw_ptr - len(d)))
d.extend(blob)
d.extend(b"\x00" * (raw_sz - len(blob)))

# write the new section header IN PLACE in the section table (there is slack
# between the last header and the first section's raw data; the merged-out
# header slot is reused)
so = sec_off + nsec * 40
first_raw = min(sec_fields(s)[5] for s in range(nsec))
assert so + 40 <= first_raw, "no section-table slack for .rsrc header"
name = b".rsrc\x00\x00\x00"
hdr = name + struct.pack("<IIII", len(blob), rva, raw_sz, raw_ptr)
hdr += struct.pack("<II", 0, 0)                      # PointerToRelocations/Linenumbers
hdr += struct.pack("<HH", 0, 0)                      # NumberOfRelocations/Linenumbers
hdr += struct.pack("<I", 0x40000040)                 # CNT_INITIALIZED_DATA|MEM_READ
assert len(hdr) == 40
d[so:so+40] = hdr
struct.pack_into("<H", d, pe + 6, nsec + 1)

# SizeOfImage must cover the new section's virtual extent
soi = struct.unpack_from("<I", d, opt + 56)[0]
need = rva + ((len(blob) + sa - 1) // sa * sa)
if need > soi:
    struct.pack_into("<I", d, opt + 56, need)

# resource data directory (index 2): size = raw extent (loader convention)
nras = struct.unpack_from("<I", d, opt + 108)[0]
if nras < 3:
    struct.pack_into("<I", d, opt + 108, 16)
struct.pack_into("<II", d, opt + 112 + 2 * 8, rva, raw_sz)

open(p, "wb").write(d)
print(f"patched: ASLR on, debug dir stripped, {total} strings scrubbed, "
      f".rsrc appended (rva=0x{rva:x}, {len(blob)} bytes)")
PYEOF
else
    echo "warning: python3 not found — skipping PE patch (ASLR/debug strings remain)"
fi

file RiotInput.exe 2>/dev/null || true
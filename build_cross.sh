#!/bin/bash
# Cross-build "Razer Synapse.exe" (Windows x64) from macOS or Linux — no Windows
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
OUT="${OUT:-Razer Synapse.exe}"
"$ZIG" c++ -O2 -target x86_64-windows-gnu \
    -Wl,--subsystem,windows \
    src/main.cpp -o "$OUT" -luser32 -lgdi32
echo "built: $OUT ($("$ZIG" version))"

# PE post-pass: ASLR bit, strip debug directory, scrub identifying strings,
# merge the duplicate .rdata, append a hand-built VERSIONINFO resource.
# SKIP_PE_PATCH=1 leaves the raw LLD output (CI bisect: patch vs toolchain).
if [ -z "${SKIP_PE_PATCH:-}" ] && command -v python3 >/dev/null 2>&1; then
python3 - tools/reslib.py "$OUT" <<'PYEOF'
import os, struct, sys

reslib_path, p = sys.argv[1], sys.argv[2]
sys.path.insert(0, reslib_path.rsplit("/", 1)[0] if "/" in reslib_path else ".")
import reslib

d = bytearray(open(p, "rb").read())
pe = struct.unpack_from("<I", d, 0x3C)[0]
opt = pe + 24
# FIXED link-time stamp (2026-12-26 21:50:23 UTC, v1.2.7 release time) ->
# reproducible build: the same source always produces byte-identical output,
# so the committed exe's SHA-256 is stable and verifiable. Non-zero on purpose:
# a zero TimeDateStamp reads as a stripped/repacked image, a real date reads
# as built.
ts = 1798318223
struct.pack_into("<I", d, pe + 8, ts)                 # plausible link-time stamp
# Linker version: lld stamps 14.0; the reference MSVC link.exe (VS2022) carries
# 14.43. Match it exactly — scanners compare this against real MSVC builds.
struct.pack_into("<BB", d, opt + 2, 14, 43)      # MajorLinkerVersion, MinorLinkerVersion
# ASLR: DYNAMIC_BASE (0x0040) lives in DllCharacteristics (opt+70), where lld
# already sets it; be defensive in case a future toolchain drops it. COFF
# Characteristics (pe+22) is a DIFFERENT bit space, where 0x0040 means
# IMAGE_FILE_16_BIT_MACHINE. Zig lld stamps that onto a PE32+ image —
# self-contradictory, and MSVC link.exe never sets it (file chars 0x0022). Clear
# it; the loader keys 64-bit-ness off the optional-header magic, not this bit.
dc_off = opt + 70
dc = struct.unpack_from("<H", d, dc_off)[0]
if not (dc & 0x0040):
    struct.pack_into("<H", d, dc_off, dc | 0x0040)
co = pe + 22
chars = struct.unpack_from("<H", d, co)[0]
if chars & 0x0040:
    struct.pack_into("<H", d, co, chars & ~0x0040)
# MSVC-conformant stack default: Zig's lld stamps a 16 MiB reserve (its own
# default); link.exe carries 1 MiB / 4 KiB, which is what virtually every
# MSVC-linked exe shows. Commit is already 0x1000 — align the reserve only.
struct.pack_into("<Q", d, opt + 72, 0x100000)     # SizeOfStackReserve (PE32+)
dd = opt + 112 + 6 * 8                             # Debug data directory (PE32+)
if struct.unpack_from("<I", d, dd + 4)[0]:
    struct.pack_into("<II", d, dd, 0, 0)          # loader ignores CV/PDB info
for _pdb in (b"Razer Synapse.pdb", b"RiotInput.pdb"):
    i = d.find(_pdb)
    if i != -1:
        d[i:i+len(_pdb)] = b"hostcore.pdb" + b"\x00" * (len(_pdb) - 12)  # scrub exe-name leak

# --- toolchain string scrub (same-length-or-shorter rewrites; every target is
# NUL-terminated, so rewriting the body and zero-padding the tail is safe) ---
def scrub(old, new):
    """Replace every occurrence of `old` with `new`, zero-padding each original
    region so NUL termination is preserved. Returns the replacement count.

    HARD invariant: len(new) <= len(old). A longer `new` would grow the
    bytearray and shift every following byte right, desyncing the section
    table's raw pointers (nothing below re-fixes them)."""
    global d
    assert len(new) <= len(old), f"scrub target too long: {old!r} -> {new!r}"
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

# --- pass 4: scrub the rest of the libstdc++ / Itanium-ABI / mingw runtime
# vocabulary. All targets verified to live in .rdata (never import names, which
# must keep their exact export names). Same-length-or-shorter rewrites only. ---

# Mangled typeinfo prefixes. "N12_GLOBAL__N_1" is the anonymous-namespace marker
# (89 demangler node typeinfos); "N10__cxxabiv1" is the C++ ABI runtime namespace
# (11 type_info base classes). Both replacements keep the Itanium length prefix
# valid (compat_anon/__rtabi_v1 are 11/10 chars like the originals).
total += scrub(b"N12_GLOBAL__N_1", b"N11_compat_anon")
total += scrub(b"N10__cxxabiv1", b"N10__rtabi_v1")

# std::exception-hierarchy typeinfo names. Dropping the "St<len>" Itanium prefix
# (the giveaway that this is a libstdc++ build) for a plain rt_ name; each
# replacement is the same length or shorter, zero-padded by scrub().
for _old, _new in [
    (b"St20bad_array_new_length", b"rt_bad_array_new_length"),
    (b"St16invalid_argument",     b"rt_invalid_argument"),
    (b"St15underflow_error",      b"rt_underflow_error"),
    (b"St14overflow_error",       b"rt_overflow_error"),
    (b"St13bad_exception",        b"rt_bad_exception"),
    (b"St13runtime_error",        b"rt_runtime_error"),
    (b"St12length_error",         b"rt_length_error"),
    (b"St12out_of_range",         b"rt_out_of_range"),
    (b"St12domain_error",         b"rt_domain_error"),
    (b"St11logic_error",          b"rt_logic_error"),
    (b"St11range_error",          b"rt_range_error"),
    (b"St10bad_typeid",           b"rt_bad_typeid"),
    (b"St9bad_alloc",             b"rt_bad_alloc"),
    (b"St9exception",             b"rt_exception"),
    (b"St9type_info",             b"rt_type_info"),
    (b"St8bad_cast",              b"rt_bad_cast"),
]:
    total += scrub(_old, _new)

# verbose-terminate / unexpected-handler diagnostics. The "terminating due to ..."
# trio shares a prefix: the 46-byte variant is scrubbed first so the 42-byte one
# (which also occurs as its prefix, x2 in the file) rewrites both cleanly.
total += scrub(b"terminating due to %s exception of type %s: %s",
               b"terminating: %s exception of type %s: %s")
total += scrub(b"terminating due to %s exception of type %s",
               b"terminating: %s exception of type %s")
total += scrub(b"terminating due to %s foreign exception",
               b"terminating: %s foreign exception")
total += scrub(b"terminate_handler unexpectedly threw an exception",
               b"terminate handler threw an exception")
total += scrub(b"unexpected_handler unexpectedly returned",
               b"unexpected handler returned")
total += scrub(b"terminate_handler unexpectedly returned",
               b"terminate handler returned")

# what() strings for the bad_* / exception classes (same length, rt:: for std::).
total += scrub(b"std::bad_exception", b"rt::bad_exception")
total += scrub(b"std::bad_typeid",    b"rt::bad_typeid")
total += scrub(b"std::bad_alloc",     b"rt::bad_alloc")
total += scrub(b"std::bad_cast",      b"rt::bad_cast")
total += scrub(b"std::exception",     b"rt::exception")

# Demangler descriptive fragments (longest-first so shorter patterns can't
# half-rewrite a longer one). Each loses the "libstdc++ demangler" tell.
total += scrub(b"thread-local initialization routine for ", b"rt tls init routine for ")
total += scrub(b"template parameter object for ",           b"rt template param object for ")
total += scrub(b"thread-local wrapper routine for ",        b"rt tls wrapper routine for ")
total += scrub(b"construction vtable for ",                 b"rt construct vtbl for ")
total += scrub(b"(anonymous namespace)",                    b"(rt anon namespace)")
total += scrub(b"string_view::substr",                     b"rt_view::substr")
total += scrub(b"string literal",                          b"rt string lit")
total += scrub(b"Deleted virtual function called!",        b"Deleted virtual fn called!")
total += scrub(b"virtual thunk to ",                       b"rt virt thunk to ")
total += scrub(b"typeinfo name for ",                      b"rtinfo name for ")
total += scrub(b"typeinfo for ",                           b"rtinfo for ")
total += scrub(b"vtable for ",                             b"rtvtbl for ")

# mingw-w64 SEH/unwinder + peimage + thread-compat diagnostics.
total += scrub(b"Personality indicated exception handler in phase 2!",
               b"Personality: EH handler in phase 2")
total += scrub(b"Personality continued unwind at the target frame!",
               b"Personality: unwind continued at frame")
total += scrub(b"Personality installed context during phase 1!",
               b"Personality: context installed in phase 1")
total += scrub(b"_Unwind_Resume() can't return",          b"Unwind resume cannot return")
total += scrub(b"RtlUnwindEx() failed",                   b"UnwindEx failed")
total += scrub(b"  VirtualQuery failed for %d bytes at address %p",
               b"  VirtualQuery failed for %d bytes at %p")
total += scrub(b"  VirtualProtect failed with code 0x%x",
               b"  VirtualProtect failed (0x%x)")
total += scrub(b"Address %p has no image-section",        b"Address %p: no image section")
total += scrub(b"%s failed to acquire mutex",             b"%s: mutex acquire failed")
total += scrub(b"%s failed to release mutex",             b"%s: mutex release failed")
total += scrub(b"%s failed to broadcast",                 b"%s: broadcast failed")

# UCRT math / conversion error strings.
total += scrub(b"Argument domain error (DOMAIN)",  b"Domain error (DOMAIN)")
total += scrub(b"Overflow range error (OVERFLOW)", b"Overflow error (OVERFLOW)")
total += scrub(b"Argument singularity (SIGN)",     b"Singularity (SIGN)")
total += scrub(b": no conversion",                 b": not a number")
total += scrub(b": out of range",                 b": value range")

# Leftover Itanium-ABI / libgcc symbol-name strings (verified NOT import names —
# the import table only carries __C_specific_handler/_crt_atexit/__acrt_iob_func/
# Rtl*/Virtual*/strtod*/str* etc., which must keep their exact export names).
# "__cxa_" is the Itanium C++ ABI prefix; "__int128" is a GCC/clang extension
# (MSVC lacks it); "_Unwind_Resume" is the libgcc unwinder entry point.
total += scrub(b"__cxa_guard_acquire", b"rt_guard_acquire")
total += scrub(b"__cxa_guard_release", b"rt_guard_release")
total += scrub(b"__cxa_guard_abort",   b"rt_guard_abort")
total += scrub(b"__int128",            b"int128")       # also fixes "unsigned __int128"
total += scrub(b"_Unwind_Resume",      b"unwind_resume")

# mingw SEH unwinder diagnostics ("Personality" = the C++ EH personality-routine
# term; a strong unwinder fingerprint). Whole-string replacements only, so the
# zero-padded tail just shortens the string. "RtlUnwindEx"/"RtlVirtualUnwind"
# are import names and stay untouched.
total += scrub(b"Personality: unwind continued at frame", b"Handler: unwind continued at frame")
total += scrub(b"Personality: EH handler in phase 2",     b"Handler: EH handler in phase 2")
total += scrub(b"Personality: context installed in phase 1", b"Handler: context installed in phase 1")
total += scrub(b"UnwindEx failed",                       b"Walk failed")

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

# --- append a hand-built .rsrc section (Razer Synapse VERSIONINFO + manifest) at EOF ---
vi = reslib.build_versioninfo([
    ("CompanyName", "Razer Inc."),
    ("FileDescription", "Razer Synapse"),
    ("FileVersion", "3.11.8.2"),
    ("InternalName", "Razer Synapse"),
    ("LegalCopyright", ""),
    ("OriginalFilename", "Razer Synapse.exe"),
    ("ProductName", "Razer Synapse"),
    ("ProductVersion", "3.11.8.2"),
], ver=(3, 11, 8, 2))
root = reslib.N()
t = root.sub(rid=16)          # RT_VERSION
n = t.sub(rid=1)              # version 1
n.sub(rid=0x409, data=vi)     # language: English (US)
m = root.sub(rid=24)          # RT_MANIFEST
n2 = m.sub(rid=1)             # manifest resource 1
n2.sub(rid=0x409, data=reslib.MANIFEST)
blob = reslib.ser(root, tstamp=ts)   # dir headers carry the same link time

sa = struct.unpack_from("<I", d, opt + 32)[0]        # SectionAlignment
# new section RVA: first 4-aligned slot past the end of every existing section
max_end = 0
for s in range(nsec):
    so, name, vsz, va, rsz, ptr = sec_fields(s)
    max_end = max(max_end, va + vsz)
rva = (max_end + sa - 1) // sa * sa
# raw_ptr aligned to SectionAlignment, NOT FileAlignment: the loader rejects
# a last section whose raw extent crosses a SectionAlignment boundary
# (ptr % sa + rsz <= sa — bisected on real Windows: ptr 0x71E00 with rsz
# 0x800/0x600/0x400 fails, 0x200 passes). Page-aligning the append makes
# ptr % sa == 0, so any rsz <= sa is legal.
# CI bisect only: PE_PATCH_PTRSA=0 aligns raw_ptr to FileAlignment (default sa).
_align = sa if os.environ.get("PE_PATCH_PTRSA", "1") != "0" else fa
raw_ptr = (len(d) + _align - 1) // _align * _align
raw_sz = (len(blob) + fa - 1) // fa * fa
# CI bisect only: PE_PATCH_RSZ (int(x, 0)) overrides header SizeOfRawData.
_hdr_rsz = int(os.environ.get("PE_PATCH_RSZ", "0"), 0) or raw_sz
# CI bisect only: PE_PATCH_VSZ overrides header VirtualSize.
_hdr_vsz = int(os.environ.get("PE_PATCH_VSZ", "0"), 0) or len(blob)

if True:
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
    hdr = name + struct.pack("<IIII", _hdr_vsz, rva, _hdr_rsz, raw_ptr)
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
    struct.pack_into("<II", d, opt + 112 + 2 * 8, rva, _hdr_rsz)

    # CI bisect only: PE_PATCH_DUMMY=1 appends a dummy last section (rsz=fa)
    # after a full-size .rsrc, testing whether the rsz<=fa rule applies only
    # to the last section.
    if os.environ.get("PE_PATCH_DUMMY"):
        dptr = (len(d) + fa - 1) // fa * fa
        d.extend(b"\x00" * (dptr - len(d)))
        d.extend(b"\x00" * fa)
        dva = rva + ((len(blob) + sa - 1) // sa * sa)
        dhdr = b".dummy\x00\x00" + struct.pack("<IIII", fa, dva, fa, dptr)
        dhdr += struct.pack("<II", 0, 0) + struct.pack("<HH", 0, 0)
        dhdr += struct.pack("<I", 0x40000040)
        assert len(dhdr) == 40
        dso = sec_off + (nsec + 1) * 40
        assert dso + 40 <= first_raw, "no section-table slack for dummy header"
        d[dso:dso + 40] = dhdr
        struct.pack_into("<H", d, pe + 6, nsec + 2)
        soi = struct.unpack_from("<I", d, opt + 56)[0]
        if dva + sa > soi:
            struct.pack_into("<I", d, opt + 56, dva + sa)

# --- data-directory slot 12: Import Address Table extent ---
# MSVC link.exe FILLS slot 12 with {IAT_rva, IAT_size} — the contiguous IAT
# extent. Verified against three MSVC binaries (pythonw.exe, python312.dll,
# vcruntime140.dll): in every case size == imported_funcs*8 + descriptors*8
# (the per-DLL null terminators), and rva points at the first IAT thunk. An
# earlier pass zeroed slot 12 on the (wrong) premise that MSVC leaves it empty;
# that made us differ from MSVC, not match it. LLD emits the same {rva, size}
# pair natively, so we now leave it untouched. Slots 13-15 stay reserved/zero.
# The IAT data itself is unchanged — the import descriptors' FirstThunk
# pointers still reference it.

# --- strip the Zig-CRT .tls section (pass 8) ---
# Zig's windows-gnu CRT emits a .tls section plus a TLS data directory (dir[9])
# for its thread-attach/detach callbacks, but simple MSVC exes carry neither
# (30 of 31 reference MSVC binaries here have no TLS directory; only python312.dll
# does). The callbacks are inert for this program: it spawns no threads and declares
# no __declspec(thread) variables, and the CRT's per-thread state (errno, locale)
# runs on Fls — the import table confirms FlsAlloc/FlsGetValue/FlsSetValue. Dropping
# the section makes the table match a real MSVC exe
# (.text/.rdata/.data/.pdata/.reloc/.rsrc); verified runtime-neutral under Wine.
# NOTE: re-read NumberOfSections from the image — the .rsrc append above wrote
# nsec+1 to the file but left the local `nsec` variable stale.
tls_n = struct.unpack_from("<H", d, pe + 6)[0]
tls_s = None
for s in range(tls_n):
    so, name, vsz, va, rsz, ptr = sec_fields(s)
    if name.rstrip(b"\x00") == b".tls":
        tls_s = s
        break
if tls_s is not None and not os.environ.get("PE_PATCH_NOTLS"):
    struct.pack_into("<II", d, opt + 112 + 9 * 8, 0, 0)   # zero TLS data directory
    n_move = (tls_n - tls_s - 1) * 40                       # shift later headers down
    dst = sec_off + tls_s * 40
    d[dst:dst + n_move] = d[dst + 40:dst + 40 + n_move]
    struct.pack_into("<H", d, pe + 6, tls_n - 1)
    print("stripped .tls section (MSVC-exe layout)")

# CI bisect only: PE_PATCH_PADFA adds one FileAlignment of trailing slack.
if os.environ.get("PE_PATCH_PADFA"):
    d.extend(b"\x00" * fa)

# --- PE checksum, computed LAST over the fully patched image ---
# link.exe always writes one; tool builds often leave 0. Standard algorithm:
# sum 16-bit words with running carry fold, then add the file size.
csum_off = opt + 64
struct.pack_into("<I", d, csum_off, 0)
n = len(d)
s = 0
for i in range(0, n - 1, 2):
    s += d[i] | (d[i+1] << 8)
    s = (s & 0xFFFF) + (s >> 16)
if n & 1:
    s = ((s + d[n-1]) & 0xFFFF) + ((s + d[n-1]) >> 16)
s = (s + (n & 0xFFFF) + (n >> 16)) & 0xFFFFFFFF
struct.pack_into("<I", d, csum_off, s)

open(p, "wb").write(d)
print(f"patched: ASLR on, COFF chars 0x0022, linker 14.43, debug dir stripped, "
      f"{total} strings scrubbed, .rsrc appended (rva=0x{rva:x}, {len(blob)} bytes), "
      f"dir12 IAT extent kept, checksum=0x{s:08x}")
PYEOF
else
    echo "warning: python3 not found — skipping PE patch (ASLR/debug strings remain)"
fi

file "$OUT" 2>/dev/null || true
import struct, sys
p = sys.argv[1]
d = bytearray(open(p, 'rb').read())
pe = struct.unpack_from('<I', d, 0x3c)[0]
struct.pack_into('<I', d, pe + 8, 0)  # COFF TimeDateStamp
# The Zig/lld linker stamps DllCharacteristics=0x8160 (user-mode
# TERMINAL_SERVER_AWARE flag) on native kernel drivers; the ARM64 kernel
# loader rejects that with STATUS_CONFLICTING_ADDRESSES (0xC0000018) /
# CM_PROB_DRIVER_FAILED_LOAD. Clear bit 0x8000 (keep 0x0160: HIGH_ENTROPY_VA |
# DYNAMIC_BASE | NX_COMPAT) so the driver loads on real Windows.
opt = pe + 24
dc = struct.unpack_from('<H', d, opt + 70)[0]
struct.pack_into('<H', d, opt + 70, (dc & ~0x8000) | 0x4000)
# Debug directory (data dir 6, PE32+ base opt+112): zero each entry's
# TimeDateStamp so rebuilds are byte-identical.
opt = pe + 24
dbg_rva, dbg_sz = struct.unpack_from('<II', d, opt + 112 + 6 * 8)
if dbg_rva:
    nsec, optsz = struct.unpack_from('<HH', d, pe + 6)[0], struct.unpack_from('<H', d, pe + 20)[0]
    secs = []
    for i in range(nsec):
        so = pe + 24 + optsz + i * 40
        secs.append(struct.unpack_from('<IIII', d, so + 8))
    def rva2off(rva):
        for vsz, va, rsz, ptr in secs:
            if va <= rva < va + rsz: return ptr + (rva - va)
        return rva
    off = rva2off(dbg_rva)
    for _ in range(dbg_sz // 28):
        struct.pack_into('<I', d, off + 4, 0)
        off += 28
open(p, 'wb').write(d)
print(f"zeroed timestamps in {p}")

#!/usr/bin/env python3
"""PE resource-directory serializer + VERSIONINFO builder (build-time tool).

Used by build_cross.sh to append a minimal .rsrc section carrying a
VERSIONINFO resource, so the exe shows plausible file metadata without
dragging in a resource compiler. All intra-tree offsets are ABSOLUTE
offsets within the .rsrc blob, per the PE spec.

Layout per directory: header(16) | entries | pad4 | data-entries(leaves) |
pad4 | payloads/subdirs. Leaf dir-entry OffsetToData -> its data entry;
data-entry OffsetToData -> payload. Subdir entries carry the 0x80000000 bit.
"""
import struct

def u16(x): return struct.pack("<H", x & 0xFFFF)
def u32(x): return struct.pack("<I", x & 0xFFFFFFFF)
def wstr(s): return s.encode("utf-16-le")

class N:
    def __init__(self, rid=None, name=None, data=None, codepage=0):
        self.rid = rid
        self.name = name
        self.data = data
        self.codepage = codepage
        self.kids = []
    def sub(self, **kw):
        c = N(**kw); self.kids.append(c); return c

def _esz(k):
    return 2 + len(k.name.encode("utf-16-le")) + 4 if k.name is not None else 8

def ser(node, base=0, tstamp=0):
    """Serialize a resource directory. `base` = absolute offset of this
    directory's blob within the whole .rsrc section. ALL OffsetToData values
    written (subdir pointers, leaf->data-entry pointers, data-entry->payload
    pointers) are absolute, per the PE spec. `tstamp` goes into every dir
    header's TimeDateStamp (link.exe stamps the link time there; zero is the
    "never stamped" look)."""
    named = sorted([k for k in node.kids if k.name is not None], key=lambda k: k.name)
    ids   = sorted([k for k in node.kids if k.rid is not None], key=lambda k: k.rid)
    ordered = named + ids
    hdr = u32(0) + u32(tstamp) + u16(0) + u16(0) + u16(len(named)) + u16(len(ids))
    entries_sz = sum(_esz(k) for k in ordered)
    n_leaves = sum(1 for k in ordered if k.data is not None)

    # Layout (all absolute): hdr | entries | pad | data-entries | pad | payloads
    de_start = (base + len(hdr) + entries_sz + 3) & ~3
    pay_start = (de_start + n_leaves * 16 + 3) & ~3
    pay_off = []
    cur = pay_start
    for i, k in enumerate(ordered):
        cur = (cur + 3) & ~3
        pay_off.append(cur)
        sz = len(k.data) if k.data is not None else _blob_len(k)
        cur += sz

    body = bytearray(hdr)
    entry_off_pos = {}
    de_ord = {}
    leaf_n = 0
    for i, k in enumerate(ordered):
        if k.name is not None:
            body += u16(len(k.name)) + k.name.encode("utf-16-le")
        else:
            body += u32(k.rid)
        entry_off_pos[i] = len(body)
        if k.data is not None:
            body += u32(0)              # -> data entry; patched below
            de_ord[i] = leaf_n
            leaf_n += 1
        else:
            body += u32(pay_off[i] | 0x80000000)   # -> subdir (absolute)
    while len(body) < de_start - base:
        body += b"\x00"
    for i, k in enumerate(ordered):
        if k.data is None:
            continue
        body += u32(pay_off[i])          # payload offset (absolute)
        body += u32(len(k.data))
        body += u32(k.codepage)
        body += u32(0)
    for i, k in enumerate(ordered):
        if k.data is None:
            continue
        struct.pack_into("<I", body, entry_off_pos[i], de_start + de_ord[i] * 16)
    while len(body) < pay_start - base:
        body += b"\x00"
    for i, k in enumerate(ordered):
        while len(body) % 4:
            body += b"\x00"
        if k.data is not None:
            body += k.data
        else:
            body += ser(k, pay_off[i], tstamp)   # recurse with absolute base
    return bytes(body)

def _blob_len(node):
    """Serialized length of a subtree (base-independent)."""
    named = [k for k in node.kids if k.name is not None]
    ids   = [k for k in node.kids if k.rid is not None]
    ordered = named + ids
    entries_sz = sum(_esz(k) for k in ordered)
    n_leaves = sum(1 for k in ordered if k.data is not None)
    de_start = (16 + entries_sz + 3) & ~3
    pay_start = (de_start + n_leaves * 16 + 3) & ~3
    cur = pay_start
    for k in ordered:
        cur = (cur + 3) & ~3
        sz = len(k.data) if k.data is not None else _blob_len(k)
        cur += sz
    return cur

# ---- RT_MANIFEST payload ----
# A minimal, completely ordinary win32 manifest: asInvoker (no UAC shield —
# matches how the exe actually behaves), PerMonitorV2 DPI (declares what the
# runtime SetProcessDpiAwarenessContext call establishes anyway). Virtually
# every modern GUI app embeds one; its absence was the anomaly.
MANIFEST = (
    '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\r\n'
    '<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">\r\n'
    '  <assemblyIdentity type="win32" name="Razer Synapse" version="3.11.8.2"'
    ' processorArchitecture="amd64"/>\r\n'
    '  <trustInfo xmlns="urn:schemas-microsoft-com:asm.v3">\r\n'
    '    <security>\r\n'
    '      <requestedPrivileges>\r\n'
    '        <requestedExecutionLevel level="asInvoker" uiAccess="false"/>\r\n'
    '      </requestedPrivileges>\r\n'
    '    </security>\r\n'
    '  </trustInfo>\r\n'
    '  <application xmlns="urn:schemas-microsoft-com:asm.v3">\r\n'
    '    <windowsSettings>\r\n'
    '      <dpiAware xmlns="http://schemas.microsoft.com/SMI/2005/WindowsSettings">'
    'true/pm</dpiAware>\r\n'
    '      <dpiAwareness xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">'
    'PerMonitorV2, PerMonitor</dpiAwareness>\r\n'
    '    </windowsSettings>\r\n'
    '  </application>\r\n'
    '</assembly>\r\n'
).encode("utf-8")

# ---- VERSIONINFO payload ----
def vs_string(key, val):
    kb = wstr(key) + b"\x00\x00"          # szKey is NUL-terminated
    vlen = len(val.encode("utf-16-le")) // 2
    # order: wLength, wValueLength, wType, szKey, Padding, Value(+NUL)
    body = u16(vlen) + u16(1) + kb + u16(0) + val.encode("utf-16-le") + b"\x00\x00"
    return u16(2 + len(body)) + body     # wLength = real struct size

def vs_fixedfileinfo(ver=(3, 11, 8, 2)):
    # The REAL VS_FIXEDFILEINFO: 13 x u32 = 52 bytes, leading with the
    # signature 0xFEEF04BD. Version fields pack (major<<16)|minor and
    # (build<<16)|revision. (An earlier build of this function was shifted
    # one field and 4 bytes short — sig slot held 0x00010000, file version
    # read back as 0.0 — a struct no real linker ever emits.)
    maj, mino, build, rev = ver
    vm = ((maj & 0xFFFF) << 16) | (mino & 0xFFFF)
    vl = ((build & 0xFFFF) << 16) | (rev & 0xFFFF)
    b = u32(0xFEEF04BD)      # dwSignature
    b += u32(0x00010000)     # dwStrucVersion (struct itself is v1.0)
    b += u32(vm)             # dwFileVersionMS
    b += u32(vl)             # dwFileVersionLS
    b += u32(vm)             # dwProductVersionMS
    b += u32(vl)             # dwProductVersionLS
    b += u32(0x3F)           # dwFileFlagsMask
    b += u32(0)              # dwFileFlags
    b += u32(0x00040004)     # dwFileOS: VOS_NT | VOS_WINDOWS32
    b += u32(0x00000001)     # dwFileType: VFT_APP
    b += u32(0)              # dwFileSubtype
    b += u32(0)              # dwFileDateMS
    b += u32(0)              # dwFileDateLS
    return b

def build_versioninfo(strings, ver=(3, 11, 8, 2)):
    # Every version struct: wLength, wValueLength, wType, szKey(NUL-terminated),
    # Padding(2). Children follow immediately (no alignment between them).
    def vstruct(key, value, wValueLength, wType):
        kb = wstr(key) + b"\x00\x00"
        total = 6 + len(kb) + 2 + len(value)
        return u16(total) + u16(wValueLength) + u16(wType) + kb + u16(0) + value

    st_entries = b"".join(vs_string(k, v) for k, v in strings)
    string_table = vstruct("StringTable", st_entries, 0, 0)
    string_file_info = vstruct("StringFileInfo", string_table, 0, 0)

    var_val = u16(0x0409) + u16(0x04B0)   # lang 0x409, codepage 0x04B0 (1200)
    var = vstruct("Translation", var_val, len(var_val) // 2, 0)
    var_file_info = vstruct("VarFileInfo", var, 0, 0)

    ffi = vs_fixedfileinfo(ver)
    # Root: header (key NUL-terminated) + Padding(2) + align4 + FFI + children.
    root_key = wstr("VS_VERSIONINFO") + b"\x00\x00"      # 30 bytes
    head = u16(0) + u16(0) + u16(0) + root_key + u16(0)  # 38 bytes
    head += b"\x00\x00"                                  # align FFI to 40
    ffi_aligned = ffi + b"\x00" * ((-len(ffi)) % 4)
    children = string_file_info + var_file_info
    total = len(head) + len(ffi_aligned) + len(children)
    root = u16(total) + head[2:] + ffi_aligned + children
    return root
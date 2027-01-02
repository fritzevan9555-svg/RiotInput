#!/bin/sh
# Build driver/RazerSynapseHid.sys with Zig + the WDK NuGet packages.
#   ./driver/build_driver.sh <wdk-x64-dir> <sdk-headers-dir>
# <wdk-x64-dir>  = extracted Microsoft.Windows.WDK.x64 10.0.26100.3323
# <sdk-headers-dir> = extracted Microsoft.Windows.SDK.cpp 10.0.26100.3323
# Verified: zig 0.14.1 x86_64-windows-msvc, native subsystem, entry
# FxDriverEntry, imports WDFLDR.SYS + ntoskrnl.exe. Sign with signtool in
# test-signing mode (bcdedit /set TESTSIGNING ON) before loading.
set -e
WDK="$1"; SDK="$2"
ROOT="$(dirname "$0")/.."
ZIG="${ZIG:-$ROOT/.zigtool/zig-aarch64-macos-0.14.1/zig}"
PYTHON="${PYTHON:-python3}"
L="$WDK/c/Lib/10.0.26100.0/km/x64"
W="$WDK/c/Lib/wdf/kmdf/x64/1.15"
"$ZIG" cc -target x86_64-windows-msvc -c "$ROOT/driver/RazerSynapseHid.c" \
    -o "$ROOT/driver/RazerSynapseHid.obj" -Wno-everything \
    ${VHID_DEBUG:+-DVHID_DEBUG} -DNTDDI_VERSION=0x0A00000C -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 \
    -D_WIN64 -D_WIN32=100 \
    -I"$WDK/c/Include/10.0.26100.0/km" \
    -I"$WDK/c/Include/10.0.26100.0/km/crt" \
    -I"$SDK/c/Include/10.0.26100.0/shared" \
    -I"$SDK/c/Include/10.0.26100.0/um" \
    -I"$SDK/c/Include/10.0.26100.0/ucrt" \
    -I"$WDK/c/Include/wdf/kmdf/1.15"
"$ZIG" cc -target x86_64-windows-msvc -nostdlib -Wl,--subsystem,native \
    -Wl,--entry,FxDriverEntry "$ROOT/driver/RazerSynapseHid.obj" \
    "$W/wdfdriverentry.lib" "$W/wdfldr.lib" "$L/vhfkm.lib" \
    "$L/ntoskrnl.lib" "$L/hal.lib" "$L/BufferOverflowK.lib" \
    -o "$ROOT/driver/RazerSynapseHid.sys"
"$PYTHON" "$ROOT/driver/fix_timestamp.py" "$ROOT/driver/RazerSynapseHid.sys"
echo "built $ROOT/driver/RazerSynapseHid.sys"

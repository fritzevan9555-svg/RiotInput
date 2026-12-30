// test_hid.cpp — x64 host smoke test for the RazerSynapseHid driver.
// Opens \\.\RazerSynapseHid, submits one [buttons, dx, dy] report via
// IOCTL_VHID_SUBMIT (0x00222000), and exits 0 only if the round-trip works.
// Run in CI after pnputil install (see .github/workflows/driver-x64.yml).
#include <windows.h>
#include <stdio.h>

int main() {
    HANDLE h = CreateFileW(L"\\\\.\\RazerSynapseHid", GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           0, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        printf("FAIL: CreateFile(\\\\.\\RazerSynapseHid) gle=%lu\n",
               (unsigned long)GetLastError());
        return 1;
    }
    // VhfReadReportSubmit can spin until the VHF child device has
    // finished starting (hidclass/mouclass bound); settle first, retry.
    Sleep(5000);
    unsigned char rep[3] = {1, 3, 0}; // left button down, dx=3, dy=0
    unsigned char out[3] = {};
    DWORD ret = 0;
    BOOL ok = FALSE;
    for (int attempt = 0; attempt < 5 && (!ok || ret != 3); ++attempt) {
        ok = DeviceIoControl(h, 0x00222000u, rep, sizeof(rep), out, sizeof(out),
                             &ret, nullptr);
        if (!ok || ret != 3) Sleep(2000);
    }
    if (!ok || ret != 3) {
        printf("FAIL: DeviceIoControl ok=%d ret=%lu gle=%lu\n", (int)ok,
               (unsigned long)ret, (unsigned long)GetLastError());
        CloseHandle(h);
        return 1;
    }
    unsigned char up[3] = {0, 0, 0}; // release
    DeviceIoControl(h, 0x00222000u, up, sizeof(up), out, sizeof(out), &ret, nullptr);
    CloseHandle(h);
    printf("PASS: IOCTL_VHID_SUBMIT round-trip ok (ret=3)\n");
    return 0;
}

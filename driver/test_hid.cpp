// test_hid.cpp — x64 host smoke test for the RazerSynapseHid driver.
// Opens \\.\RazerSynapseHid and submits one [buttons, dx, dy] report via
// IOCTL_VHID_SUBMIT (0x00222000) using an OVERLAPPED DeviceIoControl so a
// stuck VhfReadReportSubmit (child device never started) can be cancelled
// with CancelIoEx instead of wedging the machine. Logs every stage to
// C:\driver-test.log (survives a kernel spin). Exits 0 only on round-trip.
#include <windows.h>
#include <stdio.h>

static void Log(const char* m) {
    FILE* f = fopen("C:\\driver-test.log", "a");
    if (f) { fprintf(f, "%s\n", m); fclose(f); }
    printf("%s\n", m);
}

int main() {
    Log("test_hid: opening \\\\Device\\RazerSynapseHid");
    HANDLE h = CreateFileW(L"\\\\.\\RazerSynapseHid", GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        char buf[128];
        sprintf_s(buf, sizeof(buf), "FAIL: CreateFile gle=%lu",
                  (unsigned long)GetLastError());
        Log(buf);
        return 1;
    }
    Log("test_hid: CreateFile ok, submitting report (overlapped)");
    unsigned char rep[3] = {1, 3, 0}; // left button down, dx=3, dy=0
    unsigned char out[3] = {};
    OVERLAPPED ov = {};
    ov.hEvent = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    BOOL ok = DeviceIoControl(h, 0x00222000u, rep, sizeof(rep), out, sizeof(out),
                              nullptr, &ov);
    DWORD gle = GetLastError();
    if (!ok && gle != ERROR_IO_PENDING) {
        char buf[128];
        sprintf_s(buf, sizeof(buf), "FAIL: DeviceIoControl gle=%lu", (unsigned long)gle);
        Log(buf);
        CloseHandle(h);
        return 1;
    }
    if (WaitForSingleObject(ov.hEvent, 20000) != WAIT_OBJECT_0) {
        Log("test_hid: DeviceIoControl still pending after 20s; cancelling");
        CancelIoEx(h, &ov);
        WaitForSingleObject(ov.hEvent, 10000);
        Log("FAIL: submit stuck in VhfReadReportSubmit (child device not started?)");
        CloseHandle(h);
        return 1;
    }
    DWORD ret = 0;
    GetOverlappedResult(h, &ov, &ret, TRUE);
    if (ret != 3 || out[0] != 1 || out[1] != 3) {
        char buf[128];
        sprintf_s(buf, sizeof(buf), "FAIL: ret=%lu out=%d,%d,%d", (unsigned long)ret,
                  out[0], out[1], out[2]);
        Log(buf);
        CloseHandle(h);
        return 1;
    }
    Log("PASS: IOCTL_VHID_SUBMIT round-trip ok (ret=3)");
    CloseHandle(h);
    return 0;
}

// RazerSynapseHid.c — minimal VHF HID-source mouse driver for the triggerbot.
//
// Presents a plain 3-button relative mouse to Windows as a HID device, so
// clicks/moves sent by the bot arrive in the game as REAL hardware input:
//   - RAWINPUTHEADER.hDevice is the virtual HID device's handle (non-NULL)
//   - no LLMHF_INJECTED flag, no WH_MOUSE_LL hook needed at all
//   - no SendInput, no injected dwExtraInfo
//
// KMDF function driver + Virtual HID Framework (vhf.sys lower filter).
// Built with zig + WDK headers (see build_driver.sh).
//
// User-mode interface: CreateFile("\\\\.\\RazerSynapseHid") then
// DeviceIoControl(IOCTL_VHID_SUBMIT, 3-byte report) -> VhfReadReportSubmit.

#define _AMD64_ 1
#define AMD64 1
#define _KERNEL_MODE 1
#define POOL_NX_OPTIN 1
#include <ntddk.h>
#include <wdf.h>
#include <vhf.h>

#define VHID_REPORT_LEN 3   // [buttons, dx, dy]

// HID report descriptor: 3 buttons + 5 pad bits, X/Y relative int8.
static const UCHAR g_MouseReportDescriptor[] = {
    0x05, 0x01,             // Usage Page (Generic Desktop)
    0x09, 0x02,             // Usage (Mouse)
    0xA1, 0x01,             // Collection (Application)
    0x09, 0x01,             //   Usage (Pointer)
    0xA1, 0x00,             //   Collection (Physical)
    0x05, 0x09,             //     Usage Page (Button)
    0x19, 0x01,             //     Usage Minimum (1)
    0x29, 0x03,             //     Usage Maximum (3)
    0x15, 0x00,             //     Logical Minimum (0)
    0x25, 0x01,             //     Logical Maximum (1)
    0x95, 0x03,             //     Report Count (3)
    0x75, 0x01,             //     Report Size (1)
    0x81, 0x02,             //     Input (Data, Var, Abs)
    0x95, 0x01,             //     Report Count (1)
    0x75, 0x05,             //     Report Size (5)
    0x81, 0x03,             //     Input (Const, Var, Abs) padding
    0x05, 0x01,             //     Usage Page (Generic Desktop)
    0x09, 0x30,             //     Usage (X)
    0x09, 0x31,             //     Usage (Y)
    0x15, 0x81,             //     Logical Minimum (-127)
    0x25, 0x7F,             //     Logical Maximum (127)
    0x75, 0x08,             //     Report Size (8)
    0x95, 0x02,             //     Report Count (2)
    0x81, 0x06,             //     Input (Data, Var, Rel)
    0xC0,                   //   End Collection
    0xC0                    // End Collection
};

// IOCTL_VHID_SUBMIT: input = VHID_REPORT_LEN bytes (METHOD_BUFFERED).
#define IOCTL_VHID_SUBMIT CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)

// Kernel-side log to C:\driver-test.log (DbgPrint needs WinDbg, which CI
// has none of; a file write survives a bugcheck and a runner death).
static VOID KLog(const char* msg) {
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    HANDLE h;
    ANSI_STRING a;
    UNICODE_STRING u;
    RtlInitUnicodeString(&name, L"\\??\\C:\\driver-test.log");
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               NULL, NULL);
    if (!NT_SUCCESS(ZwCreateFile(&h, GENERIC_WRITE, &oa, &iosb, NULL,
                                 FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ,
                                 FILE_OPEN_IF, FILE_SYNCHRONOUS_IO_NONALERT,
                                 NULL, 0))) return;
    ZwWriteFile(h, NULL, NULL, NULL, &iosb, (PVOID)msg, (ULONG)strlen(msg),
                NULL, NULL);
    ZwWriteFile(h, NULL, NULL, NULL, &iosb, "\r\n", 2, NULL, NULL);
    ZwClose(h);
}

typedef struct _DEVICE_CONTEXT {
    VHFHANDLE VhfHandle;
    WDFTIMER StartTimer;
    KEVENT VhfStarted;
    NTSTATUS StartStatus;
} DEVICE_CONTEXT, *PDEVICE_CONTEXT;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DEVICE_CONTEXT, DeviceGetContext)

static VOID RazerVhidEvtStartTimer(_In_ WDFTIMER Timer) {
    PDEVICE_CONTEXT ctx = DeviceGetContext(WdfTimerGetParentObject(Timer));
    KLog("timer: VhfStart");
    ctx->StartStatus = VhfStart(ctx->VhfHandle);
    {
        char b[64];
        sprintf_s(b, sizeof(b), "timer: VhfStart done 0x%08X", ctx->StartStatus);
        KLog(b);
    }
    KeSetEvent(&ctx->VhfStarted, IO_NO_INCREMENT, FALSE);
}

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD RazerVhidEvtDeviceAdd;
EVT_WDF_OBJECT_CONTEXT_CLEANUP RazerVhidEvtCleanup;
EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL RazerVhidEvtIoDeviceControl;

NTSTATUS
DriverEntry(
    _In_ PDRIVER_OBJECT  DriverObject,
    _In_ PUNICODE_STRING RegistryPath
    )
{
    WDF_DRIVER_CONFIG config;

    WDF_DRIVER_CONFIG_INIT(&config, RazerVhidEvtDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath,
                           WDF_NO_OBJECT_ATTRIBUTES, &config, WDF_NO_HANDLE);
}

NTSTATUS
RazerVhidEvtDeviceAdd(
    _In_ WDFDRIVER       Driver,
    _Inout_ PWDFDEVICE_INIT DeviceInit
    )
{
    WDF_OBJECT_ATTRIBUTES attrs;
    WDF_IO_QUEUE_CONFIG   qcfg;
    WDFQUEUE              queue;
    WDFDEVICE             device;
    PDEVICE_CONTEXT       ctx;
    VHF_CONFIG            vhf;
    NTSTATUS              status;

    UNREFERENCED_PARAMETER(Driver);
    KLog("DeviceAdd: entry");

    {
        DECLARE_CONST_UNICODE_STRING(devName, L"\\Device\\RazerSynapseHid");
        DECLARE_CONST_UNICODE_STRING(sddl,
            L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;WD)");
        status = WdfDeviceInitAssignName(DeviceInit, &devName);
        if (!NT_SUCCESS(status)) return status;
        status = WdfDeviceInitAssignSDDLString(DeviceInit, &sddl);
        if (!NT_SUCCESS(status)) return status;
    }

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attrs, DEVICE_CONTEXT);
    attrs.EvtCleanupCallback = RazerVhidEvtCleanup;

    status = WdfDeviceCreate(&DeviceInit, &attrs, &device);
    if (!NT_SUCCESS(status)) return status;

    ctx = DeviceGetContext(device);
    ctx->VhfHandle = NULL;
    KeInitializeEvent(&ctx->VhfStarted, SynchronizationEvent, FALSE);
    ctx->StartStatus = STATUS_PENDING;

    {
        DECLARE_CONST_UNICODE_STRING(symLink, L"\\DosDevices\\RazerSynapseHid");
        status = WdfDeviceCreateSymbolicLink(device, &symLink);
        if (!NT_SUCCESS(status)) return status;
    }

    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qcfg, WdfIoQueueDispatchParallel);
    qcfg.EvtIoDeviceControl = RazerVhidEvtIoDeviceControl;
    status = WdfIoQueueCreate(device, &qcfg, WDF_NO_OBJECT_ATTRIBUTES, &queue);
    if (!NT_SUCCESS(status)) return status;

    VHF_CONFIG_INIT(&vhf,
                    WdfDeviceWdmGetDeviceObject(device),
                    sizeof(g_MouseReportDescriptor),
                    (PUCHAR)g_MouseReportDescriptor);
    vhf.VendorID = 0x1532;      // Razer
    vhf.ProductID = 0x006E;     // DeathAdder Essential (real Razer PID)
    vhf.VersionNumber = 0x0110;

    KLog("DeviceAdd: VhfCreate");
    status = VhfCreate(&vhf, &ctx->VhfHandle);
    if (!NT_SUCCESS(status)) {
        char b[64];
        sprintf_s(b, sizeof(b), "VhfCreate failed 0x%08X", status);
        KLog(b);
        ctx->VhfHandle = NULL;
        return status;
    }
    // VhfStart blocks until the child HID device starts; if that never
    // completes it holds the PnP lock forever (shutdown then hangs too).
    // Run it from a timer so DeviceAdd/PnP start always completes; the
    // IOCTL handler waits on ctx->VhfStarted instead.
    {
        WDF_OBJECT_ATTRIBUTES wa;
        WDF_OBJECT_ATTRIBUTES_INIT(&wa);
        wa.ParentObject = device;
        status = WdfTimerCreate(&wa, RazerVhidEvtStartTimer, &ctx->StartTimer);
        if (!NT_SUCCESS(status)) return status;
        WdfTimerStart(ctx->StartTimer, WDF_REL_TIMEOUT_IN_MS(1000));
    }
    KLog("DeviceAdd: started (VhfStart in timer)");
    return STATUS_SUCCESS;
}

VOID
RazerVhidEvtCleanup(
    _In_ WDFOBJECT DeviceObject
    )
{
    PDEVICE_CONTEXT ctx = DeviceGetContext(DeviceObject);
    if (ctx->VhfHandle) {
        // Bounded: a stuck VhfStart must never hang unload/shutdown forever.
        LARGE_INTEGER t;
        t.QuadPart = -5LL * 1000 * 1000 * 10; // 5 s
        if (KeWaitForSingleObject(&ctx->VhfStarted, Executive, KernelMode, FALSE, &t) == STATUS_SUCCESS)
            VhfDelete(ctx->VhfHandle, TRUE);
        ctx->VhfHandle = NULL;
    }
}

VOID
RazerVhidEvtIoDeviceControl(
    _In_ WDFQUEUE   Queue,
    _In_ WDFREQUEST Request,
    _In_ size_t     OutputBufferLength,
    _In_ size_t     InputBufferLength,
    _In_ ULONG      IoControlCode
    )
{
    PDEVICE_CONTEXT ctx = DeviceGetContext(WdfIoQueueGetDevice(Queue));
    NTSTATUS        status = STATUS_INVALID_DEVICE_REQUEST;

    if (IoControlCode == IOCTL_VHID_SUBMIT && ctx->VhfHandle) {
        // Wait (bounded) for the work item's VhfStart to finish.
        LARGE_INTEGER timeout;
        timeout.QuadPart = -10LL * 1000 * 1000 * 10; // 10 s
        if (KeWaitForSingleObject(&ctx->VhfStarted, Executive, KernelMode, FALSE, &timeout) != STATUS_SUCCESS ||
            !NT_SUCCESS(ctx->StartStatus)) {
            KLog("IOCTL: VhfStart not ready");
            WdfRequestComplete(Request, STATUS_TIMEOUT);
            return;
        }
        PVOID buf = NULL;
        if (InputBufferLength >= VHID_REPORT_LEN &&
            NT_SUCCESS(WdfRequestRetrieveInputBuffer(Request, VHID_REPORT_LEN, &buf, NULL))) {
            HID_XFER_PACKET pkt;
            pkt.reportBuffer = (PUCHAR)buf;
            pkt.reportBufferLen = VHID_REPORT_LEN;
            pkt.reportId = 0;
            KLog("IOCTL submit begin");
            status = VhfReadReportSubmit(ctx->VhfHandle, &pkt);
            {
                char b[64];
                sprintf_s(b, sizeof(b), "IOCTL submit end 0x%08X", status);
                KLog(b);
            }
            if (NT_SUCCESS(status) && OutputBufferLength >= VHID_REPORT_LEN) {
                // Echo the report into the output buffer (it was zeroed by
                // the METHOD_BUFFERED copy-in otherwise): callers that read
                // out[] see the bytes that actually went out.
                PVOID out = NULL;
                if (NT_SUCCESS(WdfRequestRetrieveOutputBuffer(Request, VHID_REPORT_LEN, &out, NULL)))
                    RtlCopyMemory(out, buf, VHID_REPORT_LEN);
            }
        } else {
            status = STATUS_INVALID_PARAMETER;
        }
    }
    // Only claim 3 bytes returned on success: on failure the user-mode
    // written==3 check must fail too.
    if (NT_SUCCESS(status)) WdfRequestSetInformation(Request, VHID_REPORT_LEN);
    WdfRequestComplete(Request, status);
}

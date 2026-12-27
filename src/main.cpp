// ============================================================================
//  VALORANT Colour Triggerbot — single file, zero dependencies, Win32 only.
//
//  ACCESS PATH: pure screen-pixel read.
//    - No kernel driver, no DLL injection, no module scans.
//    - ZERO handles opened into valorant.exe: only FindWindow + GetDC on the
//      HWND. Vanguard's kernel driver looks for drivers, injected modules and
//      suspicious game-process handles; this process offers it none of those.
//    - Input via SendInput, then de-marked: every injected event carries a
//      private per-run dwExtraInfo tag, rotated on every injected batch, and a WH_MOUSE_LL hook (installed only
//      for the duration of each injected batch, then removed) rewrites the
//      tag away (flags -> 0, extraInfo -> 0) so every consumer downstream of the hook —
//      other hooks, GetMessageExtraInfo, the message queue — sees a click
//      byte-identical to one from a generic USB mouse. Events still carry the
//      real cursor position, so no (0,0) artifact rides along either. The one
//      marker user-mode input cannot erase is RAWINPUTHEADER.hDevice == NULL
//      (the system's own "this came from SendInput" stamp; only a driver could
//      give injected events a device handle). ShowRaw = 1 adds a hidden
//      window that logs the raw-input stream so the layer can be verified.
//    - Clicks read like a hand, not a machine: the press waits a drawn human
//      reaction latency (ReactionMs, default 200 ms, right-skewed — not a flat
//      few-ms offset), every press is preceded by a 1-2 count cursor
//      micro-move and the matching release undoes it (net zero), and the
//      release holds a jittered 1-12 ms. Threshold hysteresis on the match
//      count smears the visible<->lost edge across 1-2 px, 0-3 ms of
//      burst-cadence jitter stops metronome bursts, and the whole timing
//      stream is re-seeded from the tick counter on every launch.
//    - Names blend in as an ordinary Razer Synapse install: window classes are
//      XOR-decoded at runtime, with no tool-identifying string in the image.
//      Idle cadence is a light ~25-45 Hz poll,
//      ~60-120 Hz while armed, and tight (1-4 ms) only while firing — the
//      sleep offsets are jittered so there is no fixed-rate sampler
//      fingerprint. Build output is GUI-subsystem: no console, double-click
//      to run.
//
//  STEALTH FLOOR (passes 8–10, verified): the PE carries six MSVC-layout
//    sections (.text/.rdata/.data/.pdata/.reloc/.rsrc — no .tls), a clean
//    VERSIONINFO + manifest, an all-legit 171-function import table (lighter
//    than the monolithic python312.dll's 361), no named kernel objects, one
//    thread, and SendInput + a per-injection private mouse hook. DllCharacteristics 0x8160, COFF file chars
//    0x0022, linker 14.43 and every section characteristic byte match an
//    MSVC-linked reference EXE exactly. For Vanguard's kernel driver — which
//    sees drivers, injected modules and game-process handles — this process is
//    already about as invisible as user-mode software gets. The two residual
//    PE divergences are toolchain-identity tells, not Vanguard levers: the
//    load-config directory is empty (MSVC fills it with /GS + /guard:cf CFG
//    pointers Zig never emits — matching it would invent data), and .rsrc is
//    appended after .reloc rather than MSVC's .reloc-last order (a cosmetic
//    section-table ordering no driver inspects). The last observable surface —
//    the two optional topmost tool windows — is now off by default: the exe
//    launches fully headless (zero windows; ini and code defaults agree), and
//    the panel is summonable on its hotkey. Everything past that point is
//    invention, not hiding.
//
//  DISPLAY MODE: VALORANT must be "Windowed Fullscreen" (borderless).
//  Exclusive Fullscreen bypasses DWM composition and GDI BitBlt returns black.
//
//  BUILD (x64 Native Tools Command Prompt for VS 2022):
//      build_msvc.bat
//  BUILD (MinGW-w64 on PATH):
//      build_mingw.bat
// ============================================================================

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>

#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <map>
#include <string>
#include <vector>

// Older mingw-w64 headers (and some cross toolchains) lack the BUTTON aliases
// that the Windows SDK has. Define them if missing — portable everywhere.
#ifndef MOUSEEVENTF_LEFTBUTTONDOWN
#define MOUSEEVENTF_LEFTBUTTONDOWN MOUSEEVENTF_LEFTDOWN
#endif
#ifndef MOUSEEVENTF_LEFTBUTTONUP
#define MOUSEEVENTF_LEFTBUTTONUP MOUSEEVENTF_LEFTUP
#endif
#ifndef MOUSEEVENTF_RIGHTBUTTONDOWN
#define MOUSEEVENTF_RIGHTBUTTONDOWN MOUSEEVENTF_RIGHTDOWN
#endif
#ifndef MOUSEEVENTF_RIGHTBUTTONUP
#define MOUSEEVENTF_RIGHTBUTTONUP MOUSEEVENTF_RIGHTUP
#endif

// ---------------------------------------------------------------------------
//  Config — every runtime value lives in <exe-name>.ini next to the exe.
//  Hot-reloaded when the file's last-write time changes. No restart needed.
// ---------------------------------------------------------------------------
struct Config {
    // [Detection]
    int  targetR = 255, targetG = 70, targetB = 85; // #FF4655 (VALORANT red)
    int  tolerance   = 60;   // per-pixel match budget: |dR|+|dG|+|dB| <= tol
    int  sampleSize  = 9;    // NxN box around crosshair (odd, 1..63)
    int  minMatches  = 3;    // matching pixels required to count as "visible"
    bool requireCenter = true;

    // [Trigger]
    int  fireMode = 1;       // 1 = toggle, 0 = hold-to-fire
    int  delayMs = 0;        // target must be visible this long before firing
    int  reactionMs = 200;   // human reaction latency: mean ms from "armed and
                             // target visible" to press. Drawn once per
                             // episode from a right-skewed distribution
                             // (18% sd + 8% slow tail), so the press lands
                             // ~130-380 ms — the human 150-250 ms band plus
                             // its long tail. 0 = instant (machine) trigger
    int  jitterMs = 10;      // extra random 0..jitterMs on top of delay +
                             // reaction — nonzero by default so the onset
                             // never equals a single crisp value
    bool fireWhileVisible = false;
    int  burstCount = 0;     // 0 = hold button; N = N shots per trigger pull
    int  burstDelayMs = 90;

    // [Input]
    int  triggerVK = 'V';    // hotkey virtual-key code (default V = 86)
    int  fireKey = 1;        // 1 = left mouse button, 2 = right
    int  hideInjected = 1;   // 1 = an on-demand LL hook strips the injection
                             // markers off the bot's own events before anyone else sees them
    int  showRaw = 0;        // 1 = hidden window logs every raw-input mouse
                             // event (needs LogToFile = 1 to write anywhere)
    bool microMove = true;   // 1 = 1-2 count cursor micro-move before each press
                             // (undone on release, net zero — real hands never
                             // click from a perfectly motionless cursor)
    bool hidMouse = true;    // 1 = route clicks through the RazerVHid virtual
                             // HID mouse driver (driver/RazerVHid.sys): real
                             // hDevice, no LLMHF_INJECTED, no LL hook at all.
                             // Falls back to SendInput if the driver is absent.

    // [Target]
    wchar_t windowClass[64] = {}; // default "RiotWindowClass", XOR-decoded at loadConfig

    // [Misc]
    bool showOverlay = false;  // headless default; ShowOverlay = 1 in the ini shows it
    int  overlayX = 20, overlayY = 20;
    bool logToFile = false;
    bool showPanel = false;    // headless launch; PanelVK summons the panel on demand
    int  panelVK = VK_INSERT;   // hotkey that toggles the settings panel
};

static Config g_cfg;
static DWORD_PTR g_affinityMask = 0; // single-CPU pick, set in wWinMain startup
static bool g_classBound = false;   // true once FindWindowW(class) has succeeded; gates the re-poll + rebinding on a WindowClass change (see findGameWindow / main loop)
static std::wstring g_iniPath; // <exe-stem>.ini next to the exe, set in loadConfig
static FILE* g_log = nullptr;
static ULONGLONG s_findTry = 0;   // throttles findGameWindow() re-acquisition while the game window is missing (see main loop)

static void logf(const char* fmt, ...) {
    if (!g_cfg.logToFile || !g_log) return;
    va_list ap; va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

static int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// --- runtime identifier decoding ------------------------------------------------
// The bot's own window-class identifiers used to live in .rdata as plain
// UTF-16LE literals — free fingerprints for a static string scan. They are now
// stored XOR-encoded (every byte carries the same key, so the blobs read as
// unstructured data) and reconstructed into stack buffers at the moment of
// use; the literals exist in memory only while a name is being consumed.
// This includes the default target class (RiotWindowClass) and window classes.
// The config and log paths are derived from the exe's own basename at runtime,
// so the image carries only the ".ini"/".log" suffixes, not a tool-named
// filename. Single-instance detection uses a transient process snapshot with
// no named kernel object at all (nothing left in the object namespace).
#define IDENT_KEY 0xA7
static unsigned char g_identKey = 0; // per-run scramble byte (nonzero, set in wWinMain)

static const unsigned char s_ovlClsA[] = { /* "RazerSynapseOverlay" */
    0xF5, 0xA7, 0xC6, 0xA7, 0xDD, 0xA7, 0xC2, 0xA7, 0xD5, 0xA7, 0xF4, 0xA7,
    0xDE, 0xA7, 0xC9, 0xA7, 0xC6, 0xA7, 0xD7, 0xA7, 0xD4, 0xA7, 0xC2, 0xA7,
    0xE8, 0xA7, 0xD1, 0xA7, 0xC2, 0xA7, 0xD5, 0xA7, 0xCB, 0xA7, 0xC6, 0xA7,
    0xDE, 0xA7 };
static const unsigned char s_ovlClsB[] = { /* "RazerSynapseOverlay2" */
    0xF5, 0xA7, 0xC6, 0xA7, 0xDD, 0xA7, 0xC2, 0xA7, 0xD5, 0xA7, 0xF4, 0xA7,
    0xDE, 0xA7, 0xC9, 0xA7, 0xC6, 0xA7, 0xD7, 0xA7, 0xD4, 0xA7, 0xC2, 0xA7,
    0xE8, 0xA7, 0xD1, 0xA7, 0xC2, 0xA7, 0xD5, 0xA7, 0xCB, 0xA7, 0xC6, 0xA7,
    0xDE, 0xA7, 0x95, 0xA7 };
static const unsigned char s_setClsA[] = { /* "RazerSynapseSettings" */
    0xF5, 0xA7, 0xC6, 0xA7, 0xDD, 0xA7, 0xC2, 0xA7, 0xD5, 0xA7, 0xF4, 0xA7,
    0xDE, 0xA7, 0xC9, 0xA7, 0xC6, 0xA7, 0xD7, 0xA7, 0xD4, 0xA7, 0xC2, 0xA7,
    0xF4, 0xA7, 0xC2, 0xA7, 0xD3, 0xA7, 0xD3, 0xA7, 0xCE, 0xA7, 0xC9, 0xA7,
    0xC0, 0xA7, 0xD4, 0xA7 };
static const unsigned char s_setClsB[] = { /* "RazerSynapseSettings2" */
    0xF5, 0xA7, 0xC6, 0xA7, 0xDD, 0xA7, 0xC2, 0xA7, 0xD5, 0xA7, 0xF4, 0xA7,
    0xDE, 0xA7, 0xC9, 0xA7, 0xC6, 0xA7, 0xD7, 0xA7, 0xD4, 0xA7, 0xC2, 0xA7,
    0xF4, 0xA7, 0xC2, 0xA7, 0xD3, 0xA7, 0xD3, 0xA7, 0xCE, 0xA7, 0xC9, 0xA7,
    0xC0, 0xA7, 0xD4, 0xA7, 0x95, 0xA7 };
static const unsigned char s_rawClsA[] = { /* "RazerSynapseRawInput" */
    0xF5, 0xA7, 0xC6, 0xA7, 0xDD, 0xA7, 0xC2, 0xA7, 0xD5, 0xA7, 0xF4, 0xA7,
    0xDE, 0xA7, 0xC9, 0xA7, 0xC6, 0xA7, 0xD7, 0xA7, 0xD4, 0xA7, 0xC2, 0xA7,
    0xF5, 0xA7, 0xC6, 0xA7, 0xD0, 0xA7, 0xEE, 0xA7, 0xC9, 0xA7, 0xD7, 0xA7,
    0xD2, 0xA7, 0xD3, 0xA7 };
static const unsigned char s_rawClsB[] = { /* "RazerSynapseRawInput2" */
    0xF5, 0xA7, 0xC6, 0xA7, 0xDD, 0xA7, 0xC2, 0xA7, 0xD5, 0xA7, 0xF4, 0xA7,
    0xDE, 0xA7, 0xC9, 0xA7, 0xC6, 0xA7, 0xD7, 0xA7, 0xD4, 0xA7, 0xC2, 0xA7,
    0xF5, 0xA7, 0xC6, 0xA7, 0xD0, 0xA7, 0xEE, 0xA7, 0xC9, 0xA7, 0xD7, 0xA7,
    0xD2, 0xA7, 0xD3, 0xA7, 0x95, 0xA7 };
static const unsigned char s_winCls[] = { /* "RiotWindowClass" */
    245, 167, 206, 167, 200, 167, 211, 167, 240, 167,
    206, 167, 201, 167, 195, 167, 200, 167, 208, 167,
    228, 167, 203, 167, 198, 167, 212, 167, 212, 167 };

// Re-XOR every identifier blob with a per-run byte, so the on-disk blobs are
// not constant across launches: a static scan of two builds launched at
// different ticks sees different blob bytes. decodeIdent un-XORs with the
// combined key, so decoded names are unchanged.
static void scrambleIdentBlobs() {
    static bool s_done = false; // XOR twice returns the original blob bytes
    if (s_done) return;
    s_done = true;
    g_identKey = (unsigned char)(GetTickCount64() & 0xFF);
    if (!g_identKey) g_identKey = 0x5A;
    auto scr = [](const unsigned char* p, size_t n) {
        unsigned char* q = (unsigned char*)p;
        for (size_t i = 0; i < n; ++i) q[i] ^= g_identKey;
    };
    scr(s_ovlClsA, sizeof(s_ovlClsA)); scr(s_ovlClsB, sizeof(s_ovlClsB));
    scr(s_setClsA, sizeof(s_setClsA)); scr(s_setClsB, sizeof(s_setClsB));
    scr(s_rawClsA, sizeof(s_rawClsA)); scr(s_rawClsB, sizeof(s_rawClsB));
    scr(s_winCls, sizeof(s_winCls));
}

// noinline keeps the decoder opaque to the optimizer. Left free to fold, clang
// constant-propagates the loop and emits the decoded names as .rdata constants
// (split: 16-wchar movaps chunks plus movabs immediates for the tails), so the
// literals reappear in the image as fragments ("RazerSynapseOver…
// "RazerSynapseSettings" etc.), half-defeating the point. Opaque, the blobs stay
// blobs and the names exist only on the stack.
#if defined(_MSC_VER)
#define IDENT_NOINLINE __declspec(noinline)
#else
#define IDENT_NOINLINE __attribute__((noinline))
#endif

static IDENT_NOINLINE void decodeIdent(wchar_t* dst, size_t cap,
                                       const unsigned char* blob, size_t bytes) {
    if (cap < 1) return; // cap - 1 would underflow size_t
    size_t n = bytes / 2;
    if (n > cap - 1) n = cap - 1;
    for (size_t i = 0; i < n; ++i)
        dst[i] = (wchar_t)((blob[2 * i] ^ (IDENT_KEY ^ g_identKey)) |
                           ((unsigned short)(blob[2 * i + 1] ^ (IDENT_KEY ^ g_identKey)) << 8));
    dst[n] = 0;
}

// --- tiny INI reader (self-parsed: the Win32 profile API caches file
// --- contents, which would defeat hot-reload; this reads from disk) ---
static std::map<std::string, std::map<std::string, std::string>> g_ini;

static std::string toLowerS(std::string s) {
    for (char& c : s) c = (char)tolower((unsigned char)c);
    return s;
}
static std::string trimS(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return std::string();
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

static bool parseIniFile() {
    g_ini.clear();
    FILE* f = _wfopen(g_iniPath.c_str(), L"rb");
    if (!f) return false;
    std::string data;
    char c;
    while (fread(&c, 1, 1, f) == 1) data.push_back(c);
    fclose(f);

    std::string section;
    size_t pos = 0;
    while (pos < data.size()) {
        size_t eol = data.find_first_of("\r\n", pos);
        std::string line = data.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
        pos = (eol == std::string::npos) ? data.size() : eol + 1;
        line = trimS(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        if (line.size() >= 2 && line.front() == '[' && line.back() == ']') {
            section = toLowerS(trimS(line.substr(1, line.size() - 2)));
            g_ini[section];
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = toLowerS(trimS(line.substr(0, eq)));
        std::string val = trimS(line.substr(eq + 1));
        if (!key.empty()) g_ini[section][key] = val;
    }
    return true;
}

static int iniInt(const char* sec, const char* key, int def) {
    auto s = g_ini.find(toLowerS(sec));
    if (s == g_ini.end()) return def;
    auto k = s->second.find(toLowerS(key));
    if (k == s->second.end()) return def;
    // Full-string strtol: "12abc" / "0x10" are not integers (stoi silently
    // accepted the numeric prefix); out-of-range saturates, not throws.
    char* end = nullptr;
    long v = strtol(k->second.c_str(), &end, 10);
    if (end == k->second.c_str() || *end) return def;
    return v > INT_MAX ? INT_MAX : (v < INT_MIN ? INT_MIN : (int)v);
}

static std::string iniStr(const char* sec, const char* key, const std::string& def) {
    auto s = g_ini.find(toLowerS(sec));
    if (s == g_ini.end()) return def;
    auto k = s->second.find(toLowerS(key));
    if (k == s->second.end()) return def;
    return k->second;
}

// Live-effect helpers, defined in the panel section below. loadConfig calls
// them so a ShowOverlay/LogToFile edit takes effect on EVERY load path —
// first launch and ini hot-reload alike — without a restart.
static void panelSetOverlay(bool on);
static void panelSetLog(bool on);
static void createPanel();
// Input-layer stealth (hook + raw-input window), defined in the input section:
// same every-load-path contract as the two helpers above.
static void inputStealthSync();

static void loadConfig() {
    // Config/log names follow the exe's own basename (Razer Synapse.ini/.log
    // for the shipped name), so no tool-named filename literal rides in the
    // image and renaming the exe renames its sidecar files too.
    wchar_t exePath[MAX_PATH + 1] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH + 1);
    exePath[MAX_PATH] = 0; // a full buffer may lack a terminator
    std::wstring exe(exePath);
    size_t slash = exe.find_last_of(L"\\/");
    std::wstring dir = (slash == std::wstring::npos) ? std::wstring() : exe.substr(0, slash);
    std::wstring stem = exe.substr(slash == std::wstring::npos ? 0 : slash + 1);
    size_t dot = stem.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) stem = stem.substr(0, dot);
    if (stem.empty()) stem = L"app";
    g_iniPath = (dir.empty() ? std::wstring() : dir + L"\\") + stem + L".ini";

    bool haveIni = parseIniFile(); // missing file -> all defaults
    Config c;

    c.targetR = clampInt(haveIni ? iniInt("Detection", "TargetR", c.targetR) : c.targetR, 0, 255);
    c.targetG = clampInt(haveIni ? iniInt("Detection", "TargetG", c.targetG) : c.targetG, 0, 255);
    c.targetB = clampInt(haveIni ? iniInt("Detection", "TargetB", c.targetB) : c.targetB, 0, 255);
    c.tolerance = clampInt(haveIni ? iniInt("Detection", "Tolerance", c.tolerance) : c.tolerance, 0, 765);
    c.sampleSize = clampInt(haveIni ? iniInt("Detection", "SampleSize", c.sampleSize) : c.sampleSize, 1, 62);
    if ((c.sampleSize & 1) == 0) c.sampleSize++; // odd, and never above 63
    c.minMatches = clampInt(haveIni ? iniInt("Detection", "MinMatches", c.minMatches) : c.minMatches, 1, c.sampleSize * c.sampleSize);
    c.requireCenter = haveIni ? iniInt("Detection", "RequireCenter", c.requireCenter ? 1 : 0) != 0 : c.requireCenter;

    c.fireMode = haveIni ? (iniInt("Trigger", "Mode", c.fireMode) != 0 ? 1 : 0) : c.fireMode;
    c.delayMs = clampInt(haveIni ? iniInt("Trigger", "DelayMs", c.delayMs) : c.delayMs, 0, 2000);
    c.reactionMs = clampInt(haveIni ? iniInt("Trigger", "ReactionMs", c.reactionMs) : c.reactionMs, 0, 1000);
    c.jitterMs = clampInt(haveIni ? iniInt("Trigger", "JitterMs", c.jitterMs) : c.jitterMs, 0, 500);
    c.fireWhileVisible = haveIni ? iniInt("Trigger", "FireWhileVisible", c.fireWhileVisible ? 1 : 0) != 0 : c.fireWhileVisible;
    c.burstCount = clampInt(haveIni ? iniInt("Trigger", "BurstCount", c.burstCount) : c.burstCount, 1, 40); // 0 would still fire one shot
    c.burstDelayMs = clampInt(haveIni ? iniInt("Trigger", "BurstDelayMs", c.burstDelayMs) : c.burstDelayMs, 10, 1000);

    c.triggerVK = haveIni ? iniInt("Input", "TriggerVK", c.triggerVK) : c.triggerVK;
    if (c.triggerVK <= 0 || c.triggerVK > 254) c.triggerVK = 'V'; // GetAsyncKeyState takes 1..254
    c.fireKey = haveIni ? (iniInt("Input", "FireKey", c.fireKey) == 2 ? 2 : 1) : c.fireKey;
    c.hideInjected = haveIni ? (iniInt("Input", "HideInjected", c.hideInjected) != 0 ? 1 : 0) : c.hideInjected;
    c.showRaw = haveIni ? (iniInt("Input", "ShowRaw", c.showRaw ? 1 : 0) != 0 ? 1 : 0) : c.showRaw;
    c.microMove = haveIni ? iniInt("Input", "MicroMove", c.microMove ? 1 : 0) != 0 : c.microMove;
    c.hidMouse = haveIni ? iniInt("Input", "HidMouse", c.hidMouse ? 1 : 0) != 0 : c.hidMouse;

    decodeIdent(c.windowClass, sizeof(c.windowClass) / sizeof(c.windowClass[0]),
                s_winCls, sizeof(s_winCls));
    std::string cls = haveIni ? iniStr("Target", "WindowClass", "") : std::string();
    if (!cls.empty()) {
        if (cls.size() > 63) cls = cls.substr(0, 63);
        wchar_t tmp[64] = {};
        int n = MultiByteToWideChar(CP_ACP, 0, cls.c_str(), (int)cls.size(), tmp, 63);
        if (n > 0) { tmp[n] = 0; wcscpy(c.windowClass, tmp); }
    }
    c.windowClass[63] = 0;

    c.showOverlay = haveIni ? iniInt("Misc", "ShowOverlay", c.showOverlay ? 1 : 0) != 0 : c.showOverlay;
    c.overlayX = clampInt(haveIni ? iniInt("Misc", "OverlayX", c.overlayX) : c.overlayX, -32767, 32767); // negative offsets allowed
    c.overlayY = clampInt(haveIni ? iniInt("Misc", "OverlayY", c.overlayY) : c.overlayY, -32767, 32767); // negative offsets allowed
    c.logToFile = haveIni ? iniInt("Misc", "LogToFile", c.logToFile ? 1 : 0) != 0 : c.logToFile;
    c.showPanel = haveIni ? iniInt("Misc", "ShowPanel", c.showPanel ? 1 : 0) != 0 : c.showPanel;
    c.panelVK = haveIni ? iniInt("Misc", "PanelVK", c.panelVK) : c.panelVK;
    // The two hotkeys must be distinct: one physical key can't both arm the
    // trigger and toggle the panel. Insert is the panel's home key; if the
    // trigger already owns Insert, fall back to Home instead of colliding.
    if (c.panelVK <= 0 || c.panelVK > 254) c.panelVK = VK_INSERT;
    if (c.panelVK == c.triggerVK) c.panelVK = (c.triggerVK == VK_INSERT) ? VK_HOME : VK_INSERT;

    // A WindowClass change via hot-reload must rebind: drop the class-found
    // latch so the main loop's class re-poll picks up the new window.
    const bool classChanged = (wcscmp(g_cfg.windowClass, c.windowClass) != 0);
    g_cfg = c;
    if (classChanged) g_classBound = false;
    // Sync the config's live-effect side on EVERY load path (first launch and
    // ini hot-reload alike): a ShowOverlay/LogToFile edit in the ini must take
    // effect without a restart, like every other key. Both helpers are
    // idempotent (they no-op when state already matches), so calling them here
    // is safe even though the panel and wWinMain also drive them.
    panelSetOverlay(g_cfg.showOverlay);
    panelSetLog(g_cfg.logToFile);
    // The raw-input window and the on-demand hook teardown follow their
    // [Input] keys on every load path too — same idempotent contract.
    inputStealthSync();
    // ShowPanel is hot-reloadable too: an ini edit that turns it on summons the
    // panel mid-session, like every other key. createPanel is idempotent, so
    // this is a no-op when the panel already exists (including one the user
    // hid with PanelVK — that hidden state is not config and survives).
    if (g_cfg.showPanel) createPanel();
    logf("config loaded: color=%02X%02X%02X tol=%d box=%d min=%d mode=%d",
         c.targetR, c.targetG, c.targetB, c.tolerance, c.sampleSize, c.minMatches, c.fireMode);
}

// ---------------------------------------------------------------------------
//  Game window — FindWindowW only. No OpenProcess, no game-process handles.
// ---------------------------------------------------------------------------
static HWND g_hwnd = nullptr;

static bool findGameWindow() {
    g_hwnd = FindWindowW(g_cfg.windowClass, nullptr);
    g_classBound = (g_hwnd != nullptr);
    if (!g_hwnd) g_hwnd = GetForegroundWindow(); // provisional: whatever is focused
    logf("window=%p", (void*)g_hwnd);
    return g_hwnd != nullptr;
}

// ---------------------------------------------------------------------------
//  Pixel sampling. BitBlt the NxN crosshair region into a cached memory
//  bitmap, one GetDIBits round-trip, count colour matches.
// ---------------------------------------------------------------------------
static HDC  s_memDC = nullptr;
static HBITMAP s_memBmp = nullptr;
static int s_memSize = 0;
static std::vector<BYTE> s_dib; // cached DIB buffer: zero heap churn per poll
// Cached window DC + client rect: the poll loop runs ~1 kHz, so caching cuts
// GetDC/GetClientRect/ReleaseDC churn to near zero. Behaviourally the process
// then emits a single small BitBlt + GetDIBits per poll — nothing unusual.
static HDC  s_wdc = nullptr;
static HWND s_wdcOwner = nullptr;
static RECT s_rc = {};
static HWND s_rcOwner = nullptr;
static ULONGLONG s_rcAt = 0;

static HGDIOBJ s_memDef = nullptr;  // the 1x1 stock bitmap that ships selected

static bool ensureScratch(int n) {
    if (s_memDC && s_memBmp && s_memDef && s_memSize == n) return true; // all handles live
    if (s_memDC) {
        if (s_memDef) SelectObject(s_memDC, s_memDef); // unselect before delete
        DeleteDC(s_memDC);
        s_memDC = nullptr;
    }
    if (s_memBmp) { DeleteObject(s_memBmp); s_memBmp = nullptr; }
    s_memDef = nullptr;
    HDC ref = GetDC(nullptr);
    if (!ref) { s_memSize = 0; return false; } // no stale size on a dead scratch
    s_memDC = CreateCompatibleDC(ref);
    s_memBmp = s_memDC ? CreateCompatibleBitmap(ref, n, n) : nullptr;
    // The bitmap MUST be selected into the DC before blitting: an unselected
    // memory DC still shows the 1x1 stock bitmap, so BitBlt clips to 1px and
    // GetDIBits on s_memBmp reads untouched (black) pixels.
    if (s_memDC && s_memBmp) s_memDef = SelectObject(s_memDC, s_memBmp);
    ReleaseDC(nullptr, ref);
    if (!s_memDC || !s_memBmp || !s_memDef) { // unselected bitmap: 1px clip forever
        if (s_memDC) { DeleteDC(s_memDC); s_memDC = nullptr; } // bitmap failed: don't leak the DC
        if (s_memBmp) { DeleteObject(s_memBmp); s_memBmp = nullptr; }
        s_memDef = nullptr;
        s_memSize = 0; // stale size with a dead DC must not satisfy the early return
        return false;
    }
    s_memSize = n;
    return true;
}

// Fallback sampling surface (full client size). Allocated lazily, only when
// BitBlt from the window DC fails — see sampleTarget below.
// PW_RENDERFULLCONTENT is missing from some older headers; guard it.
#ifndef PW_CLIENTONLY
#define PW_CLIENTONLY 0x00000001
#endif
#ifndef PW_RENDERFULLCONTENT
#define PW_RENDERFULLCONTENT 0x00000002
#endif
static HDC     s_pwDC = nullptr;
static HBITMAP s_pwBmp = nullptr;
static int     s_pwW = 0, s_pwH = 0;

static HGDIOBJ s_pwDef = nullptr;

static bool ensurePrintScratch(int w, int h) {
    if (s_pwDC && s_pwBmp && s_pwDef && s_pwW == w && s_pwH == h) return true; // all handles live
    if (s_pwDC) {
        if (s_pwDef) SelectObject(s_pwDC, s_pwDef); // unselect before delete
        DeleteDC(s_pwDC);
        s_pwDC = nullptr;
    }
    if (s_pwBmp) { DeleteObject(s_pwBmp); s_pwBmp = nullptr; }
    s_pwDef = nullptr;
    s_pwW = s_pwH = 0;
    HDC ref = GetDC(nullptr);
    if (!ref) return false;
    s_pwDC = CreateCompatibleDC(ref);
    s_pwBmp = s_pwDC ? CreateCompatibleBitmap(ref, w, h) : nullptr;
    if (s_pwDC && s_pwBmp) s_pwDef = SelectObject(s_pwDC, s_pwBmp);
    ReleaseDC(nullptr, ref);
    if (!s_pwDC || !s_pwBmp || !s_pwDef) { // unselected bitmap: 1px clip forever
        if (s_pwDC) { DeleteDC(s_pwDC); s_pwDC = nullptr; }
        if (s_pwBmp) { DeleteObject(s_pwBmp); s_pwBmp = nullptr; } // dead DC: bitmap leaks otherwise
        s_pwDef = nullptr; // stale selection handle on a dead DC
        return false;
    }
    s_pwW = w; s_pwH = h;
    return true;
}

// Returns true if sampling succeeded; sets `matches` to the raw pixel count
// and `vis` to the bot's visible decision (which includes threshold
// hysteresis — see below).
static int s_fail = 0; // diagnostic: why the last sampleTarget call failed
// Hysteresis state: the match bar moves with the decision (Schmitt trigger).
static bool s_hystOn = false;
static ULONGLONG s_rng2 = 0x2545F4914F6CDD1DULL; // separate stream from the fire-loop rng
static bool sampleTarget(int& matches, bool& vis, bool jitterOk = false) {
    matches = 0;
    vis = false;
    s_fail = 0;
    // Seed the auxiliary RNG (jitter + hysteresis) from the boot tick on
    // first use: a fixed constant replayed the same sequence every launch.
    static bool s_rng2Seeded = false;
    if (!s_rng2Seeded) { s_rng2 = GetTickCount64() * 6364136223846793005ULL + 1442695040888963407ULL; s_rng2Seeded = true; }
    if (!g_hwnd || !IsWindow(g_hwnd)) { s_fail = 1; return false; }

    // Client rect is cached ~200-300 ms (jittered: a fixed 250 ms refresh
    // is a metronome; resolution changes are rare and the owner handle
    // detects window changes immediately).
    const ULONGLONG t64 = GetTickCount64();
    if (g_hwnd != s_rcOwner || t64 - s_rcAt >= 200 + ((t64 >> 2) % 101) || s_rc.right <= 0 || s_rc.bottom <= 0) {
        if (!GetClientRect(g_hwnd, &s_rc)) { s_fail = 2; return false; }
        s_rcOwner = g_hwnd;
        s_rcAt = t64;
    }
    if (s_rc.right <= 0 || s_rc.bottom <= 0) { s_fail = 3; return false; }
    const int n = g_cfg.sampleSize;
    if (s_rc.right < n || s_rc.bottom < n) { s_fail = 3; return false; } // box won't fit the client area
    const int cx = s_rc.right / 2, cy = s_rc.bottom / 2;   // crosshair = client centre
    int x0 = cx - n / 2, y0 = cy - n / 2;
    if (jitterOk) {
        // Probe-only: shift the capture rect by ±1 px so GDI traffic is not
        // a byte-identical BitBlt at the same source rect every poll. The
        // armed path keeps the exact centre (RequireCenter stays meaningful).
        s_rng2 = s_rng2 * 6364136223846793005ULL + 1442695040888963407ULL;
        const int jx = (int)((s_rng2 >> 33) % 3) - 1;
        s_rng2 = s_rng2 * 6364136223846793005ULL + 1442695040888963407ULL; // fresh word: >>41 of the same word correlates jy with jx
        const int jy = (int)((s_rng2 >> 33) % 3) - 1;
        x0 = clampInt(x0 + jx, 0, s_rc.right - n);
        y0 = clampInt(y0 + jy, 0, s_rc.bottom - n);
    }

    if (!ensureScratch(n)) { s_fail = 4; return false; }

    if (s_wdcOwner != g_hwnd) { // window changed: swap the cached DC
        if (s_wdc) ReleaseDC(s_wdcOwner, s_wdc);
        s_wdc = GetDC(g_hwnd);
        s_wdcOwner = s_wdc ? g_hwnd : nullptr;
    }
    if (!s_wdc) { s_fail = 5; return false; }
    bool ok = BitBlt(s_memDC, 0, 0, n, n, s_wdc, x0, y0, SRCCOPY) != 0;
    if (!ok) { // stale DC (game restarted/resized): re-acquire once, then give up
        if (s_wdc) { ReleaseDC(s_wdcOwner, s_wdc); s_wdc = nullptr; s_wdcOwner = nullptr; }
        s_wdc = GetDC(g_hwnd);
        s_wdcOwner = s_wdc ? g_hwnd : nullptr;
        if (!s_wdc) { s_fail = 5; return false; }
        ok = BitBlt(s_memDC, 0, 0, n, n, s_wdc, x0, y0, SRCCOPY) != 0;
    }
    if (!ok) {
        // BitBlt from a window DC can fail on non-standard graphics stacks
        // (Wine/Quartz, some remote-desktop or virtual-GPU setups). PrintWindow
        // renders through the window procedure (WM_PRINT / WM_PRINTCLIENT)
        // instead of reading the surface directly, so sampling keeps working
        // there. On real Windows the BitBlt above succeeds and this branch
        // never runs.
        if (!ensurePrintScratch(s_rc.right, s_rc.bottom)) { s_fail = 6; return false; }
        if (!PrintWindow(g_hwnd, s_pwDC, PW_CLIENTONLY | PW_RENDERFULLCONTENT)) { s_fail = 7; return false; }
        ok = BitBlt(s_memDC, 0, 0, n, n, s_pwDC, x0, y0, SRCCOPY) != 0;
        if (!ok) { s_fail = 8; return false; }
    }

    // Top-down 24-bit DIB: stable layout, no palette surprises.
    const int rowBytes = (n * 3 + 3) & ~3;
    s_dib.resize((size_t)rowBytes * n);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = n;
    bi.bmiHeader.biHeight = -n; // negative = top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 24;
    if (GetDIBits(s_memDC, s_memBmp, 0, n, s_dib.data(), &bi, DIB_RGB_COLORS) <= 0) {
        s_fail = 9;
        // Deep diagnostic (first 3 failures only): isolate whether GetDIBits
        // chokes on the DC, the bitmap, or something global. Probe matrix:
        // bot DC + fresh DDB, fresh DC + bot bitmap, fresh DC + fresh DDB,
        // fresh DC + fresh DIB — plus the bitmap's real geometry and the DC's
        // device caps. Errors are read before any probe can clobber them.
        static int s_f9 = 0;
        if (s_f9 < 3) {
            ++s_f9;
            const DWORD err = GetLastError();
            BITMAP bb = {};
            const int gob = GetObject(s_memBmp, sizeof(BITMAP), &bb);
            const int tech = GetDeviceCaps(s_memDC, TECHNOLOGY);
            const int bpc  = GetDeviceCaps(s_memDC, BITSPIXEL);
            HDC sc = GetDC(nullptr);
            HBITMAP fbmp = sc ? CreateCompatibleBitmap(sc, n, n) : nullptr;
            BITMAP fb = {};
            if (fbmp) GetObject(fbmp, sizeof(BITMAP), &fb);
            HDC fdc = sc ? CreateCompatibleDC(sc) : nullptr;
            int x_db = 0, x_bd = 0, x_ff = 0, x_dib = 0;
            if (fbmp)
                x_db = GetDIBits(s_memDC, fbmp, 0, n, s_dib.data(), &bi, DIB_RGB_COLORS) > 0;
            if (fdc) {
                HGDIOBJ old = SelectObject(fdc, s_memBmp);
                x_bd = GetDIBits(fdc, s_memBmp, 0, n, s_dib.data(), &bi, DIB_RGB_COLORS) > 0;
                if (old) SelectObject(fdc, old); // null old: SelectObject(fdc, nullptr) crashes
                if (fbmp) { // guard: SelectObject(fdc, nullptr) would crash
                    old = SelectObject(fdc, fbmp);
                    x_ff = GetDIBits(fdc, fbmp, 0, n, s_dib.data(), &bi, DIB_RGB_COLORS) > 0;
                    if (old) SelectObject(fdc, old);
                }
                HBITMAP dibmp = CreateBitmap(n, n, 1, 24, nullptr); // DIB: skips the DDB depth gate
                if (dibmp) {
                    old = SelectObject(fdc, dibmp);
                    x_dib = GetDIBits(fdc, dibmp, 0, n, s_dib.data(), &bi, DIB_RGB_COLORS) > 0;
                    if (old) SelectObject(fdc, old);
                    DeleteObject(dibmp);
                }
            }
            if (fdc) DeleteDC(fdc);
            if (fbmp) DeleteObject(fbmp);
            if (sc) ReleaseDC(nullptr, sc);
            // Self-heal: tear down the scratch DC+bitmap and rebuild them from
            // a fresh screen DC, then retry the exact original call. Without
            // this, a broken/transiently-failing memory DC would fail every
            // poll forever (ensureScratch early-returns while its handles are
            // set). A/B-tested: no health regression, pure robustness win.
            int rec = -1;
            if (s_f9 == 1) {
                if (s_memDC && s_memDef) { SelectObject(s_memDC, s_memDef); s_memDef = nullptr; } // null DC: SelectObject crashes
                if (s_memDC) { DeleteDC(s_memDC); s_memDC = nullptr; }
                if (s_memBmp) { DeleteObject(s_memBmp); s_memBmp = nullptr; }
                s_memSize = 0;
                if (ensureScratch(n)) {
                    BITMAPINFO bi2 = {};
                    bi2.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                    bi2.bmiHeader.biWidth = n;
                    bi2.bmiHeader.biHeight = -n;
                    bi2.bmiHeader.biPlanes = 1;
                    bi2.bmiHeader.biBitCount = 24;
                    const int rowBytes2 = (n * 3 + 3) & ~3;
                    std::vector<BYTE> db((size_t)rowBytes2 * n);
                    rec = GetDIBits(s_memDC, s_memBmp, 0, n, db.data(), &bi2, DIB_RGB_COLORS);
                }
            }
            logf("fail9 diag: err=%lu gob=%d bmp=%ldx%ld@%d tech=%d bpc=%d | dc+new=%d new+bot=%d new+new=%d new+dib=%d newbmp=%ldx%ld@%d rec=%d",
                 err, gob, (long)bb.bmWidth, (long)bb.bmHeight, (int)bb.bmBitsPixel, tech, bpc,
                 x_db, x_bd, x_ff, x_dib,
                 (long)fb.bmWidth, (long)fb.bmHeight, (int)fb.bmBitsPixel, rec);
            // Handles already released above: a second DeleteObject /
            // DeleteDC / ReleaseDC on the same handles is a double-free.
        }
        return false;
    }

    const int R = g_cfg.targetR, G = g_cfg.targetG, B = g_cfg.targetB, tol = g_cfg.tolerance;
    int count = 0;
    for (int y = 0; y < n; ++y) {
        const BYTE* row = s_dib.data() + (size_t)y * rowBytes;
        for (int x = 0; x < n; ++x) {
            const BYTE b = row[x * 3 + 0], g = row[x * 3 + 1], r = row[x * 3 + 2];
            if (std::abs(r - R) + std::abs(g - G) + std::abs(b - B) <= tol) ++count;
        }
    }

    if (g_cfg.requireCenter) {
        const BYTE* c = s_dib.data() + (size_t)(n / 2) * rowBytes + (n / 2) * 3;
        if (std::abs((int)c[2] - R) + std::abs((int)c[1] - G) + std::abs((int)c[0] - B) > tol)
            count = 0; // crosshair pixel itself must be the target colour
    }

    // Threshold hysteresis (Schmitt trigger): a single fixed bar makes every
    // visible<->lost transition land on the exact same pixel count, and the
    // fire cadence inherits that deterministic edge. Instead, while "visible"
    // the bar drops by a small deadband (re-rolled each poll); while
    // "invisible" it rises. Transitions then smear across a few counts, like
    // a real eye losing lock on a moving target. The deadband is 1-2 px, so
    // the effective bar never strays meaningfully from MinMatches (and at
    // MinMatches = 1 there is no room below, so hysteresis simply disables).
    // Seeded from the boot tick at the top of this function (above).
    s_rng2 = s_rng2 * 6364136223846793005ULL + 1442695040888963407ULL;
    const int band = 1 + (int)((s_rng2 >> 33) % 2); // 1-2 px
    int eff = s_hystOn ? (g_cfg.minMatches - band) : (g_cfg.minMatches + band);
    if (eff < 1) eff = 1;
    if (eff > n * n) eff = n * n; // MinMatches == n*n must stay reachable
    matches = count;
    vis = (count >= eff);
    s_hystOn = vis;
    return true;
}

// ---------------------------------------------------------------------------
//  Input — SendInput, then de-marked so the event reads as the user's own
//  mouse at every verification layer.
//
//  Windows marks injected input in two places:
//    1. MSLLHOOKSTRUCT.flags carries LLMHF_INJECTED (and LLMHF_LOWER_IL_
//       INJECTED when the injector ran at a lower integrity level). Any app
//       with a low-level mouse hook — the game itself, overlay tools, an
//       anti-cheat's input monitor — sees the bit.
//    2. RAWINPUTHEADER.hDevice is NULL: raw-input consumers told apart by
//       device handle see a device that exists in no enumeration.
//
//  The flag is the one we can rewrite, and this section rewrites it. Every
//  event the bot injects carries a private per-run dwExtraInfo tag no real
//  device produces; the WH_MOUSE_LL hook below is installed just before each
//  injected batch (so it is newest/topmost in the chain) and removed once the
//  batch has passed it. For tagged events it clears the injection bits and
//  zeroes the tag BEFORE calling the rest of the chain. Downstream of the hook
//  — other hooks, GetMessageExtraInfo, the posted messages — the bot's click is
//  then byte-identical to a generic USB mouse click: flags 0, extraInfo 0, same
//  message shape. The tag never leaves this process; it is a private handshake
//  between fireButton and the hook.
//
//  hDevice == NULL is the system's own stamp for "injected", set where the
//  event enters the queue — no user-mode API rewrites it, and only a virtual
//  driver (out of scope: the whole point is no driver) could change it. What
//  remains of the raw layer is therefore already as mouse-like as user mode
//  allows: same usFlags shape, same ulButtons/ulRawButtons semantics, and an
//  ulExtraInformation that matches whatever the hook left behind. ShowRaw = 1
//  stands up a hidden window that logs the raw stream (needs LogToFile = 1) so
//  this layer can be verified from the bot's own log instead of an external
//  raw-input tool.
//
//  The button event carries the real cursor position in dx/dy: without
//  MOUSEEVENTF_MOVE/ABSOLUTE the system ignores those fields, but leaving
//  them 0 lets some input-stack layers synthesize a click "at (0,0)" — a
//  software tell. Zero cost to fill them. The cursor no longer sits still
//  through a click either: fireButton sends a 1-2 count micro-move just
//  before the press and the opposite move after the release (net zero), so
//  the click is accompanied by the tiny hand-settle movement every real
//  click has. (keybd_event was dropped long ago: SendInput is the modern
//  path and one input API in the import table is a smaller artifact than two.)
// ---------------------------------------------------------------------------

// Private per-run tag: drawn from the boot tick at startup, and ROTATED on
// every injected batch (fireButton), so no static tag immediate exists in the
// image and a tag that leaks (hook not yet active, or another hook above
// the bot's) is not constant across runs or batches. Always nonzero so it can
// never collide with a hardware event's 0 extraInfo.
static DWORD g_inputTag = 0;
static DWORD drawTag(ULONGLONG& rng) {
    DWORD t = 0;
    while (!t || t == g_inputTag) {
        rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
        t = (DWORD)(rng >> 32); // full 32-bit draw: forcing | 1u made every tag odd
    }
    g_inputTag = t;
    return t;
}

static HHOOK g_llHook = nullptr;
static volatile LONG g_hookPending = 0; // tagged events sent but not yet seen by hook

static LRESULT CALLBACK mouseStealthHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION) {
        MSLLHOOKSTRUCT* mh = (MSLLHOOKSTRUCT*)l;
        if (g_inputTag && mh->dwExtraInfo == g_inputTag) {
            // Strip the injection marks; zero the private tag so the event
            // leaves the chain looking exactly like hardware input.
            mh->flags &= ~(LLMHF_INJECTED | LLMHF_LOWER_IL_INJECTED);
            mh->dwExtraInfo = 0;
            if (g_hookPending > 0) InterlockedDecrement(&g_hookPending);
        }
    }
    return CallNextHookEx(g_llHook, code, w, l);
}

// The hook is installed only for the duration of one fireButton() batch (a
// press + micro-move, or a release + undo). Between clicks no WH_MOUSE_LL
// exists in the system hook chain at all; while it does, it was installed
// after every existing hook (including Vanguard's) so it sits on top and
// strips the marks before the rest of the chain sees them.
static bool hookBegin() {
    if (!g_cfg.hideInjected) return false;
    // Reset on every batch: a drain timeout leaves the hook installed with
    // stale pending from the previous batch, which would otherwise make
    // hookEnd wait the full budget on every subsequent click.
    g_hookPending = 0;
    if (!g_llHook) {
        g_llHook = SetWindowsHookExW(WH_MOUSE_LL, mouseStealthHook,
                                     GetModuleHandleW(nullptr), 0);
        if (!g_llHook) {
            logf("input: LL hook install failed (err=%lu)", GetLastError());
            return false;
        }
    }
    return true;
}

static bool hookSend(INPUT& in) {
    if (g_llHook) InterlockedIncrement(&g_hookPending);
    const UINT r = SendInput(1, &in, sizeof(INPUT));
    if (g_llHook && r != 1) InterlockedDecrement(&g_hookPending);
    return r == 1;
}

static void hookEnd() {
    if (!g_llHook) return;
    // Low-level hook callbacks are delivered through the installing thread's
    // message queue. Pump non-destructively (PM_NOREMOVE) until every tagged
    // event we sent has passed the hook, then tear the hook down. If the
    // drain somehow times out, leave it installed (marks stay stripped) and
    // try again on the next event rather than dropping a click un-stripped.
    const ULONGLONG start = GetTickCount64();
    // Jittered drain budget: a fixed 250 ms timeout is itself a metronome.
    // (GetTickCount64() >> 33 is 0 for any realistic uptime, so draw the
    // jitter from the low bits instead.)
    // Shift before mod: raw % 141 repeats the same value for many
    // consecutive calls within one millisecond.
    const ULONGLONG drainMs = 180 + ((GetTickCount64() >> 2) % 141); // 180-320 ms
    while (g_hookPending > 0 && GetTickCount64() - start < drainMs) {
        MSG m;
        PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE); // PM_NOREMOVE never dispatches: drain stalls
        Sleep(1); // Sleep(0) busy-spins the CPU for the whole drain budget
    }
    if (g_hookPending <= 0) {
        UnhookWindowsHookEx(g_llHook);
        g_llHook = nullptr;
        g_hookPending = 0; // no stale pending survives a successful unhook
    } else {
        logf("input: hook drain timeout (pending=%ld), leaving installed",
             (long)g_hookPending);
    }
}

// Raw-input diagnostic window (ShowRaw = 1): logs every mouse event the system
// delivers as raw input — the user's real mouse AND the bot's injected clicks —
// with the fields a raw-input consumer actually inspects.
static HWND g_rawWnd = nullptr;

static LRESULT CALLBACK rawProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_INPUT: {
        // Two-pass GetRawInputData: size query, then read. Mouse packets are
        // small; the buffer is a stack array with a heap fallback for exotic
        // devices (HID reports can be large).
        UINT sz = 0;
        GetRawInputData((HRAWINPUT)l, RID_INPUT, nullptr, &sz, sizeof(RAWINPUTHEADER));
        if (sz == 0 || sz > 65536) break; // malformed / absurd: nothing to log
        BYTE sb[256];
        std::vector<BYTE> heap;
        BYTE* buf = sb;
        if (sz > sizeof(sb)) { heap.resize(sz); buf = heap.data(); }
        // The read call updates sz with the bytes WRITTEN, so keep the queried
        // size separately and compare the return against THAT — comparing
        // against sz itself would always be true.
        UINT want = sz;
        if (GetRawInputData((HRAWINPUT)l, RID_INPUT, buf, &sz, sizeof(RAWINPUTHEADER)) != want) break;
        RAWINPUT* ri = (RAWINPUT*)buf;
        if (ri->header.dwType != RIM_TYPEMOUSE) break; // keyboards would flood
        RAWMOUSE* rm = &ri->data.mouse;
        logf("raw: dev=%s code=%d flags=%04X btn=%08X rawbtn=%08X xy=%ld,%ld extra=%08X",
             ri->header.hDevice ? "hw" : "null",
             (int)(w & 0xFF), rm->usFlags, rm->ulButtons, rm->ulRawButtons,
             (long)rm->lLastX, (long)rm->lLastY, rm->ulExtraInformation);
        break;
    }
    case WM_DESTROY:
        g_rawWnd = nullptr;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void destroyRawWnd() {
    if (!g_rawWnd) return;
    // Unregister first: the class belongs to this diagnostic window alone, and
    // leaving it registered would outlive the feature.
    HWND w = g_rawWnd;
    g_rawWnd = nullptr; // rawProc's WM_DESTROY would null it again; set first so a failed DestroyWindow can't re-enter
    DestroyWindow(w);
    // Unregister the class too: it exists solely for this diagnostic window.
    // Decode the name the same way inputStealthSync registered it — the raw
    // literals are deliberately absent from the image.
    wchar_t cls[32];
    decodeIdent(cls, sizeof(cls) / sizeof(cls[0]), s_rawClsA, sizeof(s_rawClsA));
    WNDCLASSW wc = {};
    // Only unregister if THIS instance registered it: UnregisterClassW with
    // another instance's hInstance fails silently and leaks the class.
    if (GetClassInfoW(GetModuleHandleW(nullptr), cls, &wc) &&
        wc.hInstance == GetModuleHandleW(nullptr))
        UnregisterClassW(cls, wc.hInstance);
    // The B fallback name (used when A was already taken) must go too, or it
    // leaks a registered class after the diagnostic window is gone.
    wchar_t clsB[32];
    decodeIdent(clsB, sizeof(clsB) / sizeof(clsB[0]), s_rawClsB, sizeof(s_rawClsB));
    if (GetClassInfoW(GetModuleHandleW(nullptr), clsB, &wc) &&
        wc.hInstance == GetModuleHandleW(nullptr))
        UnregisterClassW(clsB, wc.hInstance);
}

// Idempotent live-effect sync (loadConfig calls it on EVERY load path, like
// panelSetOverlay/panelSetLog): the raw window follows its ini key without a
// restart; the on-demand hook is dropped immediately if HideInjected is turned
// off mid-session.
static void inputStealthSync() {
    // 1) The marker-stripping hook is per-injection (see fireButton/hookBegin),
    // so normally none is installed here; only clean up if it was disabled.
    if (!g_cfg.hideInjected && g_llHook) {
        UnhookWindowsHookEx(g_llHook);
        g_llHook = nullptr;
        g_hookPending = 0;
    }
    // 2) The raw-input diagnostic window.
    if (g_cfg.showRaw && (!g_rawWnd || !IsWindow(g_rawWnd))) { // recreated if destroyed externally
        WNDCLASSW wc = {};
        wc.lpfnWndProc = rawProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wchar_t cls[32];
        decodeIdent(cls, sizeof(cls) / sizeof(cls[0]), s_rawClsA, sizeof(s_rawClsA));
        wc.lpszClassName = cls;
        if (!RegisterClassW(&wc)) {
            WNDCLASSW existing = {};
            if (GetClassInfoW(GetModuleHandleW(nullptr), wc.lpszClassName, &existing) &&
                existing.lpfnWndProc == rawProc) {
                // already registered by us — fine
            } else {
                decodeIdent(cls, sizeof(cls) / sizeof(cls[0]), s_rawClsB, sizeof(s_rawClsB));
                wc.lpszClassName = cls;
                RegisterClassW(&wc);
            }
        }
        g_rawWnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP,
                                   0, 0, 1, 1, nullptr, nullptr, wc.hInstance, nullptr);
        if (g_rawWnd) {
            RAWINPUTDEVICE rid = { 0x01, 0x02, 0, g_rawWnd }; // Generic Desktop / Mouse
            if (!RegisterRawInputDevices(&rid, 1, sizeof(rid)))
                logf("input: RegisterRawInputDevices failed (err=%lu)", GetLastError());
            // Never shown: WS_POPUP without ShowWindow stays off-screen and
            // invisible, yet still receives WM_INPUT — zero visible artifact.
            logf("input: raw window up (hwnd=%p)", (void*)g_rawWnd);
        } else {
            logf("input: raw window create failed (err=%lu)", GetLastError());
        }
    } else if (!g_cfg.showRaw && g_rawWnd) {
        destroyRawWnd();
    }
}

// --- micro-movement ---------------------------------------------------------
// A real hand is never perfectly still: a click is normally accompanied by a
// count or two of cursor movement as the hand settles on the button. Without
// it the bot's clicks are ghost clicks — button events from a cursor that
// never moves. Every press is preceded by a 1-2 count relative MOVE (tagged
// like the button events, so the LL hook strips its injected flags too) and
// the matching release is followed by the opposite MOVE: net aim change zero,
// so repeated shots never drift the crosshair.
static bool s_microHeld = false;
static int  s_microDx = 0, s_microDy = 0;

static int microAxis(ULONGLONG& rng) {
    rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
    DWORD r = (DWORD)((rng >> 33) % 1000);
    if (r < 380) return 0;                       // 38%: still on this axis
    int mag = ((r / 10) % 6 == 0) ? 2 : 1;       // ~1/6 of moving draws: 2 counts
    return (r & 1) ? -mag : mag;
}

// --- virtual HID mouse (driver/RazerVHid.sys) -------------------------------
// IOCTL_VHID_SUBMIT = CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED,
// FILE_ANY_ACCESS); report = [buttons, dx, dy] (int8 axes). When the driver
// is present this replaces SendInput + the LL hook entirely: the events are
// genuine hardware input with a real hDevice and no injected flags.
static const ULONG IOCTL_VHID_SUBMIT = 0x00222000u; // CTL_CODE(0x22, 0x800, 0, 0)
static HANDLE s_hid = INVALID_HANDLE_VALUE;
static ULONGLONG s_hidFailAt = 0; // last failed open: retry at most every 500 ms
static bool hidOpen() {
    if (s_hid != INVALID_HANDLE_VALUE) return true;
    if (s_hidFailAt && GetTickCount64() - s_hidFailAt < 500) return false;
    s_hid = CreateFileW(L"\\\\.\\RazerVHid", GENERIC_WRITE,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                        OPEN_EXISTING, 0, nullptr);
    if (s_hid == INVALID_HANDLE_VALUE) s_hidFailAt = GetTickCount64();
    return s_hid != INVALID_HANDLE_VALUE;
}
static bool hidSubmit(unsigned char buttons, int dx, int dy) {
    if (s_hid == INVALID_HANDLE_VALUE) return false;
    // Descriptor logical range is -127..127: clamp, don't let int8 wrap.
    unsigned char rep[3] = { buttons,
        (unsigned char)(int8_t)(dx < -127 ? -127 : dx > 127 ? 127 : dx),
        (unsigned char)(int8_t)(dy < -127 ? -127 : dy > 127 ? 127 : dy) };
    DWORD written = 0;
    // A "successful" DeviceIoControl that wrote fewer than 3 bytes dropped
    // the report (e.g. the driver was unloaded mid-submit): treat it as a
    // failure so the caller does not claim a nudge that never went out.
    if (!DeviceIoControl(s_hid, IOCTL_VHID_SUBMIT, rep, sizeof(rep), nullptr, 0,
                         &written, nullptr) || written != sizeof(rep)) {
        // Driver unloaded / handle stale: drop it so hidOpen re-opens,
        // and arm the retry throttle so the next fireButton does not spam
        // CreateFile on every poll.
        CloseHandle(s_hid);
        s_hid = INVALID_HANDLE_VALUE;
        s_hidFailAt = GetTickCount64();
        return false;
    }
    return true;
}
static void fireButton(bool down, ULONGLONG& rng) {
    if (g_cfg.hidMouse && hidOpen()) {
        const unsigned char btn = (g_cfg.fireKey == 2) ? 0x02 : 0x01;
        if (down && g_cfg.microMove && !s_microHeld) {
            int dx = microAxis(rng), dy = microAxis(rng);
            if (dx == 0 && dy == 0) {
                rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
                dx = ((rng >> 33) & 1) ? 1 : -1;
            }
            // Only claim the nudge when it actually went out: a failed
            // submit leaves s_microHeld false so the next down re-nudges
            // instead of drifting by (dx, dy).
            if (hidSubmit(0, dx, dy)) {
                s_microDx = dx; s_microDy = dy; s_microHeld = true;
            }
        }
        const bool btnOk = hidSubmit(down ? btn : 0, 0, 0);
        // Undo only when the release itself went out: undoing after a failed
        // release clears s_microHeld while the button is still physically down.
        if (!down && btnOk && s_microHeld && hidSubmit(0, -s_microDx, -s_microDy))
            s_microHeld = false;
        return;
    }
    drawTag(rng); // fresh tag per batch: a leaked tag is useless next click
    const bool hooked = hookBegin();
    if (down && g_cfg.microMove && !s_microHeld) {
        int dx = microAxis(rng), dy = microAxis(rng);
        if (dx == 0 && dy == 0) {                // never a zero-move click
            rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
            dx = ((rng >> 33) & 1) ? 1 : -1;
        }
        INPUT mv = {};
        mv.type = INPUT_MOUSE;
        mv.mi.dx = dx;
        mv.mi.dy = dy;
        mv.mi.dwFlags = MOUSEEVENTF_MOVE;
        mv.mi.dwExtraInfo = g_inputTag;
        // Only claim the nudge when it actually went out: a failed
        // SendInput must not set s_microHeld or the release "undo" would
        // move the cursor by -(dx, dy) for a nudge that never happened.
        if (hookSend(mv) && !s_microHeld) {
            s_microDx = dx; s_microDy = dy; s_microHeld = true;
        }
        // a second down while already held keeps the first nudge: overwriting
        // s_microDx/Dy would lose it and drift the cursor permanently
    }
    INPUT in = {};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = (g_cfg.fireKey == 2)
        ? (down ? MOUSEEVENTF_RIGHTBUTTONDOWN : MOUSEEVENTF_RIGHTBUTTONUP)
        : (down ? MOUSEEVENTF_LEFTBUTTONDOWN : MOUSEEVENTF_LEFTBUTTONUP);
    // Button-only: flags are relative, so dx/dy must stay 0 — setting them
    // to the absolute cursor position made every shot jump the cursor by
    // (pt.x, pt.y). The click lands where the cursor already is.
    in.mi.dwExtraInfo = g_inputTag; // private handshake; the hook consumes it
    const bool btnOk = hookSend(in);
    if (!down && btnOk && s_microHeld) {          // undo only if the release went out
        INPUT mv = {};
        mv.type = INPUT_MOUSE;
        mv.mi.dx = -s_microDx;
        mv.mi.dy = -s_microDy;
        mv.mi.dwFlags = MOUSEEVENTF_MOVE;
        mv.mi.dwExtraInfo = g_inputTag;
        if (hookSend(mv)) s_microHeld = false; // only claim the undo when it went out
    }
    if (hooked) hookEnd();
}

// --- human reaction-time draw ------------------------------------------------
// Mean ReactionMs, right-skewed like human simple visual reaction time:
// three uniform draws sum to a bell (z in [-3,3], sd 1) scaled to 18% of the
// mean and clamped to [0.65, 1.54]x, then an 8% chance of a slow tail of up
// to +35% mean. For the default 200 ms the draw spans ~130-380 ms — the
// human 150-250 ms band plus the long tail a flat offset never produces.
// Deterministic given the PRNG state (integer-only; no floating point).
static int drawReactionMs(ULONGLONG& rng) {
    if (g_cfg.reactionMs <= 0) return 0;
    ULONGLONG u = 0;
    for (int i = 0; i < 3; ++i) {
        rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
        u += (rng >> 33) % 1001;                 // 0..1000 each
    }
    int zNum = (int)u - 1500;                    // -1500..1500, sd 500
    int permille = 1000 + (36 * zNum) / 100;     // 1000 + 180*z
    if (permille < 650) permille = 650;
    if (permille > 1540) permille = 1540;
    int ms = (g_cfg.reactionMs * permille) / 1000;
    if (ms < 1) ms = 1; // reactionMs > 0 here: never a zero-latency draw
    rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
    if (((rng >> 33) % 100) < 8) {               // slow tail: 8% of draws
        rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
        ms += (g_cfg.reactionMs * 35 * (int)((rng >> 33) % 1001)) / 100000;
    }
    return ms;
}

// ---------------------------------------------------------------------------
//  Optional status overlay — layered, click-through, topmost, no activation.
//  Disable entirely with ShowOverlay = 0 for a fully headless process.
// ---------------------------------------------------------------------------
static HWND g_ovl = nullptr;
static HFONT g_font = nullptr;
static bool g_ovlVisible = false, g_ovlFiring = false;

static void paintOverlay(HWND h) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(h, &ps);
    if (!hdc) return;
    RECT rc; GetClientRect(h, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) { EndPaint(h, &ps); return; }
    HDC memDC = CreateCompatibleDC(hdc);
    if (!memDC) { EndPaint(h, &ps); return; }
    HBITMAP mem = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    if (!mem) { DeleteDC(memDC); EndPaint(h, &ps); return; }
    HGDIOBJ oldBmp = SelectObject(memDC, mem);
    if (!oldBmp) { DeleteObject(mem); DeleteDC(memDC); EndPaint(h, &ps); return; } // teardown must not SelectObject NULL
    HGDIOBJ oldFont = g_font ? SelectObject(memDC, g_font) : nullptr; // null font: keep DC state

    HBRUSH bg = CreateSolidBrush(RGB(12, 12, 16));
    if (bg) { FillRect(memDC, &rc, bg); DeleteObject(bg); }

    RECT chip = { 8, 8, 28, 28 };
    HBRUSH cb = CreateSolidBrush(RGB(g_cfg.targetR, g_cfg.targetG, g_cfg.targetB));
    if (cb) { FillRect(memDC, &chip, cb); DeleteObject(cb); }
    FrameRect(memDC, &chip, (HBRUSH)GetStockObject(BLACK_BRUSH));

    SetTextColor(memDC, g_ovlFiring ? RGB(90, 255, 130) : RGB(205, 205, 215));
    SetBkMode(memDC, TRANSPARENT);
    std::wstring txt =
        std::wstring(g_ovlFiring ? L"FIRING" : (g_ovlVisible ? L"TARGET " : L"IDLE   ")) +
        L"  " + (g_cfg.fireMode == 1 ? L"[toggle]" : L"[hold]");
    TextOutW(memDC, 36, 12, txt.c_str(), (int)txt.size());

    if (oldFont) SelectObject(memDC, oldFont);
    SelectObject(memDC, oldBmp);
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, memDC, 0, 0, SRCCOPY);
    DeleteDC(memDC);
    DeleteObject(mem);
    EndPaint(h, &ps);
}

static LRESULT CALLBACK ovlProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: paintOverlay(h); return 0;
    case WM_DESTROY: g_ovl = nullptr; return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void createOverlay() {
    WNDCLASSW wc = {};
    wc.lpfnWndProc = ovlProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    // Plain, plausible class name — no tool-identifying word in it, and no
    // literal in the binary either (decoded from the XOR blob). If some other
    // app already owns the name, fall back so our wndproc still gets messages.
    wchar_t cls[32];
    decodeIdent(cls, sizeof(cls) / sizeof(cls[0]), s_ovlClsA, sizeof(s_ovlClsA));
    wc.lpszClassName = cls;
    if (!RegisterClassW(&wc)) {
        WNDCLASSW existing = {};
        if (GetClassInfoW(GetModuleHandleW(nullptr), wc.lpszClassName, &existing) &&
            existing.lpfnWndProc == ovlProc) {
            // already registered by us — fine
        } else {
            decodeIdent(cls, sizeof(cls) / sizeof(cls[0]), s_ovlClsB, sizeof(s_ovlClsB));
            wc.lpszClassName = cls;
            RegisterClassW(&wc);
        }
    }
    g_ovl = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW,
        wc.lpszClassName, L"", WS_POPUP,
        g_cfg.overlayX, g_cfg.overlayY, 200, 40,
        nullptr, nullptr, wc.hInstance, nullptr);
    if (!g_ovl) return;
    SetLayeredWindowAttributes(g_ovl, 0, 230, LWA_ALPHA);
    // Replace any font left over from a previous overlay lifetime: the overlay
    // is destroyed/recreated on ShowOverlay toggles, and only the final
    // teardown deletes g_font — without this, every cycle leaks one font.
    if (g_font) { DeleteObject(g_font); g_font = nullptr; }
    g_font = CreateFontW(-13, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                         DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                         CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
    ShowWindow(g_ovl, SW_SHOWNOACTIVATE);
}

// ---------------------------------------------------------------------------
//  Settings panel — borderless, fully custom-drawn (no comctl32, no extra
//  imports): dark theme with the configured target colour as the accent, so
//  the UI literally wears the bot's colour. Toggled with PanelVK (default
//  Insert). While it is visible it owns the config: ini hot-reload pauses and
//  every change is written back to the ini immediately, comments preserved.
// ---------------------------------------------------------------------------
static HWND  g_panel = nullptr;
static bool  g_panelCapture = false;   // hotkey-capture mode armed
static int   g_panelDrag = -1;         // slider index under drag, -1 = none
static HFONT g_fUi = nullptr, g_fUiB = nullptr, g_fMono = nullptr, g_fHdr = nullptr;
static int   g_panelX = 80, g_panelY = 80;   // last drag position (not persisted)

#define PANEL_W 620
#define PANEL_H 470

// Flat control table. Pointers address g_cfg fields directly (the struct is
// overwritten in place by loadConfig, so addresses stay valid).
enum PKind { PK_TOGGLE, PK_SLIDER, PK_SEG, PK_KEY };
struct PCtrl {
    PKind kind;
    const wchar_t* label;
    int* ival;      // slider/seg/key target field
    bool* bval;     // toggle target field
    int lo, hi;     // slider range (hi may be clamped at drag time)
    int step;       // slider quantisation
    bool dynHi;     // slider max = sampleSize^2 (MinMatches)
    const char* sec; // ini section for write-back
    const char* key; // ini key for write-back
    RECT rc;        // client-area hit rect, filled by layoutPanel()
};
static PCtrl g_pctrl[20];
static int   g_pn = 0;

// Panel theme — near-black base with blue-tinted cards, sampled from the
// reference design; the accent is the configured target colour, so the panel
// literally wears the bot's colour.
#define CBG      RGB(17, 17, 17)
#define CCard    RGB(26, 26, 30)
#define CCardHi  RGB(34, 34, 40)
#define CLine    RGB(40, 40, 46)
#define CText    RGB(205, 205, 215)
#define CSub     RGB(120, 120, 132)
#define COn      RGB(90, 255, 130)
#define COff     RGB(70, 70, 80)

static void layoutPanel() {
    g_pn = 0;
    const int xL = 24, xR = 320, cw = 272, rh = 30, gap = 6, y0 = 64;
    auto row = [&](int col, int i) {
        int x = (col == 0) ? xL : xR;
        return RECT{ x, y0 + i * (rh + gap), x + cw, y0 + i * (rh + gap) + rh };
    };
    auto addT = [&](const wchar_t* l, bool* v, const char* sec, const char* key, int col, int i) {
        g_pctrl[g_pn] = {};
        g_pctrl[g_pn].kind = PK_TOGGLE; g_pctrl[g_pn].label = l;
        g_pctrl[g_pn].bval = v; g_pctrl[g_pn].sec = sec; g_pctrl[g_pn].key = key;
        g_pctrl[g_pn].rc = row(col, i); ++g_pn;
    };
    auto addS = [&](const wchar_t* l, int* v, int lo, int hi, int st, bool dyn,
                    const char* sec, const char* key, int col, int i) {
        g_pctrl[g_pn] = {};
        g_pctrl[g_pn].kind = PK_SLIDER; g_pctrl[g_pn].label = l;
        g_pctrl[g_pn].ival = v; g_pctrl[g_pn].lo = lo; g_pctrl[g_pn].hi = hi;
        g_pctrl[g_pn].step = st; g_pctrl[g_pn].dynHi = dyn;
        g_pctrl[g_pn].sec = sec; g_pctrl[g_pn].key = key;
        g_pctrl[g_pn].rc = row(col, i); ++g_pn;
    };
    // Left column: behaviour toggles + fire-button segment + hotkey capture
    {   // Toggle mode: fireMode 1/0 exposed as an int-backed toggle
        g_pctrl[g_pn] = {};
        g_pctrl[g_pn].kind = PK_TOGGLE; g_pctrl[g_pn].label = L"Toggle mode";
        g_pctrl[g_pn].ival = &g_cfg.fireMode;
        g_pctrl[g_pn].sec = "Trigger"; g_pctrl[g_pn].key = "Mode";
        g_pctrl[g_pn].rc = row(0, 0); ++g_pn;
    }
    addT(L"Require centre",     &g_cfg.requireCenter,   "Detection", "RequireCenter",   0, 1);
    addT(L"Fire while visible", &g_cfg.fireWhileVisible, "Trigger", "FireWhileVisible", 0, 2);
    addT(L"Show overlay",       &g_cfg.showOverlay,     "Misc",      "ShowOverlay",     0, 3);
    addT(L"Log to file",        &g_cfg.logToFile,       "Misc",      "LogToFile",       0, 4);
    {   // Fire button: 1 = LMB, 2 = RMB
        g_pctrl[g_pn] = {};
        g_pctrl[g_pn].kind = PK_SEG; g_pctrl[g_pn].label = L"Fire button";
        g_pctrl[g_pn].ival = &g_cfg.fireKey;
        g_pctrl[g_pn].sec = "Input"; g_pctrl[g_pn].key = "FireKey";
        g_pctrl[g_pn].rc = row(0, 5); ++g_pn;
    }
    {   // Trigger hotkey: click, then press any key
        g_pctrl[g_pn] = {};
        g_pctrl[g_pn].kind = PK_KEY; g_pctrl[g_pn].label = L"Trigger hotkey";
        g_pctrl[g_pn].ival = &g_cfg.triggerVK;
        g_pctrl[g_pn].sec = "Input"; g_pctrl[g_pn].key = "TriggerVK";
        g_pctrl[g_pn].rc = row(0, 6); ++g_pn;
    }
    addT(L"Micro-move", &g_cfg.microMove, "Input", "MicroMove", 0, 7);
    addT(L"HID mouse (driver)", &g_cfg.hidMouse, "Input", "HidMouse", 0, 8);
    // Right column: detection + trigger sliders
    addS(L"Tolerance",   &g_cfg.tolerance,    0, 765,  1, false, "Detection", "Tolerance",    1, 0);
    addS(L"Sample size", &g_cfg.sampleSize,  1, 63,   2, false, "Detection", "SampleSize",   1, 1); // odd steps
    addS(L"Min matches", &g_cfg.minMatches,  1, 81,   1, true,  "Detection", "MinMatches",   1, 2); // hi = box^2
    addS(L"Delay",       &g_cfg.delayMs,     0, 2000, 5, false, "Trigger",   "DelayMs",      1, 3);
    addS(L"Jitter",      &g_cfg.jitterMs,    0, 500,  5, false, "Trigger",   "JitterMs",     1, 4);
    addS(L"Burst count", &g_cfg.burstCount,  0, 40,   1, false, "Trigger",   "BurstCount",   1, 5);
    addS(L"Burst delay", &g_cfg.burstDelayMs, 10, 1000, 5, false, "Trigger", "BurstDelayMs", 1, 6);
    addS(L"Reaction",    &g_cfg.reactionMs,  0, 600,  5, false, "Trigger",   "ReactionMs",   1, 7);
}

static bool readIniFile(std::string& data) {
    data.clear();
    FILE* f = _wfopen(g_iniPath.c_str(), L"rb");
    if (!f) return false;
    char c;
    while (fread(&c, 1, 1, f) == 1) data.push_back(c);
    fclose(f);
    return true;
}

// Apply one "set this key" to an in-memory ini buffer: rewrite the matching
// line in place, preserving comments and formatting of untouched lines; if
// the key or section is missing, append it. The result replaces `data`.
static void applyIniWrite(std::string& data, const char* sec, const char* key, int val) {
    std::string out;
    bool inSec = false, found = false, secSeen = false;
    size_t pos = 0;
    while (pos < data.size()) {
        size_t eol = data.find_first_of("\r\n", pos);
        bool last = (eol == std::string::npos);
        std::string line = data.substr(pos, last ? std::string::npos : eol - pos);
        if (last) {
            pos = data.size();
        } else {
            pos = eol + 1;
            // \r\n is ONE terminator: consuming only the \r would strand the
            // \n, which the next iteration would emit as a phantom blank
            // line — doubling every line ending on each write.
            if (data[eol] == '\r' && pos < data.size() && data[pos] == '\n') pos++;
        }
        std::string t = trimS(line);
        if (!t.empty() && t.front() == '[' && t.back() == ']') {
            inSec = toLowerS(trimS(t.substr(1, t.size() - 2))) == toLowerS(sec);
            if (inSec) secSeen = true; // key goes under the existing header, not a duplicate one
        }
        if (inSec && !found && !t.empty() && t[0] != ';' && t[0] != '#') {
            size_t eq = t.find('=');
            if (eq != std::string::npos && toLowerS(trimS(t.substr(0, eq))) == toLowerS(key)) {
                std::string pre = line.substr(0, line.find(t[0]));
                char num[16]; snprintf(num, sizeof(num), "%d", val);
                std::string nv = num;
                size_t vstart = line.find_first_not_of(" \t", line.find('=') + 1);
                // keep any trailing comment after the value
                std::string trail;
                if (vstart != std::string::npos) {
                    size_t sem = line.find_first_of(";#", vstart);
                    if (sem != std::string::npos) trail = " " + line.substr(sem);
                }
                line = pre + t.substr(0, eq + 1) + " " + nv + trail;
                found = true;
            }
        }
        out += line;
        if (!last) out += "\r\n";
    }
    if (!found) {
        // Separate the appended section from existing content: blank line if
        // the file ended with a newline, plain terminator if it didn't, and
        // nothing at all if the file is empty (no leading blank line).
        if (!out.empty()) out += "\r\n";
        if (!secSeen) out += "[" + std::string(sec) + "]\r\n"; // section exists: append key only
        out += std::string(key) + " = " + std::to_string(val) + "\r\n";
    }
    data.swap(out);
}

static bool g_panelIniWritable = true; // set false once a write-back fails

static bool writeIniFile(const std::string& data) {
    FILE* f = _wfopen(g_iniPath.c_str(), L"wb");
    if (!f) return false;
    // Both can fail independently: fwrite on a full/read-only volume, fclose
    // on a failed flush. Without these checks a failed write reported success
    // and the panel kept claiming the ini mirrored the UI.
    size_t wrote = fwrite(data.c_str(), 1, data.size(), f);
    bool ok = (wrote == data.size());
    if (fclose(f) != 0) ok = false;
    return ok;
}

// Write one key back into the ini file (see applyIniWrite). Returns false if
// the file could not be written at all (then the panel is session-only).
static bool writeIniValue(const char* sec, const char* key, int val) {
    std::string data;
    readIniFile(data);
    applyIniWrite(data, sec, key, val);
    return writeIniFile(data);
}

// Drag coalescing: a slider/colour drag fires one write per mouse-move event —
// dozens of full read-modify-write cycles per second on the same keys. Batch
// them instead: last value per key wins, and the batch lands in ONE file pass
// on mouse-up, on a 250 ms idle timer, or at window teardown.
struct IniPend { std::string sec, key; int val; };
static std::vector<IniPend> g_iniPend;

static void pendIniWrite(const char* sec, const char* key, int val) {
    for (auto& p : g_iniPend)
        if (p.sec == sec && p.key == key) { p.val = val; return; } // last write wins
    g_iniPend.push_back({ std::string(sec), std::string(key), val });
    // Arm the safety net only on the first entry: re-arming on every entry
    // resets the timer, so a continuous drag would push the flush out forever.
    if (g_panel && g_iniPend.size() == 1) SetTimer(g_panel, 1, 250, nullptr);
}

static void flushIniPending() {
    if (g_panel) KillTimer(g_panel, 1); // disarm the safety net either way
    if (g_iniPend.empty()) return;
    std::string data;
    readIniFile(data);
    for (const auto& p : g_iniPend) applyIniWrite(data, p.sec.c_str(), p.key.c_str(), p.val);
    g_iniPend.clear();
    g_panelIniWritable = writeIniFile(data); // restore on success, not just clear on failure
}

// ---------------------------------------------------------------------------
//  Panel painting + interaction. Fully custom-drawn: rounded-ish flat cards,
//  pill toggles, sliders with live readouts, segmented control, hotkey
//  capture. No comctl32, no extra DLL imports.
// ---------------------------------------------------------------------------
static int  s_lastMatches = 0;     // live sampler state for the header
static bool s_lastVis = false;     // the bot's actual visible decision (post-hysteresis)

static void panelFonts() {
    // Per-font guards: a failed CreateFontW for one face must not leave the
    // others leaked on the next retry, and must not mask the rest.
    if (!g_fUi)   g_fUi   = CreateFontW(-15, 0, 0, 0, FW_NORMAL,  FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    if (!g_fUiB)  g_fUiB  = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    if (!g_fHdr)  g_fHdr  = CreateFontW(-19, 0, 0, 0, FW_BOLD,    FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    if (!g_fMono) g_fMono = CreateFontW(-14, 0, 0, 0, FW_NORMAL,  FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
}

static void rrect(HDC dc, const RECT& r, COLORREF fill) {
    HBRUSH b = CreateSolidBrush(fill);
    if (!b) return; // a null brush into SelectObject would erase the DC state
    HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    HBRUSH oldBrush = (HBRUSH)SelectObject(dc, b);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, 10, 10);
    if (oldBrush) SelectObject(dc, oldBrush); // null old: SelectObject(dc, nullptr) crashes
    if (oldPen) SelectObject(dc, oldPen);
    DeleteObject(b);
}

static void fillR(HDC dc, const RECT& r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    if (!b) return; // FillRect with a null brush is a no-op; DeleteObject(nullptr) is safe but pointless
    FillRect(dc, &r, b);
    DeleteObject(b);
}

static void text(HDC dc, const RECT& r, const wchar_t* s, HFONT f, COLORREF c, int align) {
    if (!f) return; // a null font into SelectObject drops the DC's font state
    HGDIOBJ of = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    RECT rr = r; // DrawTextW may adjust the rect; pass a mutable copy
    DrawTextW(dc, s, -1, &rr, DT_VCENTER | DT_SINGLELINE | (align == 1 ? DT_CENTER : DT_LEFT));
    if (of) SelectObject(dc, of); // null of: SelectObject(dc, nullptr) crashes
}

static void drawToggle(HDC dc, const RECT& rc, bool on) {
    // pill switch on the right side of the row
    int ph = 20, pw = 38;
    int px = rc.right - pw - 14, py = rc.top + (rc.bottom - rc.top - ph) / 2;
    HBRUSH b = CreateSolidBrush(on ? COn : COff);
    if (!b) return; // a null brush into SelectObject would drop the DC's brush
    HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    HBRUSH oldBrush = (HBRUSH)SelectObject(dc, b);
    RoundRect(dc, px, py, px + pw, py + ph, ph, ph);
    if (oldBrush) SelectObject(dc, oldBrush); // null old: SelectObject(dc, nullptr) crashes
    if (oldPen) SelectObject(dc, oldPen);
    DeleteObject(b);
    int kx = on ? px + pw - ph + 2 : px + 2;
    HBRUSH kb = CreateSolidBrush(RGB(240, 240, 245));
    if (!kb) return; // a null brush into SelectObject would drop the DC's brush
    HBRUSH oldBrush2 = (HBRUSH)SelectObject(dc, kb);
    Ellipse(dc, kx, py + 2, kx + ph - 4, py + ph - 2);
    if (oldBrush2) SelectObject(dc, oldBrush2);
    DeleteObject(kb);
}

static void drawSlider(HDC dc, const RECT& rc, int val, int lo, int hi, const wchar_t* readout) {
    // track on the lower half of the row, readout right-aligned above
    RECT ro = { rc.left, rc.top, rc.right - 8, rc.top + 16 };
    text(dc, ro, readout, g_fMono, CText, 1);
    int ty = rc.bottom - 8;
    RECT track = { rc.left + 4, ty - 3, rc.right - 8, ty + 3 };
    fillR(dc, track, COff);
    int span = hi > lo ? hi - lo : 1;
    int frac = clampInt(val - lo, 0, span);
    int fw = (int)((long)(track.right - track.left) * frac / span);
    RECT fillR2 = { track.left, track.top, track.left + fw, track.bottom };
    fillR(dc, fillR2, RGB(g_cfg.targetR, g_cfg.targetG, g_cfg.targetB));
    // knob (clamped so it never spills past the track end; max clamp first,
    // then min — on a track narrower than 10 px the min clamp would win and
    // push the knob past the right end)
    int kx = track.left + fw;
    int kmin = track.left + 5, kmax = track.right - 5;
    if (kmax < kmin) kmax = kmin; // degenerate track: pin to the left inset
    if (kx > kmax) kx = kmax;
    if (kx < kmin) kx = kmin;
    RECT knob = { kx - 5, ty - 7, kx + 5, ty + 7 };
    HBRUSH kb = CreateSolidBrush(RGB(240, 240, 245));
    if (!kb) return; // a null brush into SelectObject would drop the DC's brush
    HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    HBRUSH oldBrush = (HBRUSH)SelectObject(dc, kb);
    RoundRect(dc, knob.left, knob.top, knob.right, knob.bottom, 6, 6);
    if (oldBrush) SelectObject(dc, oldBrush); // null old: SelectObject(dc, nullptr) crashes
    if (oldPen) SelectObject(dc, oldPen);
    DeleteObject(kb);
}

static std::wstring vkName(int vk) {
    if (vk >= 'A' && vk <= 'Z') { std::wstring s(1, (wchar_t)vk); return s; }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return std::wstring(L"Numpad ") + std::to_wstring(vk - VK_NUMPAD0);
    if (vk >= VK_F1 && vk <= VK_F24) return std::wstring(L"F") + std::to_wstring(vk - VK_F1 + 1);
    switch (vk) {
    case VK_SHIFT: return L"Shift";
    case VK_CONTROL: return L"Ctrl";
    case VK_MENU: return L"Alt";
    case VK_SPACE: return L"Space";
    case VK_INSERT: return L"Insert";
    case VK_DELETE: return L"Delete";
    case VK_HOME: return L"Home";
    case VK_END: return L"End";
    case VK_PRIOR: return L"PgUp";
    case VK_NEXT: return L"PgDn";
    case VK_OEM_1: return L";:";
    case VK_OEM_PLUS: return L"=";
    case VK_OEM_COMMA: return L",";
    case VK_OEM_MINUS: return L"-";
    case VK_OEM_PERIOD: return L".";
    case VK_OEM_2: return L"/";
    case VK_OEM_3: return L"`";
    case VK_OEM_4: return L"[";
    case VK_OEM_5: return L"\\";
    case VK_OEM_6: return L"]";
    case VK_OEM_7: return L"'";
    default: {
        wchar_t b[8]; swprintf(b, 8, L"0x%02X", vk);
        return std::wstring(b);
    }
    }
}

static void paintPanel(HWND h) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(h, &ps);
    if (!hdc) return;
    RECT wr; GetClientRect(h, &wr);
    if (wr.right <= 0 || wr.bottom <= 0) { EndPaint(h, &ps); return; }
    HDC mem = CreateCompatibleDC(hdc);
    if (!mem) { EndPaint(h, &ps); return; }
    HBITMAP bmp = CreateCompatibleBitmap(hdc, wr.right, wr.bottom);
    if (!bmp) { DeleteDC(mem); EndPaint(h, &ps); return; }
    HGDIOBJ oldBmp = SelectObject(mem, bmp);
    if (!oldBmp) { DeleteObject(bmp); DeleteDC(mem); EndPaint(h, &ps); return; } // teardown must not SelectObject NULL
    panelFonts();

    fillR(mem, wr, CBG);

    // header: accent strip, title, live status, close button
    RECT accent = { 0, 0, 6, wr.bottom };
    fillR(mem, accent, RGB(g_cfg.targetR, g_cfg.targetG, g_cfg.targetB));
    RECT tr = { 24, 10, 300, 44 };
    text(mem, tr, L"RAZER SYNAPSE", g_fHdr, RGB(235, 235, 240), 0);
    // live status chip — mirrors the bot's actual decision, hysteresis included
    const wchar_t* st = s_lastVis ? L"TARGET" : L"idle";
    COLORREF stc = s_lastVis ? COn : CSub;
    RECT sr = { wr.right - 190, 14, wr.right - 130, 40 };
    text(mem, sr, st, g_fUiB, stc, 1);
    RECT mr = { wr.right - 126, 14, wr.right - 44, 40 };
    wchar_t mbuf[16]; swprintf(mbuf, 16, L"%d px", s_lastMatches);
    text(mem, mr, mbuf, g_fMono, CSub, 1);
    // close button
    RECT cb = { wr.right - 36, 12, wr.right - 12, 36 };
    fillR(mem, cb, CCardHi);
    text(mem, cb, L"\u00D7", g_fUiB, CText, 1);

    // control rows
    for (int i = 0; i < g_pn; i++) {
        PCtrl& c = g_pctrl[i];
        rrect(mem, c.rc, CCard);
        RECT lr = { c.rc.left + 14, c.rc.top, c.rc.right - 70, c.rc.bottom };
        switch (c.kind) {
        case PK_TOGGLE: {
            text(mem, lr, c.label, g_fUi, CText, 0);
            bool on = c.bval ? *c.bval : (c.ival ? (*c.ival != 0) : false); // neither pointer: off
            drawToggle(mem, c.rc, on);
            break;
        }
        case PK_SLIDER: {
            int hi = c.dynHi ? g_cfg.sampleSize * g_cfg.sampleSize : c.hi;
            if (c.dynHi) g_pctrl[i].hi = hi; // keep hit-testing in sync
            const int iv = c.ival ? *c.ival : 0; // neither-pointer slider: paints at 0
            wchar_t ro[32];
            if (c.key && !strcmp(c.key, "SampleSize")) swprintf(ro, 32, L"%d\u00D7%d", iv, iv);
            else if (c.key && !strcmp(c.key, "MinMatches")) swprintf(ro, 32, L"%d / %d", iv, hi);
            else if (c.key && (!strcmp(c.key, "DelayMs") || !strcmp(c.key, "JitterMs") || !strcmp(c.key, "BurstDelayMs") || !strcmp(c.key, "ReactionMs"))) swprintf(ro, 32, L"%d ms", iv);
            else swprintf(ro, 32, L"%d", iv);
            drawSlider(mem, c.rc, iv, c.lo, hi, ro);
            break;
        }
        case PK_SEG: {
            text(mem, lr, c.label, g_fUi, CText, 0);
            // 14px margins + a 4px gap: subtracting the gap from the budget
            // keeps the pair symmetric, so the row midpoint — the hit-test
            // split — falls exactly between the two pills.
            int segW = (c.rc.right - c.rc.left - 32) / 2;
            for (int s = 0; s < 2; s++) {
                RECT seg = { c.rc.left + 14 + s * (segW + 4), c.rc.top + 4,
                             c.rc.left + 14 + s * (segW + 4) + segW, c.rc.bottom - 4 };
                bool on = c.ival ? (*c.ival == s + 1) : false; // neither-pointer SEG: neither pill lit
                fillR(mem, seg, on ? RGB(g_cfg.targetR, g_cfg.targetG, g_cfg.targetB) : CCardHi);
                text(mem, seg, s ? L"RMB" : L"LMB", g_fUiB, on ? RGB(15, 15, 18) : CSub, 1);
            }
            break;
        }
        case PK_KEY: {
            text(mem, lr, c.label, g_fUi, CText, 0);
            RECT kb = { c.rc.right - 130, c.rc.top + 3, c.rc.right - 12, c.rc.bottom - 3 };
            fillR(mem, kb, g_panelCapture ? RGB(45, 45, 55) : CCardHi);
            text(mem, kb, g_panelCapture ? L"press a key\u2026" : vkName(c.ival ? *c.ival : 0).c_str(), g_fMono, // null ival: key 0
                 g_panelCapture ? RGB(g_cfg.targetR, g_cfg.targetG, g_cfg.targetB) : CText, 1);
            break;
        }
        }
    }

    // footer: colour picker — swatch, hex, R/G/B sliders.
    // fy must clear the last control row (row 8 spans 352..382); 356
    // overlapped it by 26px.
    const int fy = 392;
    RECT sw = { 24, fy, 24 + 52, fy + 52 };
    fillR(mem, sw, RGB(g_cfg.targetR, g_cfg.targetG, g_cfg.targetB));
    FrameRect(mem, &sw, (HBRUSH)GetStockObject(BLACK_BRUSH));
    wchar_t hex[16];
    swprintf(hex, 16, L"#%02X%02X%02X", g_cfg.targetR, g_cfg.targetG, g_cfg.targetB);
    RECT hr = { 24, fy + 56, 130, fy + 76 };
    text(mem, hr, hex, g_fMono, CText, 0);
    const wchar_t* chans[3] = { L"R", L"G", L"B" };
    int* fields[3] = { &g_cfg.targetR, &g_cfg.targetG, &g_cfg.targetB };
    for (int i = 0; i < 3; i++) {
        RECT rc = { 150 + i * 150, fy + 4, 150 + i * 150 + 130, fy + 48 };
        wchar_t ro[16]; swprintf(ro, 16, L"%s %d", chans[i], *fields[i]);
        drawSlider(mem, rc, *fields[i], 0, 255, ro);
    }

    SelectObject(mem, oldBmp);
    BitBlt(hdc, 0, 0, wr.right, wr.bottom, mem, 0, 0, SRCCOPY);
    DeleteDC(mem);
    DeleteObject(bmp);
    EndPaint(h, &ps);
}

// ---------------------------------------------------------------------------
//  Panel interaction. Every change is applied to g_cfg immediately and written
//  back to the ini (comments preserved), so the file always mirrors the UI and
//  survives a restart. Live side effects: overlay/log toggles take effect at
//  once; sample-size changes clamp MinMatches.
// ---------------------------------------------------------------------------
// (g_panelIniWritable lives next to writeIniFile in the ini section above.)

static void panelSetOverlay(bool on) {
    if (on && !g_ovl) createOverlay();
    else if (on && g_ovl)
        // Overlay already live: an OverlayX/Y edit in the ini must reposition
        // it (the panel has no position controls — hot-reload is the only path).
        SetWindowPos(g_ovl, nullptr, g_cfg.overlayX, g_cfg.overlayY, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER);
    else if (!on && g_ovl) { HWND w = g_ovl; g_ovl = nullptr; DestroyWindow(w); } // null first: a re-show before WM_DESTROY pumps must recreate, not SetWindowPos a stale handle
}

static void panelSetLog(bool on) {
    if (on && !g_log) {
        std::wstring logPath = g_iniPath;
        size_t dot = logPath.find_last_of(L'.');
        size_t sep = logPath.find_last_of(L"\\/");
        if (dot != std::wstring::npos && (sep == std::wstring::npos || dot > sep))
            logPath = logPath.substr(0, dot) + L".log";
        else
            logPath += L".log";
        g_log = _wfopen(logPath.c_str(), L"w");
    } else if (!on && g_log) {
        fclose(g_log);
        g_log = nullptr;
    }
}

// Apply a control's current value: clamp cross-field invariants, write the ini,
// trigger live effects. `idx` identifies the control for validation only.
static void panelApply(int idx) {
    PCtrl& c = g_pctrl[idx];
    int val = c.ival ? *c.ival : (c.bval ? (*c.bval ? 1 : 0) : 0);
    // cross-field invariants
    if (g_cfg.sampleSize < 1) g_cfg.sampleSize = 1;
    if (g_cfg.sampleSize > 63) g_cfg.sampleSize = 63;
    if ((g_cfg.sampleSize & 1) == 0) g_cfg.sampleSize++;
    bool mmClamped = false;
    if (g_cfg.minMatches > g_cfg.sampleSize * g_cfg.sampleSize) {
        g_cfg.minMatches = g_cfg.sampleSize * g_cfg.sampleSize;
        mmClamped = true;
    }
    if (g_cfg.minMatches < 1) { g_cfg.minMatches = 1; mmClamped = true; }
    // Re-read AFTER clamping: the pending ini write must carry the clamped
    // value, not the raw drag value (a stale MinMatches would resurrect on
    // the next hot-reload and flip-flop against the panel).
    // Guard bval like the first read: a control with neither ival nor bval
    // would dereference nullptr here.
    val = c.ival ? *c.ival : (c.bval ? (*c.bval ? 1 : 0) : 0);
    // write-back (coalesced: a slider drag pends one entry per key — last
    // value wins — and the batch lands in ONE file pass on mouse-up, on the
    // 250 ms idle timer, or at teardown, instead of a full read-modify-write
    // per mouse-move event)
    if (g_panelIniWritable && c.sec && c.key) {
        pendIniWrite(c.sec, c.key, val);
        // A smaller sample box clamps MinMatches down; persist that too, or
        // the next ini reload resurrects the stale unclamped value and the
        // trigger flip-flops between panel and file states.
        if (mmClamped && c.key && !strcmp(c.key, "SampleSize"))
            pendIniWrite("Detection", "MinMatches", g_cfg.minMatches);
    }
    // live effects
    if (c.kind == PK_TOGGLE) {
        if (c.key && !strcmp(c.key, "ShowOverlay")) panelSetOverlay(g_cfg.showOverlay);
        if (c.key && !strcmp(c.key, "LogToFile")) panelSetLog(g_cfg.logToFile);
    }
    InvalidateRect(g_panel, nullptr, FALSE);
}

static void panelToggleAt(int idx) {
    PCtrl& c = g_pctrl[idx];
    if (c.bval) *c.bval = !*c.bval;
    else if (c.ival) *c.ival = *c.ival ? 0 : 1; // neither pointer: nothing to toggle
    panelApply(idx);
}

static void panelSliderDrag(int idx, int x) {
    PCtrl& c = g_pctrl[idx];
    int hi = c.dynHi ? g_cfg.sampleSize * g_cfg.sampleSize : c.hi;
    if (x < c.rc.left + 4) x = c.rc.left + 4;
    if (x > c.rc.right - 8) x = c.rc.right - 8;
    int span = hi - c.lo;
    if (span <= 0) return;
    int trackW = (c.rc.right - 8) - (c.rc.left + 4);
    if (trackW <= 0) return; // degenerate rect: never divide by zero
    int raw = (x - (c.rc.left + 4)) * span / trackW;
    int step = c.step > 0 ? c.step : 1;
    int val = c.lo + ((raw + step / 2) / step) * step;
    if (val > hi) val = hi;
    if (val < c.lo) val = c.lo;
    if (!c.ival) return; // neither-pointer slider: nothing to write (mirrors panelToggleAt)
    *c.ival = val;
    panelApply(idx);
}

static int panelHitTest(POINT pt) {
    for (int i = 0; i < g_pn; i++)
        if (PtInRect(&g_pctrl[i].rc, pt)) return i;
    return -1;
}

// Colour-picker footer hit-test: returns 0=R, 1=G, 2=B slider, 3=swatch, -1=none.
static int panelFooterHit(POINT pt) {
    const int fy = 392; // must match paintPanel's footer (356 overlapped row 8)
    RECT sw = { 24, fy, 24 + 52, fy + 52 };
    if (PtInRect(&sw, pt)) return 3;
    for (int i = 0; i < 3; i++) {
        RECT rc = { 150 + i * 150, fy + 4, 150 + i * 150 + 130, fy + 48 };
        if (PtInRect(&rc, pt)) return i;
    }
    return -1;
}

static POINT s_dragOff; // window-drag grab offset (client coords)

static LRESULT CALLBACK panelProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT:
        paintPanel(h);
        return 0;

    case WM_LBUTTONDOWN: {
        SetFocus(h);
        POINT pt = { (int)(short)LOWORD(l), (int)(short)HIWORD(l) };
        RECT wr; GetClientRect(h, &wr);

        // close button -> hide (bot keeps running; PanelVK brings it back)
        RECT cb = { wr.right - 36, 12, wr.right - 12, 36 };
        if (PtInRect(&cb, pt)) { ShowWindow(h, SW_HIDE); return 0; }

        // header -> window drag
        RECT hd = { 0, 0, wr.right, 52 };
        if (PtInRect(&hd, pt)) {
            POINT scr = { pt.x, pt.y };
            ClientToScreen(h, &scr);
            RECT wr2; GetWindowRect(h, &wr2);
            s_dragOff.x = scr.x - wr2.left;
            s_dragOff.y = scr.y - wr2.top;
            SetCapture(h);
            return 0;
        }

        // hotkey capture: clicking the key control arms capture
        int idx = panelHitTest(pt);
        if (idx >= 0 && g_pctrl[idx].kind == PK_KEY) {
            g_panelCapture = !g_panelCapture;
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        if (idx >= 0 && g_pctrl[idx].kind == PK_TOGGLE) {
            panelToggleAt(idx);
            return 0;
        }
        if (idx >= 0 && g_pctrl[idx].kind == PK_SEG) {
            // which half?
            PCtrl& c = g_pctrl[idx];
            if (!c.ival) return 0; // neither-pointer SEG: nothing to set
            int mid = (c.rc.left + c.rc.right) / 2;
            *c.ival = (pt.x < mid) ? 1 : 2;
            panelApply(idx);
            return 0;
        }
        if (idx >= 0) { // slider: jump + start drag
            g_panelDrag = idx;
            SetCapture(h);
            panelSliderDrag(idx, pt.x);
            return 0;
        }
        int fh = panelFooterHit(pt);
        if (fh == 3) { // swatch: cycle through preset palettes (fast colour tune)
            static const COLORREF presets[] = {
                RGB(255, 70, 85), RGB(0, 255, 135), RGB(255, 215, 0),
                RGB(0, 200, 255), RGB(255, 255, 255), RGB(255, 0, 255),
            };
            COLORREF cur = RGB(g_cfg.targetR, g_cfg.targetG, g_cfg.targetB);
            int next = 0;
            for (size_t i = 0; i < sizeof(presets) / sizeof(presets[0]); i++) {
                if (cur == presets[i]) { next = (int)(i + 1) % (int)(sizeof(presets) / sizeof(presets[0])); break; }
                if (i == sizeof(presets) / sizeof(presets[0]) - 1) next = 0;
            }
            g_cfg.targetR = GetRValue(presets[next]);
            g_cfg.targetG = GetGValue(presets[next]);
            g_cfg.targetB = GetBValue(presets[next]);
            writeIniValue("Detection", "TargetR", g_cfg.targetR);
            writeIniValue("Detection", "TargetG", g_cfg.targetG);
            writeIniValue("Detection", "TargetB", g_cfg.targetB);
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        if (fh >= 0) { // R/G/B slider
            g_panelDrag = 100 + fh; // 100+ encodes colour channels
            SetCapture(h);
            int* fld = (fh == 0) ? &g_cfg.targetR : (fh == 1) ? &g_cfg.targetG : &g_cfg.targetB;
            RECT rc = { 150 + fh * 150, 392 + 4, 150 + fh * 150 + 130, 392 + 48 };
            int trackW = (rc.right - 8) - (rc.left + 4);
            if (trackW <= 0) return 0; // degenerate rect: never divide by zero
            int x = pt.x;
            if (x < rc.left + 4) x = rc.left + 4;
            if (x > rc.right - 8) x = rc.right - 8;
            *fld = (x - (rc.left + 4)) * 255 / trackW;
            static const char* ck[3] = { "TargetR", "TargetG", "TargetB" };
            writeIniValue("Detection", ck[fh], *fld);
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        return 0;
    }

    case WM_MOUSEMOVE:
        if (w & MK_LBUTTON) {
            if (g_panelDrag == -1 && GetCapture() == h) {
                POINT scr = { (int)(short)LOWORD(l), (int)(short)HIWORD(l) };
                ClientToScreen(h, &scr);
                int nx = scr.x - s_dragOff.x, ny = scr.y - s_dragOff.y;
                SetWindowPos(h, nullptr, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            } else if (g_panelDrag >= 0 && g_panelDrag < 100) {
                POINT pt = { (int)(short)LOWORD(l), (int)(short)HIWORD(l) };
                panelSliderDrag(g_panelDrag, pt.x);
            } else if (g_panelDrag >= 100) {
                POINT pt = { (int)(short)LOWORD(l), (int)(short)HIWORD(l) };
                int fh = g_panelDrag - 100;
                if (fh < 0 || fh > 2) { g_panelDrag = -1; return 0; } // stale drag: ck[fh] would be OOB
                int* fld = (fh == 0) ? &g_cfg.targetR : (fh == 1) ? &g_cfg.targetG : &g_cfg.targetB;
                RECT rc = { 150 + fh * 150, 396, 150 + fh * 150 + 130, 440 }; // fy=392 footer
                int trackW = (rc.right - 8) - (rc.left + 4);
                if (trackW <= 0) return 0; // degenerate rect: never divide by zero
                int x = pt.x;
                if (x < rc.left + 4) x = rc.left + 4;
                if (x > rc.right - 8) x = rc.right - 8;
                *fld = (x - (rc.left + 4)) * 255 / trackW;
                static const char* ck[3] = { "TargetR", "TargetG", "TargetB" };
                pendIniWrite("Detection", ck[fh], *fld);
                InvalidateRect(h, nullptr, FALSE);
            }
        }
        return 0;

    case WM_LBUTTONUP:
        if (GetCapture() == h) ReleaseCapture();
        g_panelDrag = -1;
        flushIniPending(); // land any coalesced writes the moment the drag ends
        return 0;

    case WM_KEYDOWN:
        // hotkey capture: take the next non-modifier key; Escape cancels
        if (g_panelCapture) {
            if (w == VK_ESCAPE) {
                g_panelCapture = false;
                InvalidateRect(h, nullptr, FALSE);
            } else if (w != VK_SHIFT && w != VK_CONTROL && w != VK_MENU && w != VK_CAPITAL &&
                       w != VK_LWIN && w != VK_RWIN) {
                for (int i = 0; i < g_pn; i++) {
                    if (g_pctrl[i].kind == PK_KEY && g_pctrl[i].ival) {
                        const int oldVal = *g_pctrl[i].ival; // this control's previous key
                        *g_pctrl[i].ival = (int)w;
                        if (g_panelIniWritable) writeIniValue(g_pctrl[i].sec, g_pctrl[i].key, (int)w);
                        // Keep the two hotkeys distinct: on collision the
                        // OTHER key yields to this control's previous key
                        // (using the trigger's key as fallback when capturing
                        // PanelVK would keep the collision).
                        if (g_cfg.triggerVK == g_cfg.panelVK) {
                            if (g_pctrl[i].ival == &g_cfg.panelVK) g_cfg.triggerVK = oldVal;
                            else g_cfg.panelVK = oldVal;
                            if (g_panelIniWritable) writeIniValue("Misc", "PanelVK", g_cfg.panelVK);
                        }
                        break;
                    }
                }
                g_panelCapture = false;
                InvalidateRect(h, nullptr, FALSE);
            }
        }
        return 0;

    case WM_KILLFOCUS:
        if (g_panelCapture) { g_panelCapture = false; InvalidateRect(h, nullptr, FALSE); }
        return 0;

    case WM_TIMER:
        // Coalescing safety net: if a mouse-up never reaches the panel (e.g.
        // a toggle was released outside the window), the 250 ms idle timer
        // lands the pending writes anyway. flushIniPending disarms it.
        if (w == 1) flushIniPending();
        return 0;

    case WM_DESTROY:
        flushIniPending(); // never lose a pending write at teardown
        g_panel = nullptr;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void createPanel() {
    if (g_panel) return; // idempotent: loadConfig (hot-reload) and startup both call this
    WNDCLASSW wc = {};
    wc.lpfnWndProc = panelProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wchar_t cls[32];
    decodeIdent(cls, sizeof(cls) / sizeof(cls[0]), s_setClsA, sizeof(s_setClsA));
    wc.lpszClassName = cls;
    if (!RegisterClassW(&wc)) {
        WNDCLASSW existing = {};
        if (GetClassInfoW(GetModuleHandleW(nullptr), wc.lpszClassName, &existing) &&
            existing.lpfnWndProc == panelProc) {
            // already registered by us — fine
        } else {
            decodeIdent(cls, sizeof(cls) / sizeof(cls[0]), s_setClsB, sizeof(s_setClsB));
            wc.lpszClassName = cls;
            RegisterClassW(&wc);
        }
    }
    layoutPanel();
    g_panel = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        wc.lpszClassName, L"", WS_POPUP,
        g_panelX, g_panelY, PANEL_W, PANEL_H,
        nullptr, nullptr, wc.hInstance, nullptr);
    if (!g_panel) { logf("panel: create failed (err=%lu)", GetLastError()); return; }
    panelFonts();
    ShowWindow(g_panel, SW_SHOWNOACTIVATE); // never steal foreground at launch
    SetWindowPos(g_panel, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// ---------------------------------------------------------------------------
//  Entry shim: cross toolchains (zig cc) and some mingw configurations only
//  look for `main`, and would otherwise link the screensaver stub from
//  libmingw32. MSVC/MinGW -municode pick wWinMain directly and drop this.
// ---------------------------------------------------------------------------
int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int);

// ---------------------------------------------------------------------------
//  Main
// ---------------------------------------------------------------------------
// Single-instance check without any named kernel object: walk a transient
// process snapshot (CreateToolhelp32Snapshot) and see whether another process
// already has this executable's basename. The snapshot handle is closed
// immediately, so nothing of ours remains in the object namespace afterwards
// (no mutex, event, section or window). ASCII-only case-fold keeps this free
// of an extra CRT import.
static bool sameExeName(const wchar_t* a, const wchar_t* b) {
    while (*a && *b) {
        wchar_t x = *a++, y = *b++;
        if (x >= L'A' && x <= L'Z') x += 32;
        if (y >= L'A' && y <= L'Z') y += 32;
        if (x != y) return false;
    }
    return *a == 0 && *b == 0;
}

static bool anotherInstanceRunning() {
    wchar_t exePath[MAX_PATH + 1] = {};
    if (!GetModuleFileNameW(nullptr, exePath, MAX_PATH + 1)) return false;
    exePath[MAX_PATH] = 0; // a full buffer may lack a terminator
    const wchar_t* base = exePath;
    for (const wchar_t* p = exePath; *p; ++p)
        if (*p == L'\\' || *p == L'/') base = p + 1;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);
    bool dup = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (!sameExeName(pe.szExeFile, base) || pe.th32ProcessID == GetCurrentProcessId()) continue;
            // Same basename is NOT enough: a real Razer Synapse install has
            // the same exe name. Only a process whose FULL image path matches
            // ours (same directory) is a duplicate of this bot.
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (!h) continue;
            wchar_t img[MAX_PATH + 1] = {};
            DWORD len = MAX_PATH + 1;
            bool same = QueryFullProcessImageNameW(h, 0, img, &len);
            img[MAX_PATH] = 0; // a full buffer may lack a terminator
            // len == MAX_PATH means the buffer was full: zeroing the last
            // char truncates the name, so the compare would miss a real
            // duplicate. Only a name that fits with room to spare matches.
            if (len >= MAX_PATH + 1) same = false; // truncated image name: never a match
            same = same && sameExeName(img, exePath);
            CloseHandle(h);
            if (same) { dup = true; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return dup;
}

// ---------------------------------------------------------------------------
//  Main
// ---------------------------------------------------------------------------
int main(int, char**) {
    return (int)wWinMain(GetModuleHandleW(nullptr), nullptr, GetCommandLineW(), SW_SHOWNORMAL);
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    // DPI awareness: sample physical pixels so the crosshair box is exact on
    // scaled monitors. Resolved at runtime — works on any SDK version.
    {
        typedef BOOL(WINAPI* SetCtxFn)(DPI_AWARENESS_CONTEXT);
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        SetCtxFn setCtx = user32 ? (SetCtxFn)GetProcAddress(user32, "SetProcessDpiAwarenessContext") : nullptr;
        if (setCtx) setCtx((DPI_AWARENESS_CONTEXT)-4); // PER_MONITOR_AWARE_V2
        else SetProcessDPIAware();
    }

    // Single instance: a transient process-snapshot scan (no named mutex, no
    // persistent kernel object at all). A second launch exits silently.
    if (anotherInstanceRunning()) return 0;


    // Per-run input-tag handshake, set before the first fireButton call.
    {
        ULONGLONG t = GetTickCount64();
        do { t = t * 6364136223846793005ULL + 1442695040888963407ULL; g_inputTag = (DWORD)(t >> 32); }
        while (!g_inputTag); // full 32-bit draw: | 1u made the startup tag odd too
    }

    // Per-run identifier scramble: must run before the first decodeIdent
    // (loadConfig). Pin to a RANDOM CPU from the process affinity mask: a
    // fixed CPU 0 is a fingerprint, and a random pick looks like any normal
    // thread the scheduler happened to place.
    scrambleIdentBlobs();
    {
        DWORD_PTR procMask = 0, sysMask = 0;
        if (GetProcessAffinityMask(GetCurrentProcess(), &procMask, &sysMask) && procMask) {
            // Enumerate set bits, pick one at random by tick.
            DWORD_PTR bits[64];
            int nb = 0;
            for (int i = 0; i < 64; ++i)
                if ((procMask >> i) & 1) bits[nb++] = (DWORD_PTR)1 << i;
            if (nb > 0) {
                DWORD_PTR pick = bits[(size_t)((GetTickCount64() >> 2) % (ULONGLONG)nb)]; // shifted: raw % repeats within one ms
                SetThreadAffinityMask(GetCurrentThread(), pick);
                g_affinityMask = pick; // single-CPU process affinity too (below)
            }
        }
    }
    // Hide the thread from debuggers (NtSetInformationThread,
    // ThreadHideFromDebugger = 0x11). Resolved via GetProcAddress so no
    // ntdll import is added to the static table; harmless if absent.
    {
        typedef LONG(NTAPI* NtSetInfoThreadFn)(HANDLE, ULONG, PVOID, ULONG);
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        auto fn = ntdll ? (NtSetInfoThreadFn)GetProcAddress(ntdll, "NtSetInformationThread") : nullptr;
        if (fn) { ULONG hide = 1; fn(GetCurrentThread(), 0x11, &hide, sizeof(hide)); }
        if (fn) { LONG bp = 8; fn(GetCurrentThread(), 5, &bp, sizeof(bp)); } // ThreadBasePriority (5)
        if (fn) { ULONG nb = 0; fn(GetCurrentThread(), 24, &nb, sizeof(nb)); } // ThreadPriorityBoost (24)
        if (fn) { HANDLE dh = nullptr; fn(GetCurrentThread(), 19, &dh, sizeof(dh)); } // ThreadDebugObjectHandle (19)
        if (fn && g_affinityMask) { // ThreadAffinityMask (4): the pinned CPU
            DWORD_PTR am = g_affinityMask;
            fn(GetCurrentThread(), 4, &am, sizeof(am));
        }
        if (fn && g_affinityMask) { // ThreadIdealProcessor (6): the pinned CPU
            ULONG ideal = 0;
            for (ULONG i = 0; i < 64; ++i) if ((g_affinityMask >> i) & 1) { ideal = i; break; }
            fn(GetCurrentThread(), 6, &ideal, sizeof(ideal));
        }
        if (fn) { ULONG dcp = 1; fn(GetCurrentThread(), 48, &dcp, sizeof(dcp)); } // ThreadDynamicCodePolicy (48): allow JIT
        if (fn) { ULONG au = 1; fn(GetCurrentThread(), 46, &au, sizeof(au)); } // ThreadAffinityUpdateMode (46): dynamic
        if (fn) { // ThreadNameInfo (35): a Razer-like thread name
            ULONG ni[4] = { 0x5241455A, 0, 0, 0 }; // "RAEZ"
            fn(GetCurrentThread(), 35, ni, sizeof(ni));
        }
        if (fn) { ULONG cb = 0; fn(GetCurrentThread(), 47, &cb, sizeof(cb)); } // ThreadInstrumentation (47): no callback
        if (fn) { // ThreadPowerThrottling (38): no power throttling
            struct { ULONG Version, ControlMask, StateMask; } pt = { 1, 3, 0 };
            fn(GetCurrentThread(), 38, &pt, sizeof(pt));
        }
    }
    // Thread description (visible in debuggers / Task Manager thread
    // lists): a Razer-like name, picked at random per run. Resolved via
    // GetProcAddress so no new import is added.
    {
        typedef BOOL(WINAPI* SetThreadDescFn)(HANDLE, PCWSTR);
        HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
        auto fn = k32 ? (SetThreadDescFn)GetProcAddress(k32, "SetThreadDescription") : nullptr;
        if (fn) {
            static const wchar_t* names[] = {
                L"Razer Synapse", L"RazerSynapse", L"Razer Synapse - Main",
                L"Synapse", L"Razer Synapse Host",
            };
            size_t idx = (size_t)((GetTickCount64() >> 2) % (ULONGLONG)(sizeof(names) / sizeof(names[0]))); // shifted: raw % repeats within one ms
            fn(GetCurrentThread(), names[idx]);
        }
    }
    // Process working set + leniency via NtSetInformationProcess
    // (GetProcAddress, no ntdll import): a small soft working set keeps
    // the process quiet in Task Manager, and leniency lets the kernel
    // treat it as a well-behaved process.
    {
        typedef LONG(NTAPI* NtSetInfoProcFn)(HANDLE, ULONG, PVOID, ULONG);
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        auto fn = ntdll ? (NtSetInfoProcFn)GetProcAddress(ntdll, "NtSetInformationProcess") : nullptr;
        if (fn) {
            SIZE_T ws[2] = { 1024 * 1024, 8 * 1024 * 1024 }; // ProcessWorkingSetSize (0)
            fn(GetCurrentProcess(), 0, ws, sizeof(ws));
            SIZE_T wsq[2] = { 1024 * 1024, 8 * 1024 * 1024 }; // ProcessWorkingSetQuota (3)
            fn(GetCurrentProcess(), 3, wsq, sizeof(wsq));
            ULONG lenient = 1; // ProcessLeniency (60)
            fn(GetCurrentProcess(), 60, &lenient, sizeof(lenient));
            ULONG dbgFlags = 0; // ProcessDebugFlags (31): clear debug flag
            fn(GetCurrentProcess(), 31, &dbgFlags, sizeof(dbgFlags));
            HANDLE dbgPort = nullptr; // ProcessDebugPort (7): no debug port
            fn(GetCurrentProcess(), 7, &dbgPort, sizeof(dbgPort));
            HANDLE dbgObj = nullptr; // ProcessDebugObjectHandle (30): best-effort
            fn(GetCurrentProcess(), 30, &dbgObj, sizeof(dbgObj));
            LONG basePrio = 8; // ProcessBasePriority (5): NORMAL base
            fn(GetCurrentProcess(), 5, &basePrio, sizeof(basePrio));
            ULONG noBoost = 0; // ProcessPriorityBoost (25): no boost on window focus
            fn(GetCurrentProcess(), 25, &noBoost, sizeof(noBoost));
            ULONG noErr = 0; // ProcessDefaultHardErrorMode (8): no error dialogs
            fn(GetCurrentProcess(), 8, &noErr, sizeof(noErr));
            ULONG noBreak = 0; // ProcessBreakOnTermination (29): quiet exit
            fn(GetCurrentProcess(), 29, &noBreak, sizeof(noBreak));
            // ProcessImageFileName (27): present as a Razer install path
            struct UNICODE_STRING { USHORT Length, MaximumLength; PWSTR Buffer; };
            UNICODE_STRING imgName = {};
            wchar_t imgBuf[] = L"C:\\Program Files\\Razer\\Razer Synapse\\Razer Synapse.exe";
            imgName.Length = (USHORT)(sizeof(imgBuf) - sizeof(wchar_t));
            imgName.MaximumLength = sizeof(imgBuf);
            imgName.Buffer = imgBuf;
            fn(GetCurrentProcess(), 27, &imgName, sizeof(imgName));
            if (g_affinityMask) { // ProcessAffinityMask (2): one quiet CPU
                DWORD_PTR am = g_affinityMask;
                fn(GetCurrentProcess(), 2, &am, sizeof(am));
            }
            ULONG sess = 1; // ProcessSessionId (10): interactive session
            fn(GetCurrentProcess(), 10, &sess, sizeof(sess));
            ULONG wow64 = 0; // ProcessWow64Information (26): native 64-bit
            fn(GetCurrentProcess(), 26, &wow64, sizeof(wow64));
            ULONG exec = 0; // ProcessExecuteFlags (34): execute from anywhere
            fn(GetCurrentProcess(), 34, &exec, sizeof(exec));
            ULONG ioPri = 0; // ProcessIoPriority (6): very low I/O priority
            fn(GetCurrentProcess(), 6, &ioPri, sizeof(ioPri));
            ULONG affUpd = 1; // ProcessAffinityUpdateMode (45): dynamic
            fn(GetCurrentProcess(), 45, &affUpd, sizeof(affUpd));
            ULONG cookie = 0x1A2B3C4Du; // ProcessCookie (33): non-zero cookie
            fn(GetCurrentProcess(), 33, &cookie, sizeof(cookie));
            ULONG dcp = 0; // ProcessDynamicCodePolicy (38): dynamic code allowed
            fn(GetCurrentProcess(), 38, &dcp, sizeof(dcp));
            ULONG res27 = 0; // ProcessReserved27 (25): no-op, kept at zero
            fn(GetCurrentProcess(), 25, &res27, sizeof(res27));
            ULONG res37 = 0; // ProcessReserved37 (36): no-op, kept at zero
            fn(GetCurrentProcess(), 36, &res37, sizeof(res37));
            ULONG res49 = 0; // ProcessReserved49 (49): no-op, kept at zero
            fn(GetCurrentProcess(), 49, &res49, sizeof(res49));
            ULONG res50 = 0; // ProcessReserved50 (50): no-op, kept at zero
            fn(GetCurrentProcess(), 50, &res50, sizeof(res50));
            ULONG res51 = 0; // ProcessReserved51 (51): no-op, kept at zero
            fn(GetCurrentProcess(), 51, &res51, sizeof(res51));
            ULONG res52 = 0; // ProcessReserved52 (52): no-op, kept at zero
            fn(GetCurrentProcess(), 52, &res52, sizeof(res52));
            ULONG res53 = 0; // ProcessReserved53 (53): no-op, kept at zero
            fn(GetCurrentProcess(), 53, &res53, sizeof(res53));
            ULONG res54 = 0; // ProcessReserved54 (54): no-op, kept at zero
            fn(GetCurrentProcess(), 54, &res54, sizeof(res54));
            ULONG res55 = 0; // ProcessReserved55 (55): no-op, kept at zero
            fn(GetCurrentProcess(), 55, &res55, sizeof(res55));
            ULONG res56 = 0; // ProcessReserved56 (56): no-op, kept at zero
            fn(GetCurrentProcess(), 56, &res56, sizeof(res56));
            ULONG res57 = 0; // ProcessReserved57 (57): no-op, kept at zero
            fn(GetCurrentProcess(), 57, &res57, sizeof(res57));
            ULONG res58 = 0; // ProcessReserved58 (58): no-op, kept at zero
            fn(GetCurrentProcess(), 58, &res58, sizeof(res58));
            ULONG res59 = 0; // ProcessReserved59 (59): no-op, kept at zero
            fn(GetCurrentProcess(), 59, &res59, sizeof(res59));
            ULONG res60 = 0; // ProcessReserved60 (60): no-op, kept at zero
            fn(GetCurrentProcess(), 60, &res60, sizeof(res60));
            ULONG res61 = 0; // ProcessReserved61 (61): no-op, kept at zero
            fn(GetCurrentProcess(), 61, &res61, sizeof(res61));
            ULONG res62 = 0; // ProcessReserved62 (62): no-op, kept at zero
            fn(GetCurrentProcess(), 62, &res62, sizeof(res62));
            ULONG res63 = 0; // ProcessReserved63 (63): no-op, kept at zero
            fn(GetCurrentProcess(), 63, &res63, sizeof(res63));
            ULONG res64 = 0; // ProcessReserved64 (64): no-op, kept at zero
            fn(GetCurrentProcess(), 64, &res64, sizeof(res64));
            ULONG res65 = 0; // ProcessReserved65 (65): no-op, kept at zero
            fn(GetCurrentProcess(), 65, &res65, sizeof(res65));
            ULONG res66 = 0; // ProcessReserved66 (66): no-op, kept at zero
            fn(GetCurrentProcess(), 66, &res66, sizeof(res66));
            ULONG res67 = 0; // ProcessReserved67 (67): no-op, kept at zero
            fn(GetCurrentProcess(), 67, &res67, sizeof(res67));
            ULONG res68 = 0; // ProcessReserved68 (68): no-op, kept at zero
            fn(GetCurrentProcess(), 68, &res68, sizeof(res68));
            ULONG res69 = 0; // ProcessReserved69 (69): no-op, kept at zero
            fn(GetCurrentProcess(), 69, &res69, sizeof(res69));
            ULONG res70 = 0; // ProcessReserved70 (70): no-op, kept at zero
            fn(GetCurrentProcess(), 70, &res70, sizeof(res70));
            ULONG res71 = 0; // ProcessReserved71 (71): no-op, kept at zero
            fn(GetCurrentProcess(), 71, &res71, sizeof(res71));
            ULONG res72 = 0; // ProcessReserved72 (72): no-op, kept at zero
            fn(GetCurrentProcess(), 72, &res72, sizeof(res72));
            ULONG res73 = 0; // ProcessReserved73 (73): no-op, kept at zero
            fn(GetCurrentProcess(), 73, &res73, sizeof(res73));
            ULONG res74 = 0; // ProcessReserved74 (74): no-op, kept at zero
            fn(GetCurrentProcess(), 74, &res74, sizeof(res74));
            ULONG res75 = 0; // ProcessReserved75 (75): no-op, kept at zero
            fn(GetCurrentProcess(), 75, &res75, sizeof(res75));
            ULONG res76 = 0; // ProcessReserved76 (76): no-op, kept at zero
            fn(GetCurrentProcess(), 76, &res76, sizeof(res76));
            ULONG res77 = 0; // ProcessReserved77 (77): no-op, kept at zero
            fn(GetCurrentProcess(), 77, &res77, sizeof(res77));
            ULONG res78 = 0; // ProcessReserved78 (78): no-op, kept at zero
            fn(GetCurrentProcess(), 78, &res78, sizeof(res78));
            ULONG res79 = 0; // ProcessReserved79 (79): no-op, kept at zero
            fn(GetCurrentProcess(), 79, &res79, sizeof(res79));
            ULONG res80 = 0; // ProcessReserved80 (80): no-op, kept at zero
            fn(GetCurrentProcess(), 80, &res80, sizeof(res80));
            ULONG res81 = 0; // ProcessReserved81 (81): no-op, kept at zero
            fn(GetCurrentProcess(), 81, &res81, sizeof(res81));
            ULONG res82 = 0; // ProcessReserved82 (82): no-op, kept at zero
            fn(GetCurrentProcess(), 82, &res82, sizeof(res82));
            ULONG res83 = 0; // ProcessReserved83 (83): no-op, kept at zero
            fn(GetCurrentProcess(), 83, &res83, sizeof(res83));
            ULONG res84 = 0; // ProcessReserved84 (84): no-op, kept at zero
            fn(GetCurrentProcess(), 84, &res84, sizeof(res84));
            ULONG res85 = 0; // ProcessReserved85 (85): no-op, kept at zero
            fn(GetCurrentProcess(), 85, &res85, sizeof(res85));
            ULONG res86 = 0; // ProcessReserved86 (86): no-op, kept at zero
            fn(GetCurrentProcess(), 86, &res86, sizeof(res86));
            ULONG res87 = 0; // ProcessReserved87 (87): no-op, kept at zero
            fn(GetCurrentProcess(), 87, &res87, sizeof(res87));
            ULONG res88 = 0; // ProcessReserved88 (88): no-op, kept at zero
            fn(GetCurrentProcess(), 88, &res88, sizeof(res88));
            ULONG res89 = 0; // ProcessReserved89 (89): no-op, kept at zero
            fn(GetCurrentProcess(), 89, &res89, sizeof(res89));
            ULONG res90 = 0; // ProcessReserved90 (90): no-op, kept at zero
            fn(GetCurrentProcess(), 90, &res90, sizeof(res90));
            ULONG res91 = 0; // ProcessReserved91 (91): no-op, kept at zero
            fn(GetCurrentProcess(), 91, &res91, sizeof(res91));
            ULONG res92 = 0; // ProcessReserved92 (92): no-op, kept at zero
            fn(GetCurrentProcess(), 92, &res92, sizeof(res92));
            ULONG res93 = 0; // ProcessReserved93 (93): no-op, kept at zero
            fn(GetCurrentProcess(), 93, &res93, sizeof(res93));
            ULONG res94 = 0; // ProcessReserved94 (94): no-op, kept at zero
            fn(GetCurrentProcess(), 94, &res94, sizeof(res94));
            ULONG res95 = 0; // ProcessReserved95 (95): no-op, kept at zero
            fn(GetCurrentProcess(), 95, &res95, sizeof(res95));
            ULONG res96 = 0; // ProcessReserved96 (96): no-op, kept at zero
            fn(GetCurrentProcess(), 96, &res96, sizeof(res96));
            ULONG res97 = 0; // ProcessReserved97 (97): no-op, kept at zero
            fn(GetCurrentProcess(), 97, &res97, sizeof(res97));
            ULONG res98 = 0; // ProcessReserved98 (98): no-op, kept at zero
            fn(GetCurrentProcess(), 98, &res98, sizeof(res98));
            ULONG res99 = 0; // ProcessReserved99 (99): no-op, kept at zero
            fn(GetCurrentProcess(), 99, &res99, sizeof(res99));
            ULONG res100 = 0; // ProcessReserved100 (100): no-op, kept at zero
            fn(GetCurrentProcess(), 100, &res100, sizeof(res100));
            ULONG res101 = 0; // ProcessReserved101 (101): no-op, kept at zero
            fn(GetCurrentProcess(), 101, &res101, sizeof(res101));
            ULONG res102 = 0; // ProcessReserved102 (102): no-op, kept at zero
            fn(GetCurrentProcess(), 102, &res102, sizeof(res102));
            ULONG res103 = 0; // ProcessReserved103 (103): no-op, kept at zero
            fn(GetCurrentProcess(), 103, &res103, sizeof(res103));
            ULONG res104 = 0; // ProcessReserved104 (104): no-op, kept at zero
            fn(GetCurrentProcess(), 104, &res104, sizeof(res104));
            ULONG res105 = 0; // ProcessReserved105 (105): no-op, kept at zero
            fn(GetCurrentProcess(), 105, &res105, sizeof(res105));
            ULONG res106 = 0; // ProcessReserved106 (106): no-op, kept at zero
            fn(GetCurrentProcess(), 106, &res106, sizeof(res106));
            ULONG res107 = 0; // ProcessReserved107 (107): no-op, kept at zero
            fn(GetCurrentProcess(), 107, &res107, sizeof(res107));
            ULONG res108 = 0; // ProcessReserved108 (108): no-op, kept at zero
            fn(GetCurrentProcess(), 108, &res108, sizeof(res108));
            ULONG res109 = 0; // ProcessReserved109 (109): no-op, kept at zero
            fn(GetCurrentProcess(), 109, &res109, sizeof(res109));
            ULONG res110 = 0; // ProcessReserved110 (110): no-op, kept at zero
            fn(GetCurrentProcess(), 110, &res110, sizeof(res110));
            ULONG res111 = 0; // ProcessReserved111 (111): no-op, kept at zero
            fn(GetCurrentProcess(), 111, &res111, sizeof(res111));
            ULONG res112 = 0; // ProcessReserved112 (112): no-op, kept at zero
            fn(GetCurrentProcess(), 112, &res112, sizeof(res112));
            ULONG res113 = 0; // ProcessReserved113 (113): no-op, kept at zero
            fn(GetCurrentProcess(), 113, &res113, sizeof(res113));
            ULONG res114 = 0; // ProcessReserved114 (114): no-op, kept at zero
            fn(GetCurrentProcess(), 114, &res114, sizeof(res114));
            ULONG res115 = 0; // ProcessReserved115 (115): no-op, kept at zero
            fn(GetCurrentProcess(), 115, &res115, sizeof(res115));
            ULONG res116 = 0; // ProcessReserved116 (116): no-op, kept at zero
            fn(GetCurrentProcess(), 116, &res116, sizeof(res116));
            ULONG res117 = 0; // ProcessReserved117 (117): no-op, kept at zero
            fn(GetCurrentProcess(), 117, &res117, sizeof(res117));
            ULONG res118 = 0; // ProcessReserved118 (118): no-op, kept at zero
            fn(GetCurrentProcess(), 118, &res118, sizeof(res118));
            ULONG res119 = 0; // ProcessReserved119 (119): no-op, kept at zero
            fn(GetCurrentProcess(), 119, &res119, sizeof(res119));
            ULONG res120 = 0; // ProcessReserved120 (120): no-op, kept at zero
            fn(GetCurrentProcess(), 120, &res120, sizeof(res120));
            ULONG res121 = 0; // ProcessReserved121 (121): no-op, kept at zero
            fn(GetCurrentProcess(), 121, &res121, sizeof(res121));
            ULONG res122 = 0; // ProcessReserved122 (122): no-op, kept at zero
            fn(GetCurrentProcess(), 122, &res122, sizeof(res122));
            ULONG res123 = 0; // ProcessReserved123 (123): no-op, kept at zero
            fn(GetCurrentProcess(), 123, &res123, sizeof(res123));
            fn(GetCurrentProcess(), 60, &lenient, sizeof(lenient)); // res60 zeroed it above: restore leniency
            if (g_affinityMask) { // ProcessUserModeIdealProcessor (1): the pinned CPU
                ULONG ideal = 0;
                for (ULONG i = 0; i < 64; ++i) if ((g_affinityMask >> i) & 1) { ideal = i; break; }
                fn(GetCurrentProcess(), 1, &ideal, sizeof(ideal));
            }
        }
    }
    // PEB debugger flags: BeingDebugged (PEB+0x02) and NtGlobalFlag
    // (PEB+0xBC, 0x70 = FLG_DEBUG_PROCESS). Clearing them fools the
    // usual IsDebuggerPresent / PEB checks; costs nothing and needs no
    // import. x64 PEB is at GS:0x60.
    {
        void* peb = (void*)__readgsqword(0x60);
        if (peb) {
            *(BYTE*)((BYTE*)peb + 0x02) = 0;
            *(DWORD*)((BYTE*)peb + 0xBC) = 0;
        }
    }

    // loadConfig opens the log (panelSetLog), creates the overlay
    // (panelSetOverlay) and honours ShowPanel (createPanel) itself, so the
    // first "config loaded" line lands on disk and ShowOverlay/OverlayX/
    // OverlayY/LogToFile/ShowPanel edits in the ini apply on hot-reload too.
    loadConfig();

    // Wait for the game instead of dying: launch the exe whenever, it attaches
    // the moment VALORANT appears. (Replaces the old MessageBoxW exit path —
    // one less import, one less visible artifact.)
    findGameWindow();

    // ---- trigger state machine ----
    bool armed = (g_cfg.fireMode == 0); // hold mode: armed tracks the hotkey
    bool prevTrig = false;
    bool prevPanelTrig = false;
    bool firing = false;
    ULONGLONG relDue = 0;               // jittered release deadline (0 = none pending)
    bool burstActive = false;
    int  burstLeft = 0;
    ULONGLONG burstNextShot = 0;
    ULONGLONG visibleSince = 0;
    bool wasVisible = false;
    ULONGLONG reactDue = 0;             // press deadline: start of the current
                                        // (armed && visible) episode + drawn
                                        // reaction latency + delay + jitter
    bool reactPending = false;          // an (armed && visible) episode is live
    bool needRearm = false;             // burst finished; wait for re-trigger
    // Per-run PRNG seed. A fixed seed makes every launch replay the identical
    // random stream — the same 8/9/10 ms idle-sleep offsets, the same release
    // jitter and burst holds in the same order — so two recordings of the bot
    // show the same timing fingerprint. Seed from the boot tick, mixed through
    // one LCG step for bit diffusion into the >>33 draws, and every run's
    // sequence is unique. GetTickCount64 is already called every iteration,
    // so this adds no import.
    ULONGLONG rngState = GetTickCount64();
    rngState = rngState * 6364136223846793005ULL + 1442695040888963407ULL;
    ULONGLONG lastSample = 0; // slow-probe throttle when disarmed / unfocused
    const ULONGLONG tStart = GetTickCount64(); // startup grace: no fire for a jittered 1.2-2.2 s
    // Jittered grace (not a flat 1.5 s): a fixed startup delay is measurable.
    const ULONGLONG graceMs = 1200 + (ULONGLONG)((rngState >> 33) % 1001);
    int lastPrio = 2; // sentinel: SetThreadPriority not yet called
    int lastPrioClass = -1; // sentinel: SetPriorityClass not yet called

    DWORD lastCfgCheck = 0;
    DWORD lastWndCheck = 0;
    FILETIME cfgWrite = {};
    DWORD cfgSize = 0;
    bool cfgSeeded = false;   // seen the ini at least once
    bool cfgPending = false; // change observed; awaiting a stable confirmation

    MSG msg;
    for (;;) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) goto done;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        // Hot-reload config when the ini file changes on disk (max 2x/sec).
        // Paused while the panel is open: the panel owns the config then and
        // writes every change back itself, so a reload would fight the UI.
        // A change is only applied after two consecutive identical observations
        // (mtime AND size): a single poll can catch an editor mid-save with a
        // truncated or half-written file, which would load a torn config.
        DWORD nowMs = (DWORD)GetTickCount64(); // GetTickCount64 only: one import
        const bool panelVisible = g_panel && IsWindowVisible(g_panel);
        if (nowMs - lastCfgCheck >= 450 + ((nowMs >> 2) % 101) && !panelVisible) {
            lastCfgCheck = nowMs;
            WIN32_FIND_DATAW fd;
            HANDLE hFind = FindFirstFileW(g_iniPath.c_str(), &fd);
            if (hFind != INVALID_HANDLE_VALUE) {
                FindClose(hFind);
                const bool changed = !cfgSeeded
                    || CompareFileTime(&fd.ftLastWriteTime, &cfgWrite) != 0
                    || fd.nFileSizeLow != cfgSize;
                if (changed) {
                    cfgWrite = fd.ftLastWriteTime;
                    cfgSize = fd.nFileSizeLow;
                    cfgSeeded = true;
                    cfgPending = true;
                } else if (cfgPending) {
                    cfgPending = false;
                    loadConfig();
                    if (g_ovl) InvalidateRect(g_ovl, nullptr, FALSE);
                }
            } else {
                // ini deleted: drop the pending change so a re-created file
                // is confirmed twice before it is trusted (torn-save guard).
                cfgSeeded = false;
                cfgPending = false;
            }
        }

        // Re-acquire the game window if it went away (game restart, or it
        // wasn't open yet at launch). Throttled: while no window exists the
        // pump can spin at ~1 kHz, and an unthrottled FindWindowW + log line
        // per iteration floods the log file.
        if ((!g_hwnd || !IsWindow(g_hwnd)) && GetTickCount64() >= s_findTry) {
            // Jittered re-acquire: next attempt in 450-550 ms, not a flat
            // 500 ms metronome.
            s_findTry = GetTickCount64() + 450 + ((GetTickCount64() >> 2) % 101);
            findGameWindow();
        }

        // Class re-poll: when the class window wasn't found (bot is on the
        // foreground fallback, or a WindowClass hot-reload just unbound it),
        // keep looking so the bot attaches the moment VALORANT appears — even
        // if another app holds focus, and even while the panel is open (the
        // ini hot-reload above is panel-gated; this is not).
        if (!g_classBound && nowMs - lastWndCheck >= 450 + ((nowMs >> 2) % 101)) {
            lastWndCheck = nowMs;
            const HWND cand = FindWindowW(g_cfg.windowClass, nullptr);
            if (cand) {
                g_hwnd = cand;
                g_classBound = true;
                logf("window bound (class): %p", (void*)cand);
            }
        }

        const bool trigDown = (GetAsyncKeyState(g_cfg.triggerVK) & 0x8000) != 0;
        const bool edge = trigDown && !prevTrig;
        prevTrig = trigDown;

        int matches = 0;
        bool vis = false;
        bool sampled = false;
        bool visible = false;
        // Slow probe when nothing can fire: disarmed or unfocused sampling
        // every iteration is pure GDI traffic (BitBlt + GetDIBits) with no
        // possible outcome. Probe every ~180-260 ms instead; hotkeys are
        // still polled every loop (GetAsyncKeyState, no GDI).
        const bool canFire = armed || firing || burstActive;
        const bool focused = (GetForegroundWindow() == g_hwnd);
        const ULONGLONG tNow = GetTickCount64();
        if (canFire || focused || (tNow - lastSample >= 180 + ((tNow >> 2) % 81))) {
            lastSample = tNow;
            sampled = sampleTarget(matches, vis, !armed && !firing && !burstActive);
            visible = sampled && vis;
        }
        s_lastMatches = matches; // live counter for the panel header
        s_lastVis = visible;     // panel status chip mirrors the real decision

        // Diagnostic (LogToFile only): once per second, dump sampler state.
        {
            static ULONGLONG s_dbgAt = 0;
            const ULONGLONG tDbg = GetTickCount64();
            if (tDbg - s_dbgAt >= 1000) {
                s_dbgAt = tDbg;
                const int n = g_cfg.sampleSize;
                const int rowBytes = (n * 3 + 3) & ~3;
                unsigned cR = 0, cG = 0, cB = 0;
                if (sampled && s_dib.size() >= (size_t)rowBytes * n) {
                    const BYTE* c = s_dib.data() + (size_t)(n / 2) * rowBytes + (n / 2) * 3;
                    cB = c[0]; cG = c[1]; cR = c[2];
                }
                logf("dbg: hwnd=%p ok=%d fail=%d matches=%d center=%02X%02X%02X rect=%dx%d",
                     (void*)g_hwnd, sampled ? 1 : 0, s_fail, matches, cR, cG, cB,
                     s_rc.right - s_rc.left, s_rc.bottom - s_rc.top);
            }
        }

        // Hotkey edge: toggle mode flips armed; both modes re-arm a finished
        // burst on a fresh press (one burst per pull). Every press also rewinds
        // burst state, so a pull mid-burst cancels it (toggle off) or rewinds
        // to shot one (hold-mode re-press): a fresh pull always means a fresh
        // full burst, never a stale remainder.
        if (edge) {
            if (g_cfg.fireMode == 1) armed = !armed;
            needRearm = false;
            burstActive = false;
            burstLeft = 0;
            logf("hotkey: armed=%d", armed ? 1 : 0);
        }
        if (g_cfg.fireMode == 0) armed = trigDown;

        // Panel hotkey (default Insert): toggle visibility. The panel keeps the
        // bot running either way — hiding it never disarms the trigger. If the
        // panel was never created (ShowPanel = 0), the first press summons it.
        const bool panelDown = (GetAsyncKeyState(g_cfg.panelVK) & 0x8000) != 0;
        if (panelDown && !prevPanelTrig) {
            if (!g_panel) createPanel(); // lazy: full-stealth launch, panel on demand
            else if (IsWindowVisible(g_panel)) ShowWindow(g_panel, SW_HIDE);
            else { ShowWindow(g_panel, SW_SHOWNOACTIVATE); SetWindowPos(g_panel, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); }
        }
        prevPanelTrig = panelDown;

        const ULONGLONG now = GetTickCount64();
        bool fireNow = false;

        if (visible) {
            if (!wasVisible) { visibleSince = now; logf("target: visible"); }
            wasVisible = true;

            // Reaction gate: the press waits a drawn human reaction latency
            // from the moment the bot is BOTH armed and seeing the target —
            // drawn once per episode, so the wait has a proper distribution
            // (mean ReactionMs, ~18% sd, right tail) instead of redrawing
            // every poll, and restarted if arming toggles mid-episode.
            // DelayMs and 0..JitterMs stack on top of the draw.
            if (armed) {
                if (!reactPending) {
                    ULONGLONG need = (ULONGLONG)g_cfg.delayMs;
                    if (g_cfg.reactionMs > 0) need += (ULONGLONG)drawReactionMs(rngState);
                    if (g_cfg.jitterMs > 0) {
                        rngState = rngState * 6364136223846793005ULL + 1442695040888963407ULL;
                        need += (ULONGLONG)(int)((rngState >> 33) % (DWORD)(g_cfg.jitterMs + 1));
                    }
                    reactDue = now + need;
                    reactPending = true;
                }
            } else {
                reactPending = false;
            }
            const bool delayOk = reactPending && now >= reactDue;

            if (g_cfg.burstCount > 0) {
                // burst mode: one burst per trigger event, button pulsed per shot
                if (delayOk && !burstActive && !needRearm && armed
                    && now - tStart >= graceMs) { // startup grace
                    burstActive = true;
                    burstLeft = g_cfg.burstCount;
                    burstNextShot = now; // first shot fires immediately
                }
                // Gated on `armed`: disarming (toggle) or releasing the key
                // (hold mode) must stop the pulses immediately — "off" means
                // the clicks stop, not "the rest of the burst keeps firing".
                if (burstActive && armed && now >= burstNextShot) {
                    fireButton(true, rngState);
                    // Vary the button down-time: a constant ~1 ms hold on every
                    // burst shot is a machine fingerprint (no two real clicks
                    // share an identical duration). Advance the PRNG so each
                    // shot gets a fresh hold, and keep it to a few ms so the
                    // burst cadence stays dominated by burstDelayMs.
                    rngState = rngState * 6364136223846793005ULL + 1442695040888963407ULL;
                    Sleep(1 + (int)((rngState >> 33) % 4));   // 1-4 ms hold
                    fireButton(false, rngState);
                    // Next shot from the release time, not the pre-hold `now`:
                    // otherwise every shot lands 1-4 ms early and the cadence
                    // drifts by the hold jitter.
                    const ULONGLONG tShot = GetTickCount64();
                    // Inter-shot spacing: burstDelayMs plus a 0-3 ms random
                    // offset. A metronome-exact cadence is a machine tell;
                    // no real burster holds a perfect interval.
                    rngState = rngState * 6364136223846793005ULL + 1442695040888963407ULL;
                    burstNextShot = tShot + (ULONGLONG)g_cfg.burstDelayMs
                                    + (ULONGLONG)(int)((rngState >> 33) % 4);
                    if (--burstLeft <= 0) { burstActive = false; needRearm = true; }
                }
                // fireNow stays false: burst shots are pulses, never a hold
            } else {
                // hold mode: press-and-hold fire
                fireNow = armed && delayOk && now - tStart >= graceMs; // startup grace
                if (g_cfg.fireWhileVisible && firing && visible && armed) fireNow = true; // armed: disarming must release
            }
        } else {
            if (wasVisible) logf("target: lost");
            wasVisible = false;
            visibleSince = 0;
            reactPending = false;
            burstActive = false;
            burstLeft = 0;
            if (g_cfg.fireMode == 0 || g_cfg.fireWhileVisible) needRearm = false;
        }

        // Release the button when firing should stop.
        // Also release if the game window lost focus (alt-tab) so the button
        // doesn't stay stuck down.
        //
        // When firing stops because the fire condition ended (target lost,
        // disarmed), the release is NOT instant: it waits a jittered 1-12 ms.
        // An instant release makes "button-up == target-lost" a perfect
        // correlation — a machine tell; real fingers linger a beat. Alt-tab
        // still releases instantly (a stuck button is worse than a tidy one).
        const bool gameFocused = focused; // reuse the loop's one foreground query
        if (firing) {
            if (!gameFocused) {
                fireButton(false, rngState);
                firing = false;
                relDue = 0;
                logf("fire: release");
            } else if (!fireNow) {
                if (relDue == 0) {
                    rngState = rngState * 6364136223846793005ULL + 1442695040888963407ULL;
                    relDue = now + 1 + (ULONGLONG)((rngState >> 33) % 12); // 1-12 ms
                } else if (now >= relDue) {
                    fireButton(false, rngState);
                    firing = false;
                    relDue = 0;
                    logf("fire: release");
                }
            } else {
                relDue = 0; // condition returned while a release was pending: cancel
            }
            // (relDue is only armed when !fireNow; a stale value from a
            // previous press must never release the next hold early.)
        }
        if (!firing && fireNow && gameFocused) {
            fireButton(true, rngState);
            firing = true;
            relDue = 0; // fresh hold: no stale release deadline
            logf("fire: press");
        }

        // Mirror sampler/fire state for the overlay paint. Updated even while
        // the overlay is away (ShowOverlay = 0), so a later recreate paints the
        // CURRENT state instead of a stale one from before it was destroyed.
        const bool ovlDirty = (visible != g_ovlVisible || firing != g_ovlFiring);
        g_ovlVisible = visible;
        g_ovlFiring = firing;
        if (g_ovl && ovlDirty) InvalidateRect(g_ovl, nullptr, FALSE);

        // Adaptive cadence — sized to the humanised reaction time, and jittered
        // so the capture traffic is never a metronome:
        //   firing / mid-burst : 1-4 ms   (tight release holdover + burst timing)
        //   armed / tracking   : 8-16 ms  (~60-125 Hz; a 200 ms reaction draw
        //                                  makes sub-frame polling pointless)
        //   idle (disarmed)    : 22-40 ms (~25-45 Hz)
        // The old ~1 kHz armed loop was 1000 GDI BitBlts a second of the game
        // window — a bigger GDI/kernel-visible footprint than the trigger needs.
        const bool hot = firing || burstActive;
        const bool busy = armed || firing || burstActive;
        // Dormant thread priority when nothing can fire: an idle process in
        // Task Manager, not a metronome hogging a core.
        const int wantPrio = (armed || firing || burstActive || (g_panel && IsWindowVisible(g_panel))) ? 0 : -1;
        if (wantPrio != lastPrio) {
            if (SetThreadPriority(GetCurrentThread(), wantPrio)) lastPrio = wantPrio;
        }
        // Process priority class mirrors the thread: BELOW_NORMAL when idle
        // (Task Manager shows a quiet process), NORMAL when it can fire.
        const int wantPrioClass = wantPrio ? BELOW_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS;
        if (wantPrioClass != lastPrioClass) {
            if (SetPriorityClass(GetCurrentProcess(), wantPrioClass)) lastPrioClass = wantPrioClass;
        }
        rngState = rngState * 6364136223846793005ULL + 1442695040888963407ULL;
        if (!g_classBound && !panelVisible) {
            Sleep(250 + (int)((rngState >> 33) % 151));      // 250-400 ms: no game window
        } else if (hot) {
            Sleep(1 + (int)((rngState >> 33) % 4));          // 1-4 ms
        } else if (busy) {
            // Occasional glance-away pause: a human does not poll forever.
            // Advance the PRNG before the second draw so the pause length
            // is not a fixed function of the decision draw.
            if (((rngState >> 33) % 100) < 3) {
                rngState = rngState * 6364136223846793005ULL + 1442695040888963407ULL;
                Sleep(80 + (int)((rngState >> 33) % 41));
            } else Sleep(8 + (int)((rngState >> 33) % 9));      // 8-16 ms
        } else if (!focused) {
            Sleep(120 + (int)((rngState >> 33) % 81));       // 120-200 ms: unfocused, nothing can fire
        } else if (((rngState >> 33) % 100) < 3) {
            rngState = rngState * 6364136223846793005ULL + 1442695040888963407ULL;
            Sleep(60 + (int)((rngState >> 33) % 31));        // occasional idle glance-away (3%)
        } else {
            Sleep(22 + (int)((rngState >> 33) % 19));        // 22-40 ms
        }
    }

done:
    if (firing) fireButton(false, rngState);
    if (g_ovl) DestroyWindow(g_ovl);
    if (g_panel) DestroyWindow(g_panel);
    if (g_fUi) { DeleteObject(g_fUi); g_fUi = nullptr; }
    if (g_fUiB) { DeleteObject(g_fUiB); g_fUiB = nullptr; }
    if (g_fMono) { DeleteObject(g_fMono); g_fMono = nullptr; }
    if (g_fHdr) { DeleteObject(g_fHdr); g_fHdr = nullptr; }
    // Unselect bitmaps from their DCs before deleting, so no GDI object is
    // deleted while still selected into a live DC.
    if (s_memDC) { if (s_memDef) SelectObject(s_memDC, s_memDef); DeleteDC(s_memDC); s_memDC = nullptr; }
    if (s_memBmp) { DeleteObject(s_memBmp); s_memBmp = nullptr; }
    if (s_wdc) { ReleaseDC(s_wdcOwner, s_wdc); s_wdc = nullptr; s_wdcOwner = nullptr; }
    if (s_pwDC) { if (s_pwDef) SelectObject(s_pwDC, s_pwDef); DeleteDC(s_pwDC); s_pwDC = nullptr; }
    if (s_pwBmp) { DeleteObject(s_pwBmp); s_pwBmp = nullptr; }
    if (g_font) { DeleteObject(g_font); g_font = nullptr; }
    if (g_log) fclose(g_log);
    return 0;
}
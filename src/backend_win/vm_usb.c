/*
 * vm_usb.c -- USB passthrough over USB/IP. See vm_usb.h.
 *
 * Trust:
 *   - usbipd.exe is only ever started from its folder under Program Files,
 *     which only administrators can write to.
 *   - The two installers are downloaded from their GitHub release by exact
 *     version and accepted only when the SHA-256 matches the value below and
 *     the Authenticode signature is valid. The file stays open without write
 *     or delete sharing from the check until the installer has finished, so
 *     it cannot be swapped in between.
 *   - Bus ids from the caller are reduced to digits, '-' and '.' before they
 *     reach a command line.
 *   - After installing usbipd-win its firewall rule (TCP 3240 from every
 *     local subnet) is narrowed to App Sandbox's NAT networks.
 *
 * The usbipd service (TCP 3240) only needs to run while a device is shared:
 * bind, unbind and state work without it. An install made by App Sandbox
 * sets it to start on demand and stops it; it is started before a bind and
 * stopped again once nothing is shared. A service set to start automatically
 * (the installer's default, or the user's choice) is never stopped.
 */

#include <winsock2.h>
#include <windows.h>
#include <winhttp.h>
#include <wintrust.h>
#include <softpub.h>
#include <bcrypt.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <usbiodef.h>
#include <usbioctl.h>
#include <stdio.h>
#include <string.h>

#include "vm_usb.h"
#include "asb_core.h"
#include "ui.h"

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "wintrust.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "cfgmgr32.lib")
#pragma comment(lib, "advapi32.lib")

/* ---- What gets installed ---- */

#if defined(_M_ARM64)
#define USBIPD_URL    L"https://github.com/dorssel/usbipd-win/releases/download/v5.3.0/usbipd-win_5.3.0_arm64.msi"
#define USBIPD_SHA256 "efd7c4eb99b144c1623e616064a7b262f83d0994b0d7fde16c95d4b07528b24d"
#define USBIP_URL     L"https://github.com/vadimgrn/usbip-win2/releases/download/v.0.9.8.1/USBip-0.9.8.1-arm64.exe"
#define USBIP_SHA256  "cab7ff97f79275eeb5c5b8bb2eb3111ff6b6c4eead07d9bec9be5bd1e3a35800"
#else
#define USBIPD_URL    L"https://github.com/dorssel/usbipd-win/releases/download/v5.3.0/usbipd-win_5.3.0_x64.msi"
#define USBIPD_SHA256 "1c984914aec944de19b64eff232421439629699f8138e3ddc29301175bc6d938"
#define USBIP_URL     L"https://github.com/vadimgrn/usbip-win2/releases/download/v.0.9.8.1/USBip-0.9.8.1-x64.exe"
#define USBIP_SHA256  "38cad6d4432b52d5bb9409d9ad03b72fdffc4ada4cd3a48fbeca1a2752a8518a"
#endif

#define GUEST_USBIP_EXE   "C:\\Program Files\\USBip\\usbip.exe"
#define GUEST_SETUP_PATH  "C:\\Windows\\Temp\\AppSandbox\\USBip-setup.exe"

/* The NAT networks App Sandbox uses (hcn_network.c). */
#define NAT_SUBNETS L"192.168.42.0/24,192.168.142.0/24"

/* ---- Devices this app shared ---- */

typedef struct { wchar_t bus_id[16]; wchar_t instance_id[200]; ULONGLONG since; } BoundDevice;
static SRWLOCK     g_bound_lock = SRWLOCK_INIT;
static BoundDevice g_bound[VM_USB_MAX_DEVICES];
static int         g_bound_count;

/* A device shared less than this ago may still be on its way to the guest. */
#define BOUND_GRACE_MS 20000

/* The devices this app has bound, one instance id per line, so that a run
   that ended without unbinding them (PC shut down, crash) can be cleaned up
   by the next one. Call with g_bound_lock held. */
static void shared_file_path(wchar_t *path, size_t chars)
{
    wchar_t dir[MAX_PATH];
    path[0] = 0;
    if (!ExpandEnvironmentStringsW(L"%ProgramData%\\AppSandbox\\usb", dir, ARRAYSIZE(dir))) return;
    CreateDirectoryW(dir, NULL);
    swprintf_s(path, chars, L"%s\\shared.txt", dir);
}

static void shared_file_write_locked(void)
{
    wchar_t path[MAX_PATH];
    char line[640];
    HANDLE f;
    DWORD wr;
    int i;
    shared_file_path(path, ARRAYSIZE(path));
    if (!path[0]) return;
    if (!g_bound_count) { DeleteFileW(path); return; }
    f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    for (i = 0; i < g_bound_count; i++) {
        int n = WideCharToMultiByte(CP_UTF8, 0, g_bound[i].instance_id, -1, line, sizeof(line) - 2, NULL, NULL);
        if (n <= 1) continue;
        line[n - 1] = '\n';
        WriteFile(f, line, (DWORD)n, &wr, NULL);
    }
    FlushFileBuffers(f);
    CloseHandle(f);
}

static void bound_add(const wchar_t *bus_id, const wchar_t *instance_id)
{
    int i;
    AcquireSRWLockExclusive(&g_bound_lock);
    for (i = 0; i < g_bound_count; i++)
        if (wcscmp(g_bound[i].bus_id, bus_id) == 0) break;
    if (i == g_bound_count && g_bound_count < VM_USB_MAX_DEVICES) g_bound_count++;
    if (i < g_bound_count) {
        wcscpy_s(g_bound[i].bus_id, ARRAYSIZE(g_bound[i].bus_id), bus_id);
        wcsncpy_s(g_bound[i].instance_id, ARRAYSIZE(g_bound[i].instance_id), instance_id, _TRUNCATE);
        g_bound[i].since = GetTickCount64();
    }
    shared_file_write_locked();
    ReleaseSRWLockExclusive(&g_bound_lock);
}

static void bound_remove(const wchar_t *bus_id)
{
    int i;
    AcquireSRWLockExclusive(&g_bound_lock);
    for (i = 0; i < g_bound_count; i++) {
        if (wcscmp(g_bound[i].bus_id, bus_id) == 0) {
            g_bound[i] = g_bound[--g_bound_count];
            break;
        }
    }
    shared_file_write_locked();
    ReleaseSRWLockExclusive(&g_bound_lock);
}

/* ---- Small helpers ---- */

static void set_msg(wchar_t *msg, size_t chars, const wchar_t *fmt, ...)
{
    va_list ap;
    if (!msg || !chars) return;
    va_start(ap, fmt);
    _vsnwprintf_s(msg, chars, _TRUNCATE, fmt, ap);
    va_end(ap);
}

/* Digits, '-' and '.' only ("1-12", "2-3.1"): safe on a command line. */
static BOOL clean_bus_id(const wchar_t *in, wchar_t *out, size_t chars)
{
    size_t n = 0;
    if (!in || !in[0]) return FALSE;
    for (; in[n]; n++) {
        if (n + 1 >= chars) return FALSE;
        if (!((in[n] >= L'0' && in[n] <= L'9') || in[n] == L'-' || in[n] == L'.')) return FALSE;
        out[n] = in[n];
    }
    out[n] = 0;
    return TRUE;
}

static BOOL usbipd_path(wchar_t *path, size_t chars)
{
    DWORD n = ExpandEnvironmentStringsW(L"%ProgramW6432%\\usbipd-win\\usbipd.exe", path, (DWORD)chars);
    if (!n || n > chars || path[0] == L'%')
        n = ExpandEnvironmentStringsW(L"%ProgramFiles%\\usbipd-win\\usbipd.exe", path, (DWORD)chars);
    if (!n || n > chars) return FALSE;
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

BOOL vm_usb_host_ready(void)
{
    wchar_t path[MAX_PATH];
    return usbipd_path(path, ARRAYSIZE(path));
}

/* Run a program without a window and wait for it. out (may be NULL) gets
   its standard output, NUL-terminated. FALSE when it could not be started
   or did not end in time (it is ended then). */
static BOOL run_program(const wchar_t *exe, const wchar_t *args, DWORD timeout_ms,
                        char *out, size_t out_bytes, DWORD *exit_code)
{
    wchar_t cmd[2048];
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    HANDLE rd = NULL, wr = NULL, nul;
    size_t used = 0;
    ULONGLONG deadline = GetTickCount64() + timeout_ms;
    BOOL ok = FALSE;

    if (out && out_bytes) out[0] = 0;
    if (exit_code) *exit_code = (DWORD)-1;
    if (swprintf_s(cmd, ARRAYSIZE(cmd), L"\"%s\" %s", exe, args) < 0) return FALSE;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return FALSE;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                      &sa, OPEN_EXISTING, 0, NULL);

    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = wr;
    si.hStdError = nul;
    ZeroMemory(&pi, sizeof(pi));
    if (CreateProcessW(exe, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        CloseHandle(wr);
        wr = NULL;
        for (;;) {
            DWORD avail = 0, got = 0;
            char buf[4096];
            if (PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL) && avail) {
                if (!ReadFile(rd, buf, sizeof(buf), &got, NULL) || !got) break;
                if (out && used + 1 < out_bytes) {
                    size_t take = got;
                    if (take > out_bytes - 1 - used) take = out_bytes - 1 - used;
                    memcpy(out + used, buf, take);
                    used += take;
                    out[used] = 0;
                }
                continue;
            }
            if (WaitForSingleObject(pi.hProcess, 30) == WAIT_OBJECT_0) {
                /* Ended: take what is left in the pipe. */
                if (!(PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL) && avail)) { ok = TRUE; break; }
                continue;
            }
            if (GetTickCount64() > deadline) { TerminateProcess(pi.hProcess, 1); break; }
        }
        if (ok && exit_code) GetExitCodeProcess(pi.hProcess, exit_code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    if (wr) CloseHandle(wr);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    CloseHandle(rd);
    return ok;
}

static BOOL run_usbipd(const wchar_t *args, DWORD timeout_ms, char *out, size_t out_bytes, DWORD *exit_code)
{
    wchar_t exe[MAX_PATH];
    if (!usbipd_path(exe, ARRAYSIZE(exe))) return FALSE;
    return run_program(exe, args, timeout_ms, out, out_bytes, exit_code);
}

/* ---- usbipd state (JSON) ---- */

/* The value of "key" inside [obj, end): a string (unescaped into out) is
   TRUE, null or anything else FALSE. */
static BOOL json_string(const char *obj, const char *end, const char *key, char *out, size_t out_bytes)
{
    char pat[64];
    const char *p;
    size_t n = 0;
    out[0] = 0;
    sprintf_s(pat, sizeof(pat), "\"%s\"", key);
    for (p = obj; (p = strstr(p, pat)) != NULL && p < end; p += strlen(pat)) {
        const char *q = p + strlen(pat);
        while (q < end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
        if (q >= end || *q != ':') continue;   /* the text was a value, not a key */
        q++;
        while (q < end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
        if (q >= end || *q != '"') return FALSE;
        for (q++; q < end && *q != '"'; q++) {
            char c = *q;
            if (c == '\\' && q + 1 < end) {
                q++;
                c = *q;
                if (c == 'n' || c == 'r' || c == 't') c = ' ';
                else if (c == 'u' && q + 4 < end) {
                    /* \uXXXX: keep ASCII, anything else becomes '?'. */
                    unsigned v = 0;
                    int k;
                    for (k = 1; k <= 4; k++) {
                        char h = q[k];
                        v = v * 16 + (h >= '0' && h <= '9' ? (unsigned)(h - '0')
                                      : h >= 'a' && h <= 'f' ? (unsigned)(h - 'a' + 10)
                                      : h >= 'A' && h <= 'F' ? (unsigned)(h - 'A' + 10) : 0u);
                    }
                    q += 4;
                    c = (v >= 0x20 && v < 0x7F) ? (char)v : '?';
                }
            }
            if (n + 1 < out_bytes) out[n++] = c;
        }
        out[n] = 0;
        return TRUE;
    }
    return FALSE;
}

/* The end of the JSON object that starts at p ('{'), strings skipped. */
static const char *json_object_end(const char *p)
{
    int depth = 0;
    BOOL in_str = FALSE;
    for (; *p; p++) {
        if (in_str) {
            if (*p == '\\' && p[1]) p++;
            else if (*p == '"') in_str = FALSE;
        } else if (*p == '"') in_str = TRUE;
        else if (*p == '{') depth++;
        else if (*p == '}' && --depth == 0) return p + 1;
    }
    return p;
}

static void to_wide(const char *utf8, wchar_t *out, size_t chars)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out, (int)chars)) out[0] = 0;
    out[chars - 1] = 0;
}

/* "USB\VID_046D&PID_C539\..." -> "046d:c539". */
static void vid_pid_of(const char *instance, wchar_t *out, size_t chars)
{
    const char *v = strstr(instance, "VID_"), *p = strstr(instance, "PID_");
    out[0] = 0;
    if (v && p && strlen(v) >= 8 && strlen(p) >= 8) {
        swprintf_s(out, chars, L"%.4S:%.4S", v + 4, p + 4);
        CharLowerW(out);
    }
}

static void release_idle(const VmUsbList *list, const char running_ips[][32], int ip_count);

/* ---- The usbipd service: running only while something is shared ---- */

#define USBIPD_SERVICE L"usbipd"

static SRWLOCK g_service_lock = SRWLOCK_INIT;

static DWORD service_wait(SC_HANDLE svc, DWORD pending, DWORD timeout_ms)
{
    SERVICE_STATUS_PROCESS st;
    DWORD got, t0 = GetTickCount();
    for (;;) {
        if (!QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, (LPBYTE)&st, sizeof(st), &got)) return 0;
        if (st.dwCurrentState != pending || GetTickCount() - t0 > timeout_ms) return st.dwCurrentState;
        Sleep(200);
    }
}

/* Before a bind: start the service if it is stopped. */
static BOOL service_ensure_running(wchar_t *msg, size_t msg_chars)
{
    SC_HANDLE scm, svc;
    SERVICE_STATUS_PROCESS st;
    DWORD got, state, err = 0;
    BOOL ok = FALSE;

    AcquireSRWLockExclusive(&g_service_lock);
    scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    svc = scm ? OpenServiceW(scm, USBIPD_SERVICE, SERVICE_QUERY_STATUS | SERVICE_START) : NULL;
    if (!svc) {
        err = GetLastError();
        set_msg(msg, msg_chars, L"The usbipd service of " VM_USB_HOST_PRODUCT L" was not found (error %lu). "
                L"Choose \"Set up USB passthrough\" again.", err);
        goto out;
    }
    if (!QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, (LPBYTE)&st, sizeof(st), &got)) goto fail;
    state = st.dwCurrentState;
    if (state == SERVICE_STOP_PENDING) state = service_wait(svc, SERVICE_STOP_PENDING, 15000);
    if (state == SERVICE_STOPPED) {
        if (!StartServiceW(svc, 0, NULL) && GetLastError() != ERROR_SERVICE_ALREADY_RUNNING) goto fail;
        state = SERVICE_START_PENDING;
        ui_log(L"USB: starting the usbipd service.");
    }
    if (state == SERVICE_START_PENDING) state = service_wait(svc, SERVICE_START_PENDING, 20000);
    ok = state == SERVICE_RUNNING;
    if (!ok) {
        set_msg(msg, msg_chars, L"The usbipd service of " VM_USB_HOST_PRODUCT L" did not start (state %lu).", state);
        goto out;
    }
    goto out;
fail:
    err = GetLastError();
    if (err == ERROR_SERVICE_DISABLED)
        set_msg(msg, msg_chars, L"The usbipd service is disabled on this PC. Set it to Manual in Services "
                L"(services.msc) to share USB devices.");
    else
        set_msg(msg, msg_chars, L"The usbipd service could not be started (error %lu).", err);
out:
    if (svc) CloseServiceHandle(svc);
    if (scm) CloseServiceHandle(scm);
    ReleaseSRWLockExclusive(&g_service_lock);
    return ok;
}

/* Is any device of this PC connected to a client right now (a VM, or
   another program such as WSL)? Unknown counts as yes. */
static BOOL any_device_attached(void)
{
    char *json;
    DWORD code = 1;
    BOOL any = TRUE;
    const size_t cap = 256 * 1024;
    json = (char *)HeapAlloc(GetProcessHeap(), 0, cap);
    if (!json) return TRUE;
    if (run_usbipd(L"state", 5000, json, cap, &code) && code == 0) {
        const char *p = strstr(json, "\"Devices\"");
        char client[80];
        any = FALSE;
        p = p ? strchr(p, '[') : NULL;
        while (p && !any) {
            const char *end;
            p = strchr(p, '{');
            if (!p) break;
            end = json_object_end(p);
            any = json_string(p, end, "ClientIPAddress", client, sizeof(client)) && client[0];
            p = end;
        }
    }
    HeapFree(GetProcessHeap(), 0, json);
    return any;
}

/* Once nothing is shared: stop the service, but only when it is set to start
   on demand and no client of any program holds a device. */
static void service_stop_if_idle(void)
{
    SC_HANDLE scm, svc;
    QUERY_SERVICE_CONFIGW *cfg = NULL;
    SERVICE_STATUS_PROCESS st;
    SERVICE_STATUS ss;
    DWORD need = 0, got;
    BOOL any;

    AcquireSRWLockShared(&g_bound_lock);
    any = g_bound_count > 0;
    ReleaseSRWLockShared(&g_bound_lock);
    if (any || !vm_usb_host_ready()) return;

    AcquireSRWLockExclusive(&g_service_lock);
    scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    svc = scm ? OpenServiceW(scm, USBIPD_SERVICE, SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS | SERVICE_STOP) : NULL;
    if (!svc) goto out;
    QueryServiceConfigW(svc, NULL, 0, &need);
    cfg = need ? (QUERY_SERVICE_CONFIGW *)HeapAlloc(GetProcessHeap(), 0, need) : NULL;
    if (!cfg || !QueryServiceConfigW(svc, cfg, need, &need)) goto out;
    if (cfg->dwStartType != SERVICE_DEMAND_START) goto out;      /* automatic: the user wants it running */
    if (!QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, (LPBYTE)&st, sizeof(st), &got) ||
        st.dwCurrentState != SERVICE_RUNNING) goto out;
    if (any_device_attached()) goto out;
    AcquireSRWLockShared(&g_bound_lock);
    any = g_bound_count > 0;                                     /* a bind may have started meanwhile */
    ReleaseSRWLockShared(&g_bound_lock);
    if (any) goto out;
    if (ControlService(svc, SERVICE_CONTROL_STOP, &ss))
        ui_log(L"USB: nothing is shared any more; the usbipd service is stopped.");
    else
        ui_log(L"USB: the usbipd service could not be stopped (error %lu).", GetLastError());
out:
    if (cfg) HeapFree(GetProcessHeap(), 0, cfg);
    if (svc) CloseServiceHandle(svc);
    if (scm) CloseServiceHandle(scm);
    ReleaseSRWLockExclusive(&g_service_lock);
}

/* After installing usbipd-win: start on demand, and not running now. */
static void service_set_on_demand(void)
{
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    SC_HANDLE svc = scm ? OpenServiceW(scm, USBIPD_SERVICE, SERVICE_CHANGE_CONFIG) : NULL;
    if (svc && ChangeServiceConfigW(svc, SERVICE_NO_CHANGE, SERVICE_DEMAND_START, SERVICE_NO_CHANGE,
                                    NULL, NULL, NULL, NULL, NULL, NULL, NULL))
        ui_log(L"USB setup: the usbipd service starts only while a device is shared.");
    else
        ui_log(L"USB setup: the usbipd service could not be set to start on demand (error %lu); it keeps running.",
               GetLastError());
    if (svc) CloseServiceHandle(svc);
    if (scm) CloseServiceHandle(scm);
    service_stop_if_idle();
}

BOOL vm_usb_list(VmUsbList *out)
{
    char *json;
    const char *p;
    DWORD code = 1;
    const size_t cap = 256 * 1024;

    ZeroMemory(out, sizeof(*out));
    json = (char *)HeapAlloc(GetProcessHeap(), 0, cap);
    if (!json) return FALSE;
    if (!run_usbipd(L"state", 5000, json, cap, &code) || code != 0) {
        HeapFree(GetProcessHeap(), 0, json);
        return FALSE;
    }
    p = strstr(json, "\"Devices\"");
    p = p ? strchr(p, '[') : NULL;
    while (p && out->count < VM_USB_MAX_DEVICES) {
        const char *end;
        char bus[64], text[512];
        VmUsbDevice *d;
        p = strchr(p, '{');
        if (!p) break;
        end = json_object_end(p);
        if (json_string(p, end, "BusId", bus, sizeof(bus)) && bus[0]) {
            /* Without a bus id the device is remembered but not plugged in. */
            d = &out->dev[out->count];
            to_wide(bus, d->bus_id, ARRAYSIZE(d->bus_id));
            if (clean_bus_id(d->bus_id, d->bus_id, ARRAYSIZE(d->bus_id))) {
                json_string(p, end, "Description", text, sizeof(text));
                to_wide(text, d->description, ARRAYSIZE(d->description));
                json_string(p, end, "InstanceId", text, sizeof(text));
                to_wide(text, d->instance_id, ARRAYSIZE(d->instance_id));
                vid_pid_of(text, d->vid_pid, ARRAYSIZE(d->vid_pid));
                d->shared = json_string(p, end, "PersistedGuid", text, sizeof(text));
                d->attached = json_string(p, end, "ClientIPAddress", text, sizeof(text));
                to_wide(text, d->client, ARRAYSIZE(d->client));
                out->count++;
            }
        }
        p = end;
    }
    HeapFree(GetProcessHeap(), 0, json);
    release_idle(out, NULL, 0);
    return TRUE;
}

static BOOL usbipd_unbind(const wchar_t *bus_id)
{
    wchar_t args[64];
    DWORD code = 1;
    swprintf_s(args, ARRAYSIZE(args), L"unbind --busid %s", bus_id);
    return run_usbipd(args, 20000, NULL, 0, &code) && code == 0;
}

/* Devices this app shared that no client holds (the device was detached in
   the guest, the guest shut down cleanly): stop sharing them, which gives a
   forced device its normal driver back. With running_ips, also the ones
   whose client is a VM that does not run any more (it was powered off, so
   usbipd still shows its connection). */
static void release_idle(const VmUsbList *list, const char running_ips[][32], int ip_count)
{
    wchar_t drop[VM_USB_MAX_DEVICES][16];
    int n = 0, i, k, j;
    ULONGLONG now = GetTickCount64();

    AcquireSRWLockShared(&g_bound_lock);
    for (i = 0; i < g_bound_count; i++) {
        BOOL held = FALSE;
        if (now - g_bound[i].since < BOUND_GRACE_MS) continue;
        for (k = 0; k < list->count; k++) {
            const VmUsbDevice *u = &list->dev[k];
            if (wcscmp(u->bus_id, g_bound[i].bus_id) != 0 || !u->attached) continue;
            held = TRUE;
            if (running_ips) {
                char client[48];
                WideCharToMultiByte(CP_ACP, 0, u->client, -1, client, sizeof(client), NULL, NULL);
                held = FALSE;
                for (j = 0; j < ip_count; j++)
                    if (strcmp(running_ips[j], client) == 0) held = TRUE;
            }
        }
        if (!held) wcscpy_s(drop[n++], ARRAYSIZE(drop[0]), g_bound[i].bus_id);
    }
    ReleaseSRWLockShared(&g_bound_lock);
    for (i = 0; i < n; i++) {
        usbipd_unbind(drop[i]);
        bound_remove(drop[i]);
        ui_log(L"USB: %s is no longer in a VM; it is back on this PC.", drop[i]);
    }
    if (n) service_stop_if_idle();
}

void vm_usb_release_all(void)
{
    wchar_t all[VM_USB_MAX_DEVICES][16];
    int n, i;
    AcquireSRWLockExclusive(&g_bound_lock);
    n = g_bound_count;
    for (i = 0; i < n; i++) wcscpy_s(all[i], ARRAYSIZE(all[0]), g_bound[i].bus_id);
    ReleaseSRWLockExclusive(&g_bound_lock);
    /* The file entry of a device goes only once it is unbound, so an exit
       that is cut short is finished by the next start. */
    for (i = 0; i < n; i++) {
        if (usbipd_unbind(all[i])) bound_remove(all[i]);
    }
    if (n) service_stop_if_idle();
}

/* ---- VMs stopping, and what a previous run left behind ---- */

typedef struct { int count; char ips[VM_USB_MAX_DEVICES][32]; } VmsChanged;
static volatile LONG g_sync_busy;

static DWORD WINAPI vms_changed_proc(LPVOID param)
{
    VmsChanged *v = (VmsChanged *)param;
    VmUsbList *list = (VmUsbList *)HeapAlloc(GetProcessHeap(), 0, sizeof(VmUsbList));
    /* A guest that shut down cleanly detaches its devices itself; give
       usbipd a moment to see that before deciding. */
    Sleep(1500);
    if (list && vm_usb_list(list))
        release_idle(list, (const char (*)[32])v->ips, v->count);
    if (list) HeapFree(GetProcessHeap(), 0, list);
    HeapFree(GetProcessHeap(), 0, v);
    InterlockedExchange(&g_sync_busy, 0);
    return 0;
}

void vm_usb_vms_changed(const char running_ips[][32], int count)
{
    VmsChanged *v;
    HANDLE th;
    int i;
    BOOL any;
    AcquireSRWLockShared(&g_bound_lock);
    any = g_bound_count > 0;
    ReleaseSRWLockShared(&g_bound_lock);
    if (!any) return;
    if (InterlockedCompareExchange(&g_sync_busy, 1, 0) != 0) return;   /* one at a time; the next change asks again */
    v = (VmsChanged *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*v));
    if (!v) { InterlockedExchange(&g_sync_busy, 0); return; }
    for (i = 0; i < count && v->count < VM_USB_MAX_DEVICES; i++)
        if (running_ips[i][0]) strcpy_s(v->ips[v->count++], sizeof(v->ips[0]), running_ips[i]);
    th = CreateThread(NULL, 0, vms_changed_proc, v, 0, NULL);
    if (!th) { HeapFree(GetProcessHeap(), 0, v); InterlockedExchange(&g_sync_busy, 0); return; }
    CloseHandle(th);
}

/* Only hex digits and '-': safe on a command line. */
static BOOL clean_guid(const char *in, wchar_t *out, size_t chars)
{
    size_t n = 0;
    for (; in[n]; n++) {
        char c = in[n];
        if (n + 1 >= chars) return FALSE;
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F') || c == '-')) return FALSE;
        out[n] = (wchar_t)c;
    }
    out[n] = 0;
    return n >= 32;
}

static DWORD WINAPI startup_proc(LPVOID param)
{
    wchar_t path[MAX_PATH];
    char *left = NULL, *json = NULL;
    const size_t cap = 256 * 1024;
    HANDLE f;
    DWORD got = 0, code = 1;
    const char *p;
    (void)param;

    shared_file_path(path, ARRAYSIZE(path));
    f = path[0] ? CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL)
                : INVALID_HANDLE_VALUE;
    if (f == INVALID_HANDLE_VALUE) return 0;      /* nothing was left shared */
    left = (char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 32768);
    if (left) ReadFile(f, left, 32767, &got, NULL);
    CloseHandle(f);
    json = (char *)HeapAlloc(GetProcessHeap(), 0, cap);
    if (!left || !got || !json || !vm_usb_host_ready() ||
        !run_usbipd(L"state", 5000, json, cap, &code) || code != 0)
        goto done;

    p = strstr(json, "\"Devices\"");
    p = p ? strchr(p, '[') : NULL;
    while (p) {
        const char *end;
        char instance[512], guid[80], client[80], bus[64], line[520];
        wchar_t wguid[64], args[96], winst[200], wbus[16];
        p = strchr(p, '{');
        if (!p) break;
        end = json_object_end(p);
        /* A whole line of the file: the instance id of a device this app bound. */
        if (json_string(p, end, "InstanceId", instance, sizeof(instance)) && instance[0] &&
            json_string(p, end, "PersistedGuid", guid, sizeof(guid)) &&
            sprintf_s(line, sizeof(line), "%s\n", instance) > 0 &&
            (strncmp(left, line, strlen(line)) == 0 || strstr(left, line) != NULL)) {
            to_wide(instance, winst, ARRAYSIZE(winst));
            if (json_string(p, end, "ClientIPAddress", client, sizeof(client)) &&
                json_string(p, end, "BusId", bus, sizeof(bus))) {
                /* A VM that kept running still has it: keep looking after it. */
                to_wide(bus, wbus, ARRAYSIZE(wbus));
                if (clean_bus_id(wbus, wbus, ARRAYSIZE(wbus))) bound_add(wbus, winst);
            } else if (clean_guid(guid, wguid, ARRAYSIZE(wguid))) {
                swprintf_s(args, ARRAYSIZE(args), L"unbind --guid %s", wguid);
                code = 1;
                if (run_usbipd(args, 30000, NULL, 0, &code) && code == 0)
                    ui_log(L"USB: a device left shared by the last run (%s) is back on this PC.", winst);
                else
                    ui_log(L"USB: a device left shared by the last run could not be given back (%s, code %lu).", winst, code);
            }
        }
        p = end;
    }
    /* The file now lists what is still bound (written by bound_add), or goes. */
    AcquireSRWLockExclusive(&g_bound_lock);
    shared_file_write_locked();
    ReleaseSRWLockExclusive(&g_bound_lock);
done:
    if (left) HeapFree(GetProcessHeap(), 0, left);
    if (json) HeapFree(GetProcessHeap(), 0, json);
    return 0;
}

void vm_usb_startup(void)
{
    HANDLE th = CreateThread(NULL, 0, startup_proc, NULL, 0, NULL);
    if (th) CloseHandle(th);
}

/* ---- Guest side ---- */

static BOOL guest_usable(const AsbGuestTarget *vm, wchar_t *msg, size_t chars)
{
    if (!vm || !vm->found || !vm->running) {
        set_msg(msg, chars, L"The VM is not running.");
        return FALSE;
    }
    if (!vm->has_agent) {
        set_msg(msg, chars, L"USB devices can only be connected to Windows VMs set up by App Sandbox.");
        return FALSE;
    }
    if (!vm->agent_online || !vm->has_exec) {
        set_msg(msg, chars, L"The VM is not ready yet (still starting, or its guest components need an update).");
        return FALSE;
    }
    return TRUE;
}

BOOL vm_usb_guest_ready(const AsbGuestTarget *vm)
{
    AsbGuestResult r;
    BOOL yes;
    if (!guest_usable(vm, NULL, 0)) return FALSE;
    ZeroMemory(&r, sizeof(r));
    yes = asb_guest_exec(vm, "if exist \"" GUEST_USBIP_EXE "\" (echo usbip-yes) else (echo usbip-no)",
                         NULL, ASB_EXEC_SHELL, 15000, 4096, &r) == ASB_GUEST_OK &&
          r.out && strstr(r.out, "usbip-yes") != NULL;
    asb_guest_free(&r);
    return yes;
}

/* ---- A device this PC will not let go of ---- */

/* The device, or one of the devices under it, is a disk (its driver is
   USBSTOR or UASPStor). Taking a disk away while this PC uses it loses data. */
static BOOL is_storage(const wchar_t *instance_id)
{
    DEVINST dev;
    wchar_t service[64];
    ULONG size = sizeof(service), type = 0;
    if (CM_Locate_DevNodeW(&dev, (DEVINSTID_W)instance_id, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS)
        return FALSE;
    if (CM_Get_DevNode_Registry_PropertyW(dev, CM_DRP_SERVICE, &type, service, &size, 0) != CR_SUCCESS)
        return FALSE;
    return _wcsicmp(service, L"USBSTOR") == 0 || _wcsicmp(service, L"UASPStor") == 0;
}

/* Re-plug the device without touching it: ask its hub to cycle the port.
   To this PC that is the device being pulled out and put back, so programs
   that had it open lose it and the driver chosen by a forced bind loads. */
static BOOL cycle_port(const wchar_t *instance_id)
{
    DEVINST dev, hub;
    wchar_t hub_id[MAX_DEVICE_ID_LEN], *paths = NULL;
    ULONG port = 0, size = sizeof(port), type = 0, len = 0;
    USB_CYCLE_PORT_PARAMS p;
    HANDLE h;
    DWORD got = 0;
    BOOL ok = FALSE;

    if (CM_Locate_DevNodeW(&dev, (DEVINSTID_W)instance_id, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS ||
        CM_Get_DevNode_Registry_PropertyW(dev, CM_DRP_ADDRESS, &type, &port, &size, 0) != CR_SUCCESS ||
        CM_Get_Parent(&hub, dev, 0) != CR_SUCCESS ||
        CM_Get_Device_IDW(hub, hub_id, ARRAYSIZE(hub_id), 0) != CR_SUCCESS)
        return FALSE;
    if (CM_Get_Device_Interface_List_SizeW(&len, (LPGUID)&GUID_DEVINTERFACE_USB_HUB, hub_id,
                                           CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS || len < 2)
        return FALSE;
    paths = (wchar_t *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, len * sizeof(wchar_t));
    if (!paths) return FALSE;
    if (CM_Get_Device_Interface_ListW((LPGUID)&GUID_DEVINTERFACE_USB_HUB, hub_id, paths, len,
                                      CM_GET_DEVICE_INTERFACE_LIST_PRESENT) == CR_SUCCESS && paths[0]) {
        h = CreateFileW(paths, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            ZeroMemory(&p, sizeof(p));
            p.ConnectionIndex = port;
            ok = DeviceIoControl(h, IOCTL_USB_HUB_CYCLE_PORT, &p, sizeof(p), &p, sizeof(p), &got, NULL);
            CloseHandle(h);
        }
    }
    HeapFree(GetProcessHeap(), 0, paths);
    return ok;
}

/* The device at bus_id as usbipd sees it now. */
static BOOL find_device(const wchar_t *bus_id, VmUsbDevice *out)
{
    VmUsbList *list = (VmUsbList *)HeapAlloc(GetProcessHeap(), 0, sizeof(VmUsbList));
    BOOL found = FALSE;
    int i;
    if (!list) return FALSE;
    if (vm_usb_list(list)) {
        for (i = 0; i < list->count && !found; i++) {
            if (wcscmp(list->dev[i].bus_id, bus_id) == 0) {
                *out = list->dev[i];
                found = TRUE;
            }
        }
    }
    HeapFree(GetProcessHeap(), 0, list);
    return found;
}

static BOOL guest_attach(const AsbGuestTarget *vm, const char *gateway, const wchar_t *bus,
                         BOOL low_latency, wchar_t *why, size_t why_chars)
{
    char cmd[320];
    AsbGuestResult r;
    BOOL ok;
    sprintf_s(cmd, sizeof(cmd), "\"" GUEST_USBIP_EXE "\" attach -r %s -b %S --once%s",
              gateway, bus, low_latency ? " --receive-mode low-latency" : "");
    ZeroMemory(&r, sizeof(r));
    ok = asb_guest_exec(vm, cmd, NULL, 0, 45000, 16384, &r) == ASB_GUEST_OK && r.exit_code == 0 && !r.timed_out;
    if (!ok && why && why_chars) {
        const char *text = (r.err && r.err[0]) ? r.err : (r.out && r.out[0]) ? r.out : r.message;
        to_wide(text ? text : "", why, why_chars);
    }
    asb_guest_free(&r);
    return ok;
}

/* Second try for a device a program on this PC keeps open: bind it forced
   and re-plug it, then attach. The device is already unbound. */
static BOOL attach_forced(const AsbGuestTarget *vm, const char *gateway, const wchar_t *bus,
                          BOOL low_latency, wchar_t *msg, size_t msg_chars)
{
    VmUsbDevice dev;
    wchar_t args[64], why[400] = L"";
    DWORD code = 1;
    int i;

    if (!find_device(bus, &dev) || !dev.instance_id[0]) {
        set_msg(msg, msg_chars, L"The device is no longer plugged into this PC.");
        return FALSE;
    }
    if (is_storage(dev.instance_id)) {
        set_msg(msg, msg_chars, L"This PC is still using the drive, so it was not taken away. "
                L"Close the programs and windows that use it and try again.");
        return FALSE;
    }
    ui_log(L"USB: %s is held by a program on this PC; taking it with a forced bind.", bus);
    bound_add(bus, dev.instance_id);
    swprintf_s(args, ARRAYSIZE(args), L"bind --force --busid %s", bus);
    if (!run_usbipd(args, 60000, NULL, 0, &code) || code != 0) {
        usbipd_unbind(bus);
        bound_remove(bus);
        set_msg(msg, msg_chars, L"usbipd-win could not take the device (forced bind failed, code %lu).", code);
        return FALSE;
    }
    if (!cycle_port(dev.instance_id))
        ui_log(L"USB: the port of %s could not be cycled; unplug the device and plug it in again.", bus);
    /* It comes back within a second or two; the guest is told once usbipd
       lists it again. */
    for (i = 0; i < 20; i++) {
        Sleep(500);
        if (i >= 3 && find_device(bus, &dev)) break;
    }
    if (guest_attach(vm, gateway, bus, low_latency, why, ARRAYSIZE(why))) {
        ui_log(L"USB: %s connected to \"%s\" (forced).", bus, vm->name);
        return TRUE;
    }
    usbipd_unbind(bus);
    bound_remove(bus);
    set_msg(msg, msg_chars, L"The VM could not connect the device, also after taking it from the "
            L"programs of this PC.\n\n%s", why);
    return FALSE;
}

/* ---- Attach / detach ---- */

BOOL vm_usb_attach(const AsbGuestTarget *vm, const char *guest_ip, const wchar_t *bus_id,
                   BOOL low_latency, wchar_t *msg, size_t msg_chars)
{
    wchar_t bus[16], args[64], why[400] = L"";
    char gateway[32];
    const char *dot;
    DWORD code = 1;
    VmUsbDevice dev;

    if (!clean_bus_id(bus_id, bus, ARRAYSIZE(bus))) {
        set_msg(msg, msg_chars, L"That is not a USB port of this PC.");
        return FALSE;
    }
    if (!vm_usb_host_ready()) {
        set_msg(msg, msg_chars, L"usbipd-win is not installed on this PC. Choose \"Set up USB passthrough\" first.");
        return FALSE;
    }
    if (!guest_usable(vm, msg, msg_chars)) return FALSE;
    /* The guest reaches this PC at the first address of its NAT network. */
    dot = guest_ip ? strrchr(guest_ip, '.') : NULL;
    if (!dot || (size_t)(dot - guest_ip) + 3 > sizeof(gateway)) {
        set_msg(msg, msg_chars, L"USB devices need the VM on App Sandbox's NAT network.");
        return FALSE;
    }
    memcpy(gateway, guest_ip, (size_t)(dot - guest_ip) + 1);
    strcpy_s(gateway + (dot - guest_ip) + 1, sizeof(gateway) - (size_t)(dot - guest_ip) - 1, "1");

    if (!vm_usb_guest_ready(vm)) {
        set_msg(msg, msg_chars, L"The VM does not have the USB client yet. Choose \"Set up USB passthrough\" first.");
        return FALSE;
    }

    if (!find_device(bus, &dev) || !dev.instance_id[0]) {
        set_msg(msg, msg_chars, L"The device is no longer plugged into this PC.");
        return FALSE;
    }
    if (!service_ensure_running(msg, msg_chars)) return FALSE;
    /* Written down before the bind, so a bind that is never undone (the PC
       loses power) is still cleaned up by the next start. */
    bound_add(bus, dev.instance_id);
    swprintf_s(args, ARRAYSIZE(args), L"bind --busid %s", bus);
    if (!run_usbipd(args, 30000, NULL, 0, &code) || code != 0) {
        bound_remove(bus);
        service_stop_if_idle();
        set_msg(msg, msg_chars, L"usbipd-win could not share the device (bind failed, code %lu).", code);
        return FALSE;
    }
    if (guest_attach(vm, gateway, bus, low_latency, why, ARRAYSIZE(why))) {
        ui_log(L"USB: %s connected to \"%s\".", bus, vm->name);
        return TRUE;
    }
    /* Most often: a program on this PC has the device open and Windows will
       not take it from that program. */
    usbipd_unbind(bus);
    bound_remove(bus);
    if (attach_forced(vm, gateway, bus, low_latency, msg, msg_chars)) return TRUE;
    service_stop_if_idle();
    return FALSE;
}

BOOL vm_usb_detach(const wchar_t *bus_id, wchar_t *msg, size_t msg_chars)
{
    wchar_t bus[16];
    if (!clean_bus_id(bus_id, bus, ARRAYSIZE(bus))) {
        set_msg(msg, msg_chars, L"That is not a USB port of this PC.");
        return FALSE;
    }
    /* Not shared any more: usbipd takes the device from its client and gives
       it back to this PC. */
    if (!usbipd_unbind(bus)) {
        set_msg(msg, msg_chars, L"usbipd-win could not take the device back (unbind failed).");
        return FALSE;
    }
    bound_remove(bus);
    ui_log(L"USB: %s is back on this PC.", bus);
    service_stop_if_idle();
    return TRUE;
}

/* ---- Setup: download, check, install ---- */

static BOOL download(const wchar_t *url, const wchar_t *path)
{
    URL_COMPONENTS uc;
    wchar_t host[256], upath[2048];
    HINTERNET s = NULL, c = NULL, q = NULL;
    HANDLE f = INVALID_HANDLE_VALUE;
    DWORD status = 0, len = sizeof(status);
    BOOL ok = FALSE;
    static BYTE buf[65536];
    static SRWLOCK lock = SRWLOCK_INIT;   /* buf: one download at a time */

    ZeroMemory(&uc, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host;  uc.dwHostNameLength = ARRAYSIZE(host);
    uc.lpszUrlPath = upath;  uc.dwUrlPathLength = ARRAYSIZE(upath);
    if (!WinHttpCrackUrl(url, 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) return FALSE;

    AcquireSRWLockExclusive(&lock);
    s = WinHttpOpen(L"AppSandbox/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (s) c = WinHttpConnect(s, host, uc.nPort, 0);
    if (c) q = WinHttpOpenRequest(c, L"GET", upath, NULL, WINHTTP_NO_REFERER,
                                  WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!q || !WinHttpSendRequest(q, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(q, NULL))
        goto done;
    WinHttpQueryHeaders(q, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
    if (status / 100 != 2) { ui_log(L"USB setup: download answered HTTP %lu.", status); goto done; }
    f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) goto done;
    for (;;) {
        DWORD avail = 0, rd = 0, wr = 0;
        if (!WinHttpQueryDataAvailable(q, &avail)) goto done;
        if (!avail) break;
        if (avail > sizeof(buf)) avail = sizeof(buf);
        if (!WinHttpReadData(q, buf, avail, &rd)) goto done;
        if (!rd) break;
        if (!WriteFile(f, buf, rd, &wr, NULL) || wr != rd) goto done;
    }
    ok = TRUE;
done:
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (q) WinHttpCloseHandle(q);
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    ReleaseSRWLockExclusive(&lock);
    if (!ok) DeleteFileW(path);
    return ok;
}

/* SHA-256 of an open file, as lower-case hex. */
static BOOL sha256_hex(HANDLE f, char *hex, size_t hex_bytes)
{
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    BYTE digest[32], buf[65536];
    DWORD got = 0;
    BOOL ok = FALSE;
    int i;

    if (hex_bytes < 65) return FALSE;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) != 0) return FALSE;
    if (BCryptCreateHash(alg, &hash, NULL, 0, NULL, 0, 0) != 0) goto done;
    if (SetFilePointer(f, 0, NULL, FILE_BEGIN) == INVALID_SET_FILE_POINTER) goto done;
    while (ReadFile(f, buf, sizeof(buf), &got, NULL) && got)
        if (BCryptHashData(hash, buf, got, 0) != 0) goto done;
    if (BCryptFinishHash(hash, digest, sizeof(digest), 0) != 0) goto done;
    for (i = 0; i < 32; i++) sprintf_s(hex + i * 2, hex_bytes - (size_t)i * 2, "%02x", digest[i]);
    ok = TRUE;
done:
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

static BOOL signature_valid(const wchar_t *path, HANDLE f)
{
    WINTRUST_FILE_INFO fi;
    WINTRUST_DATA wd;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    LONG st;

    ZeroMemory(&fi, sizeof(fi));
    fi.cbStruct = sizeof(fi);
    fi.pcwszFilePath = path;
    fi.hFile = f;
    ZeroMemory(&wd, sizeof(wd));
    wd.cbStruct = sizeof(wd);
    wd.dwUIChoice = WTD_UI_NONE;
    wd.fdwRevocationChecks = WTD_REVOKE_NONE;
    wd.dwUnionChoice = WTD_CHOICE_FILE;
    wd.pFile = &fi;
    wd.dwStateAction = WTD_STATEACTION_VERIFY;
    st = WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &wd);
    wd.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &wd);
    return st == ERROR_SUCCESS;
}

/* Download url to %ProgramData%\AppSandbox\usb\<name> and return it open for
   reading (no write or delete sharing) once the hash and the signature are
   right. INVALID_HANDLE_VALUE with msg otherwise. */
static HANDLE fetch_checked(const wchar_t *url, const wchar_t *name, const char *sha256,
                            wchar_t *path, size_t path_chars, wchar_t *msg, size_t msg_chars)
{
    wchar_t dir[MAX_PATH];
    char hex[80];
    HANDLE f;

    if (!ExpandEnvironmentStringsW(L"%ProgramData%\\AppSandbox\\usb", dir, ARRAYSIZE(dir))) {
        set_msg(msg, msg_chars, L"The download folder could not be found.");
        return INVALID_HANDLE_VALUE;
    }
    CreateDirectoryW(dir, NULL);
    swprintf_s(path, path_chars, L"%s\\%s", dir, name);

    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE && sha256_hex(f, hex, sizeof(hex)) && _stricmp(hex, sha256) == 0 &&
        signature_valid(path, f))
        return f;   /* downloaded before */
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);

    ui_log(L"USB setup: downloading %s...", name);
    if (!download(url, path)) {
        set_msg(msg, msg_chars, L"%s could not be downloaded. Check the internet connection and try again.", name);
        return INVALID_HANDLE_VALUE;
    }
    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE || !sha256_hex(f, hex, sizeof(hex)) || _stricmp(hex, sha256) != 0 ||
        !signature_valid(path, f)) {
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        DeleteFileW(path);
        ui_log(L"USB setup: %s is not the expected file; deleted.", name);
        set_msg(msg, msg_chars, L"%s is not the file App Sandbox expects (wrong checksum or signature). "
                L"Nothing was installed.", name);
        return INVALID_HANDLE_VALUE;
    }
    return f;
}

static BOOL setup_host(wchar_t *msg, size_t msg_chars)
{
    wchar_t path[MAX_PATH], sys[MAX_PATH], exe[MAX_PATH], args[MAX_PATH + 64];
    HANDLE f;
    DWORD code = 1;
    BOOL ran;

    if (vm_usb_host_ready()) return TRUE;
    f = fetch_checked(USBIPD_URL, L"usbipd-win.msi", USBIPD_SHA256, path, ARRAYSIZE(path), msg, msg_chars);
    if (f == INVALID_HANDLE_VALUE) return FALSE;

    GetSystemDirectoryW(sys, ARRAYSIZE(sys));
    swprintf_s(exe, ARRAYSIZE(exe), L"%s\\msiexec.exe", sys);
    swprintf_s(args, ARRAYSIZE(args), L"/i \"%s\" /qn /norestart", path);
    ui_log(L"USB setup: installing " VM_USB_HOST_PRODUCT L" on this PC...");
    ran = run_program(exe, args, 10 * 60 * 1000, NULL, 0, &code);
    CloseHandle(f);
    if (!ran || (code != 0 && code != 3010) || !vm_usb_host_ready()) {
        set_msg(msg, msg_chars, VM_USB_HOST_PRODUCT L" could not be installed on this PC (installer code %lu).", code);
        return FALSE;
    }

    /* Its installer lets every local subnet reach TCP 3240. Only the VMs'
       NAT networks need to. */
    swprintf_s(exe, ARRAYSIZE(exe), L"%s\\netsh.exe", sys);
    code = 1;
    if (!run_program(exe, L"advfirewall firewall set rule name=\"usbipd\" new remoteip=" NAT_SUBNETS,
                     30000, NULL, 0, &code) || code != 0)
        ui_log(L"USB setup: the usbipd firewall rule could not be narrowed (code %lu); it allows every local subnet.", code);
    ui_log(L"USB setup: " VM_USB_HOST_PRODUCT L" installed.");
    service_set_on_demand();
    return TRUE;
}

static BOOL setup_guest(const AsbGuestTarget *vm, wchar_t *msg, size_t msg_chars)
{
    wchar_t path[MAX_PATH];
    HANDLE f;
    LARGE_INTEGER size;
    AsbGuestResult r;
    BOOL ok;

    if (!guest_usable(vm, msg, msg_chars)) return FALSE;
    if (vm_usb_guest_ready(vm)) return TRUE;
    f = fetch_checked(USBIP_URL, L"USBip-setup.exe", USBIP_SHA256, path, ARRAYSIZE(path), msg, msg_chars);
    if (f == INVALID_HANDLE_VALUE) return FALSE;

    ui_log(L"USB setup: installing " VM_USB_GUEST_PRODUCT L" in \"%s\"...", vm->name);
    ZeroMemory(&r, sizeof(r));
    ok = GetFileSizeEx(f, &size) && SetFilePointer(f, 0, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER &&
         asb_guest_write_file(vm, GUEST_SETUP_PATH, f, NULL, (UINT64)size.QuadPart, &r) == ASB_GUEST_OK;
    CloseHandle(f);
    asb_guest_free(&r);
    if (!ok) {
        set_msg(msg, msg_chars, L"The USB client could not be copied into the VM.");
        return FALSE;
    }
    ZeroMemory(&r, sizeof(r));
    ok = asb_guest_exec(vm, "\"" GUEST_SETUP_PATH "\" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP-",
                        NULL, 0, 10 * 60 * 1000, 4096, &r) == ASB_GUEST_OK && !r.timed_out && r.exit_code == 0;
    if (!ok)
        set_msg(msg, msg_chars, L"The USB client's installer failed in the VM (code %lu).", r.exit_code);
    asb_guest_free(&r);
    ZeroMemory(&r, sizeof(r));
    asb_guest_exec(vm, "del /q \"" GUEST_SETUP_PATH "\"", NULL, ASB_EXEC_SHELL, 15000, 1024, &r);
    asb_guest_free(&r);
    if (ok && !vm_usb_guest_ready(vm)) {
        set_msg(msg, msg_chars, L"The USB client's installer ran, but usbip.exe is not in the VM.");
        ok = FALSE;
    }
    if (ok) ui_log(L"USB setup: " VM_USB_GUEST_PRODUCT L" installed in \"%s\".", vm->name);
    return ok;
}

BOOL vm_usb_setup(const AsbGuestTarget *vm, wchar_t *msg, size_t msg_chars)
{
    if (msg && msg_chars) msg[0] = 0;
    if (!setup_host(msg, msg_chars)) return FALSE;
    if (vm && !setup_guest(vm, msg, msg_chars)) return FALSE;
    set_msg(msg, msg_chars, L"Open the menu again and choose a device under "
            L"\"USB devices\".\n\nIf a device does not connect the first time, restart the VM once.");
    return TRUE;
}

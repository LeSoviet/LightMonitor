/*
 * lightmonitor-cli.c - minimal DDC/CI (VESA MCCS) control for Windows monitors.
 *
 * Talks to the monitor over the display's I2C/DDC channel through dxva2.dll.
 * Everything is resolved at runtime with LoadLibrary/GetProcAddress, so the
 * only thing needed to build is a C compiler:
 *
 *     scripts\build.bat
 *
 * The monitor must have "DDC/CI" enabled in its own OSD menu.
 *
 * usage:
 *     LightMonitor-cli                     show every known feature
 *     LightMonitor-cli features            list feature names and VCP codes
 *     LightMonitor-cli <feature>           read one feature
 *     LightMonitor-cli <feature> <value>   write one feature (0-100, 0x hex or +5/-5)
 *     LightMonitor-cli get <code>          read an arbitrary VCP code
 *     LightMonitor-cli set <code> <value>  write an arbitrary VCP code
 *     LightMonitor-cli caps                dump the monitor capabilities string
 *     LightMonitor-cli list                list physical monitors
 *
 * examples:
 *     LightMonitor-cli brightness 40
 *     LightMonitor-cli brightness +5
 *     LightMonitor-cli contrast 50
 *     LightMonitor-cli input 17            switch to HDMI-1
 */

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PHYS_MONITORS 16
#define DESC_LEN 128

/* PHYSICAL_MONITOR, declared here so no SDK header is required. */
typedef struct {
    HANDLE handle;
    WCHAR  desc[DESC_LEN];
} PHYS_MON;

typedef BOOL (WINAPI *PFN_EnumMonitors)(HDC, LPCRECT, MONITORENUMPROC, LPARAM);
typedef BOOL (WINAPI *PFN_GetCount)(HMONITOR, LPDWORD);
typedef BOOL (WINAPI *PFN_GetPhys)(HMONITOR, DWORD, PHYS_MON *);
typedef BOOL (WINAPI *PFN_Destroy)(DWORD, PHYS_MON *);
typedef BOOL (WINAPI *PFN_GetVcp)(HANDLE, BYTE, LPVOID, LPDWORD, LPDWORD);
typedef BOOL (WINAPI *PFN_SetVcp)(HANDLE, BYTE, DWORD);
typedef BOOL (WINAPI *PFN_CapsLen)(HANDLE, LPDWORD);
typedef BOOL (WINAPI *PFN_CapsReply)(HANDLE, LPSTR, DWORD);

static PFN_EnumMonitors pEnumMonitors;
static PFN_GetCount     pGetCount;
static PFN_GetPhys      pGetPhys;
static PFN_Destroy      pDestroy;
static PFN_GetVcp       pGetVcp;
static PFN_SetVcp       pSetVcp;
static PFN_CapsLen      pCapsLen;
static PFN_CapsReply    pCapsReply;

static HMONITOR hmonitors[MAX_PHYS_MONITORS];
static int hmonitor_count;
static DWORD batch_counts[MAX_PHYS_MONITORS];
static int batch_offsets[MAX_PHYS_MONITORS];
static int batch_total;

typedef struct {
    const char *name;
    BYTE        code;
    int         continuous; /* non-continuous codes report a meaningless max */
    const char *note;
} FEATURE;

/* The codes this panel advertises in its capabilities string. */
static const FEATURE features[] = {
    { "brightness", 0x10, 1, "backlight 0-100" },
    { "contrast",   0x12, 1, "0-100" },
    { "preset",     0x14, 0, "5=6500K 6=7500K 8=9300K 11=User1" },
    { "red",        0x16, 1, "red gain" },
    { "green",      0x18, 1, "green gain" },
    { "blue",       0x1A, 1, "blue gain" },
    { "input",      0x60, 0, "1=VGA 17=HDMI" },
    { "language",   0xCC, 0, "OSD language code" },
    { "power",      0xD6, 0, "1=on 2=standby 5=off" },
    { "reset",      0x04, 0, "1=factory defaults" },
};
#define FEATURE_COUNT ((int)(sizeof(features) / sizeof(features[0])))

static BOOL CALLBACK collect_cb(HMONITOR h, HDC hdc, LPRECT rc, LPARAM data)
{
    (void)hdc; (void)rc; (void)data;
    if (hmonitor_count < MAX_PHYS_MONITORS)
        hmonitors[hmonitor_count++] = h;
    return TRUE;
}

static int load_api(void)
{
    HMODULE dxva = LoadLibraryA("dxva2.dll");
    HMODULE user = LoadLibraryA("user32.dll");
    if (!dxva || !user)
        return 0;

    pEnumMonitors = (PFN_EnumMonitors)(void (*)(void))GetProcAddress(user, "EnumDisplayMonitors");
    pGetCount     = (PFN_GetCount)(void (*)(void))GetProcAddress(dxva, "GetNumberOfPhysicalMonitorsFromHMONITOR");
    pGetPhys      = (PFN_GetPhys)(void (*)(void))GetProcAddress(dxva, "GetPhysicalMonitorsFromHMONITOR");
    pDestroy      = (PFN_Destroy)(void (*)(void))GetProcAddress(dxva, "DestroyPhysicalMonitors");
    pGetVcp       = (PFN_GetVcp)(void (*)(void))GetProcAddress(dxva, "GetVCPFeatureAndVCPFeatureReply");
    pSetVcp       = (PFN_SetVcp)(void (*)(void))GetProcAddress(dxva, "SetVCPFeature");
    pCapsLen      = (PFN_CapsLen)(void (*)(void))GetProcAddress(dxva, "GetCapabilitiesStringLength");
    pCapsReply    = (PFN_CapsReply)(void (*)(void))GetProcAddress(dxva, "CapabilitiesRequestAndCapabilitiesReply");

    if (!pEnumMonitors || !pGetCount || !pGetPhys || !pGetVcp || !pSetVcp)
        return 0;

    pEnumMonitors(NULL, NULL, collect_cb, 0);
    return 1;
}

static int get_monitors(PHYS_MON *out, int max)
{
    int found = 0;
    batch_total = 0;
    for (int i = 0; i < hmonitor_count && found < max; i++) {
        DWORD count = 0;
        if (!pGetCount(hmonitors[i], &count) || count == 0)
            continue;
        if (count > (DWORD)(max - found))
            count = (DWORD)(max - found);
        if (!pGetPhys(hmonitors[i], count, out + found))
            continue;
        batch_counts[batch_total] = count;
        batch_offsets[batch_total] = found;
        batch_total++;
        found += (int)count;
    }
    return found;
}

static int release_monitors(PHYS_MON *out, int code)
{
    if (pDestroy) {
        for (int i = 0; i < batch_total; i++)
            pDestroy(batch_counts[i], out + batch_offsets[i]);
    }
    batch_total = 0;
    return code;
}

static int vcp_get(HANDLE m, BYTE code, DWORD *cur, DWORD *max)
{
    DWORD value = 0, limit = 0;
    int ok = 0;

    /* DDC/CI is a slow I2C channel: a single miss is common, so retry. */
    for (int attempt = 0; attempt < 5 && !ok; attempt++) {
        if (attempt > 0)
            Sleep(100);
        ok = pGetVcp(m, code, NULL, &value, &limit);
    }

    if (cur) *cur = ok ? value : 0;
    if (max) *max = ok ? limit : 0;
    return ok;
}

static int resolve_feature(const char *token, BYTE *code)
{
    for (int i = 0; i < FEATURE_COUNT; i++) {
        if (_stricmp(features[i].name, token) == 0) {
            *code = features[i].code;
            return 1;
        }
    }
    char *end = NULL;
    unsigned long v = strtoul(token, &end, 0); /* decimal or 0x hex */
    if (end && *end == '\0' && v <= 255) {
        *code = (BYTE)v;
        return 1;
    }
    return 0;
}

static int parse_value(const char *token, long *value, int *relative)
{
    char *end = NULL;
    *relative = 0;

    if (token[0] == '+' || token[0] == '-') {
        long delta = strtol(token + 1, &end, 0);
        if (end == token + 1 || *end != '\0')
            return 0;
        *relative = 1;
        *value = (token[0] == '-') ? -delta : delta;
        return 1;
    }

    *value = strtol(token, &end, 0);
    return (end != token && *end == '\0');
}

/* Reads, optionally offsets, clamps (continuous codes only), writes, reads back. */
static int write_vcp(HANDLE m, BYTE code, const char *value_token, const char *label, int continuous)
{
    long value;
    int relative;

    if (!parse_value(value_token, &value, &relative)) {
        fprintf(stderr, "not a number: %s\n", value_token);
        return 1;
    }

    DWORD cur = 0, max = 0;
    int readable = vcp_get(m, code, &cur, &max);

    if (relative) {
        if (!readable) {
            fprintf(stderr, "cannot read current value of 0x%02X\n", code);
            return 2;
        }
        value += (long)cur;
    }

    if (continuous && max > 0) {
        if (value < 0) value = 0;
        if (value > (long)max) value = (long)max;
    } else if (value < 0) {
        value = 0;
    }

    if (!pSetVcp(m, code, (DWORD)value)) {
        fprintf(stderr, "set %s failed\n", label);
        return 2;
    }

    Sleep(60); /* let the monitor commit before reading back */

    if (vcp_get(m, code, &cur, &max)) {
        if (continuous)
            printf("%s -> %lu (max %lu)\n", label, (unsigned long)cur, (unsigned long)max);
        else
            printf("%s -> %lu\n", label, (unsigned long)cur);
    } else {
        printf("%s -> %ld\n", label, value);
    }
    return 0;
}

static void usage(void)
{
    printf(
        "usage:\n"
        "  monitor                     show every known feature\n"
        "  monitor features            list feature names and VCP codes\n"
        "  monitor <feature>           read one feature\n"
        "  monitor <feature> <value>   write (0-100, 0x hex or +5/-5)\n"
        "  monitor get <code>          read an arbitrary VCP code\n"
        "  monitor set <code> <value>  write an arbitrary VCP code\n"
        "  monitor caps                dump the capabilities string\n"
        "  monitor list                list physical monitors\n");
}

static void cmd_features(void)
{
    printf("%-12s %-6s %s\n", "feature", "vcp", "values");
    for (int i = 0; i < FEATURE_COUNT; i++)
        printf("%-12s 0x%02X   %s\n", features[i].name, features[i].code, features[i].note);
}

static void cmd_caps(const PHYS_MON *m)
{
    if (!pCapsLen || !pCapsReply) {
        printf("capabilities request unavailable (dxva2.dll entry points missing)\n");
        return;
    }
    DWORD len = 0;
    if (!pCapsLen(m->handle, &len) || len == 0 || len > 8192) {
        printf("capabilities request failed (DDC/CI disabled or blocked)\n");
        return;
    }
    char *buf = (char *)calloc(len + 1, 1);
    if (!buf)
        return;
    if (pCapsReply(m->handle, buf, len))
        printf("%s\n", buf);
    else
        printf("capabilities reply failed\n");
    free(buf);
}

static int lookup_continuous(BYTE code)
{
    for (int i = 0; i < FEATURE_COUNT; i++)
        if (features[i].code == code)
            return features[i].continuous;
    return 0;
}

static int cmd_show(const PHYS_MON *m)
{
    printf("%-12s %-8s %s\n", "feature", "value", "max");
    for (int i = 0; i < FEATURE_COUNT; i++) {
        if (features[i].code == 0x04) /* write-only, nothing to read */
            continue;
        DWORD cur = 0, max = 0;
        if (!vcp_get(m->handle, features[i].code, &cur, &max)) {
            printf("%-12s --\n", features[i].name);
        } else if (features[i].continuous) {
            printf("%-12s %-8lu %lu\n", features[i].name, (unsigned long)cur, (unsigned long)max);
        } else {
            printf("%-12s %-8lu -\n", features[i].name, (unsigned long)cur);
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (!load_api()) {
        fprintf(stderr, "could not load dxva2.dll\n");
        return 1;
    }

    PHYS_MON monitors[MAX_PHYS_MONITORS];
    int count = get_monitors(monitors, MAX_PHYS_MONITORS);
    if (count == 0) {
        fprintf(stderr, "no physical monitors found\n");
        return 1;
    }

    if (argc == 1)
        return release_monitors(monitors, cmd_show(&monitors[0]));

    const char *cmd = argv[1];

    if (!_stricmp(cmd, "help") || !_stricmp(cmd, "-h") || !_stricmp(cmd, "--help")) {
        usage();
        return release_monitors(monitors, 0);
    }
    if (!_stricmp(cmd, "features")) {
        cmd_features();
        return release_monitors(monitors, 0);
    }
    if (!_stricmp(cmd, "list")) {
        for (int i = 0; i < count; i++) {
            char name[DESC_LEN];
            WideCharToMultiByte(CP_UTF8, 0, monitors[i].desc, -1, name, sizeof(name), NULL, NULL);
            printf("%s\n", name);
        }
        return release_monitors(monitors, 0);
    }
    if (!_stricmp(cmd, "caps")) {
        cmd_caps(&monitors[0]);
        return release_monitors(monitors, 0);
    }

    int generic = (!_stricmp(cmd, "get") || !_stricmp(cmd, "set"));
    const char *token = generic ? (argc > 2 ? argv[2] : NULL) : cmd;
    BYTE code;

    if (!token || !resolve_feature(token, &code)) {
        fprintf(stderr, "unknown feature '%s' (try: monitor features)\n", token ? token : "");
        return release_monitors(monitors, 1);
    }

    if (generic && !_stricmp(cmd, "get")) {
        DWORD cur = 0, max = 0;
        if (!vcp_get(monitors[0].handle, code, &cur, &max)) {
            fprintf(stderr, "VCP 0x%02X did not answer\n", code);
            return release_monitors(monitors, 2);
        }
        printf("0x%02X = %lu (max %lu)\n", code, (unsigned long)cur, (unsigned long)max);
        return release_monitors(monitors, 0);
    }

    const char *value_token = generic ? (argc > 3 ? argv[3] : NULL) : (argc > 2 ? argv[2] : NULL);

    if (!value_token) {
        DWORD cur = 0, max = 0;
        if (!vcp_get(monitors[0].handle, code, &cur, &max)) {
            fprintf(stderr, "VCP 0x%02X did not answer. Check DDC/CI in the monitor OSD.\n", code);
            return release_monitors(monitors, 2);
        }
        printf("%s = %lu (max %lu)\n", token, (unsigned long)cur, (unsigned long)max);
        return release_monitors(monitors, 0);
    }

    return release_monitors(monitors,
                            write_vcp(monitors[0].handle, code, value_token, token,
                                      lookup_continuous(code)));
}

/*
 * lightmonitor.c - minimal Win32 GUI for DDC/CI (VESA MCCS) monitor control.
 *
 * Same DDC layer as lightmonitor-cli.c, wrapped in sliders. Build:
 *
 *     scripts\build.bat
 *
 * The monitor must have "DDC/CI" enabled in its own OSD menu.
 */

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objbase.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>

#include "app_version.h"
#include "lightlink.h"

#define MAX_PHYS_MONITORS 16
#define MAX_DISPLAY_MONITORS 16
#define DESC_LEN 128
#define APP_ICON_ID 1

typedef struct {
    HANDLE handle;
    WCHAR  desc[DESC_LEN];
} PHYS_MON;

typedef struct {
    HMONITOR hmon;
    int      index;
    char     name[DESC_LEN];
} MON_INFO;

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

enum {
    ID_BRIGHT = 101,
    ID_CONTRAST,
    ID_RED,
    ID_GREEN,
    ID_BLUE,
    ID_PRESET,
    ID_INPUT,
    ID_REFRESH,
    ID_QUIT,
    ID_STARTUP = 111,
    ID_MONITOR = 112,
    ID_SW_TEMP = 120,
    ID_SW_BRIGHT,
    ID_SW_HUE,
    ID_SW_CONTRAST,
    ID_SW_SAT,
    ID_SW_RESET = 130,
    ID_HEAD_MON = 140,
    ID_HEAD_DRV,
    ID_TRAY_SHOW_MINI = 150,
    ID_STATUS = 201,
    ID_VALUE_BASE = 301,
    TIMER_APPLY = 1,
    TIMER_TRAY_CLICK = 3,
    TIMER_LINK = 6,
    WM_TRAYICON = WM_APP + 1,
    WM_APP_QUIT = WM_APP + 2,
    WM_APP_SHOW = WM_APP + 3
};

typedef struct {
    int         id;
    BYTE        code;
    const char *label;
} SLIDER;

static const SLIDER sliders[] = {
    { ID_BRIGHT,   0x10, "Brightness" },
    { ID_CONTRAST, 0x12, "Contrast"   },
    { ID_RED,      0x16, "Red gain"   },
    { ID_GREEN,    0x18, "Green gain" },
    { ID_BLUE,     0x1A, "Blue gain"  },
};
#define SLIDER_COUNT ((int)(sizeof(sliders) / sizeof(sliders[0])))

static const struct { const char *name; DWORD value; } presets[] = {
    { "6500 K", 5 }, { "7500 K", 6 }, { "9300 K", 8 }, { "User 1", 11 },
};
static const struct { const char *name; DWORD value; } inputs[] = {
    { "HDMI-1", 17 }, { "VGA", 1 },
};

static const char    *kAppKey = "Software\\LightMonitor";
static MON_INFO       g_mon_infos[MAX_DISPLAY_MONITORS];
static int            g_mon_info_count;
static int            g_selected_mon;
static HANDLE         g_monitor;
static int            g_mon_ok;
static PHYS_MON      *g_mon_array;
static DWORD          g_mon_array_count;
static int            g_ddc_ok;
static int            g_caps_known;
static BYTE           g_vcp_supported[256];
static int            g_slider_supported[SLIDER_COUNT];
static int            g_preset_supported;
static int            g_input_supported;
static char           g_monitor_name[DESC_LEN];
static HWND           g_trackbars[SLIDER_COUNT];
static HWND           g_values[SLIDER_COUNT];
static HWND           g_status;
static int            g_dirty[SLIDER_COUNT];
static HWND           g_main;
static NOTIFYICONDATAA g_nid;
static int            g_tray_added;
static int            g_silent; /* --silent startup: no window, no tray until show_window */
static UINT           g_msg_taskbar_created;
static DWORD          g_last_tray_dblclick_tick;
static POINT          g_tray_click_pt;
static HICON          g_icon_big;
static HICON          g_icon_small;

/* ---------------- Windows 11 look (visual only) ------------------------ */

typedef struct {
    COLORREF bg, card, border, text, text2, accent, on_accent;
    COLORREF control, hover, pressed, track, thumb;
} THEME;

static THEME   T;
static int     g_dark;
static int     g_dpi = 96;
static HFONT   g_font, g_font_strong, g_font_small, g_font_icon, g_font_icon_small;
static HBRUSH  g_bg_brush, g_card_brush;
static WNDPROC g_track_proc, g_combo_proc, g_button_proc;

static int startup_is_enabled(void);

static int S(int v) { return MulDiv(v, g_dpi, 96); }

static void load_theme(void)
{
    DWORD light = 1, size = sizeof(light);
    RegGetValueA(HKEY_CURRENT_USER,
                 "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 "AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &light, &size);
    g_dark = (light == 0);

    if (g_dark) {
        THEME d = { RGB(32,32,32), RGB(43,43,43), RGB(58,58,58), RGB(255,255,255),
                    RGB(196,196,196), RGB(96,205,255), RGB(0,0,0), RGB(55,55,55),
                    RGB(62,62,62), RGB(50,50,50), RGB(110,110,110), RGB(69,69,69) };
        T = d;
    } else {
        THEME l = { RGB(243,243,243), RGB(251,251,251), RGB(229,229,229), RGB(26,26,26),
                    RGB(96,96,96), RGB(0,95,184), RGB(255,255,255), RGB(255,255,255),
                    RGB(246,246,246), RGB(240,240,240), RGB(150,150,150), RGB(255,255,255) };
        T = l;
    }

    BYTE pal[32];
    DWORD bytes = sizeof(pal);
    if (RegGetValueA(HKEY_CURRENT_USER,
                     "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
                     "AccentPalette", RRF_RT_REG_BINARY, NULL, pal, &bytes) == ERROR_SUCCESS &&
        bytes == sizeof(pal)) {
        const BYTE *c = pal + (g_dark ? 1 : 4) * 4;
        T.accent = RGB(c[0], c[1], c[2]);
    }

    if (g_bg_brush) DeleteObject(g_bg_brush);
    if (g_card_brush) DeleteObject(g_card_brush);
    g_bg_brush = CreateSolidBrush(T.bg);
    g_card_brush = CreateSolidBrush(T.card);
}

/* Returns 1 if Windows accepted the attribute. */
static int dwm_set(HWND hwnd, DWORD attr, DWORD value)
{
    typedef HRESULT (WINAPI *PFN)(HWND, DWORD, LPCVOID, DWORD);
    static PFN fn;
    if (!fn) {
        HMODULE m = LoadLibraryA("dwmapi.dll");
        if (m)
            fn = (PFN)(void (*)(void))GetProcAddress(m, "DwmSetWindowAttribute");
    }
    return fn && fn(hwnd, attr, &value, sizeof(value)) == 0;
}

static void dark_control(HWND hwnd)
{
    typedef HRESULT (WINAPI *PFN)(HWND, LPCWSTR, LPCWSTR);
    HMODULE m = LoadLibraryA("uxtheme.dll");
    PFN fn = m ? (PFN)(void (*)(void))GetProcAddress(m, "SetWindowTheme") : NULL;
    if (fn)
        fn(hwnd, g_dark ? L"DarkMode_CFD" : L"CFD", NULL);
}

static HFONT make_font_weight(int px, int weight, const char *face)
{
    HFONT f = CreateFontA(-S(px), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          DEFAULT_PITCH, face);
    HDC dc = GetDC(NULL);
    HGDIOBJ old = SelectObject(dc, f);
    char actual[LF_FACESIZE] = "";
    GetTextFaceA(dc, LF_FACESIZE, actual);
    SelectObject(dc, old);
    ReleaseDC(NULL, dc);
    if (lstrcmpiA(actual, face) != 0) { /* Windows 10 */
        DeleteObject(f);
        f = CreateFontA(-S(px), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                        DEFAULT_PITCH, "Segoe UI");
    }
    return f;
}

static HFONT make_font(int px, const char *face)
{
    return make_font_weight(px, FW_NORMAL, face);
}

/* Off-screen surface with direct pixel access, for flicker-free smooth shapes.
   Note: canvas_begin creates a fresh DC+DIB per paint on purpose. Caching
   one CANVAS per window would need an HWND-keyed slot map plus destroy
   cleanup across the subclassed trackbar/combo paints, the WM_DRAWITEM
   owner-draw paints and the tray flyout; that plumbing is invasive
   relative to the paint cost, so round_fill got the cheap win instead
   (pure-interior spans below) and the per-paint allocation stays. */
typedef struct {
    HDC     target, dc;
    HBITMAP bmp;
    HGDIOBJ old;
    DWORD  *px;
    int     w, h;
} CANVAS;

static int canvas_begin(CANVAS *c, HDC target, int w, int h, COLORREF bg)
{
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    if (w <= 0 || h <= 0)
        return 0;
    c->target = target;
    c->w = w;
    c->h = h;
    c->dc = CreateCompatibleDC(target);
    c->bmp = CreateDIBSection(target, &bi, DIB_RGB_COLORS, (void **)&c->px, NULL, 0);
    if (!c->bmp) {
        DeleteDC(c->dc);
        return 0;
    }
    c->old = SelectObject(c->dc, c->bmp);
    DWORD v = (GetRValue(bg) << 16) | (GetGValue(bg) << 8) | GetBValue(bg);
    for (int i = 0; i < w * h; i++)
        c->px[i] = v;
    return 1;
}

static void canvas_end(CANVAS *c, int x, int y)
{
    BitBlt(c->target, x, y, c->w, c->h, c->dc, 0, 0, SRCCOPY);
    SelectObject(c->dc, c->old);
    DeleteObject(c->bmp);
    DeleteDC(c->dc);
}

/* Anti-aliased rounded rectangle (4x4 samples on the corner pixels).
   Pixels outside the four corner squares have cover 16 and blend to
   exactly `col`, so interior spans are stored directly; only corner
   pixels pay for coverage sampling and blending (byte-identical). */
static void round_fill(CANVAS *c, int l, int t, int r, int b, int rad, COLORREF col)
{
    if (r <= l || b <= t)
        return;
    if (rad > (r - l) / 2) rad = (r - l) / 2;
    if (rad > (b - t) / 2) rad = (b - t) / 2;
    if (rad < 0) rad = 0;
    GdiFlush();
    const DWORD colv = ((DWORD)GetRValue(col) << 16) | ((DWORD)GetGValue(col) << 8) |
                       (DWORD)GetBValue(col);
    const int x0 = l < 0 ? 0 : l, x1 = r < c->w ? r : c->w;
    const int y0 = t < 0 ? 0 : t, y1 = b < c->h ? b : c->h;
    const int red = GetRValue(col), green = GetGValue(col), blue = GetBValue(col);
    for (int y = y0; y < y1; y++) {
        DWORD *row = c->px + y * c->w;
        const int corner_row = rad > 0 && (y < t + rad || y >= b - rad);
        if (!corner_row) {
            for (int x = x0; x < x1; x++)
                row[x] = colv;
            continue;
        }
        const int cy = y < t + rad ? t + rad : b - rad;
        /* Left segment = left corner square; right segment starts after
           it, so clamped radii can never blend a pixel twice. */
        int left_end = l + rad;
        if (left_end < x0) left_end = x0;
        if (left_end > x1) left_end = x1;
        int right_start = r - rad;
        if (right_start < left_end) right_start = left_end;
        if (right_start > x1) right_start = x1;
        for (int x = x0; x < left_end; x++) {
            int cover = 0;
            for (int i = 0; i < 4; i++)
                for (int j = 0; j < 4; j++) {
                    double dx = x + (i + 0.5) / 4 - (l + rad), dy = y + (j + 0.5) / 4 - cy;
                    cover += dx * dx + dy * dy <= (double)rad * rad;
                }
            DWORD o = row[x];
            int R = (red * cover + (int)((o >> 16) & 255) * (16 - cover)) / 16;
            int G = (green * cover + (int)((o >> 8) & 255) * (16 - cover)) / 16;
            int B = (blue * cover + (int)(o & 255) * (16 - cover)) / 16;
            row[x] = ((DWORD)R << 16) | ((DWORD)G << 8) | (DWORD)B;
        }
        for (int x = left_end; x < right_start; x++)
            row[x] = colv;
        for (int x = right_start; x < x1; x++) {
            int cover = 0;
            for (int i = 0; i < 4; i++)
                for (int j = 0; j < 4; j++) {
                    double dx = x + (i + 0.5) / 4 - (r - rad), dy = y + (j + 0.5) / 4 - cy;
                    cover += dx * dx + dy * dy <= (double)rad * rad;
                }
            DWORD o = row[x];
            int R = (red * cover + (int)((o >> 16) & 255) * (16 - cover)) / 16;
            int G = (green * cover + (int)((o >> 8) & 255) * (16 - cover)) / 16;
            int B = (blue * cover + (int)(o & 255) * (16 - cover)) / 16;
            row[x] = ((DWORD)R << 16) | ((DWORD)G << 8) | (DWORD)B;
        }
    }
}

static void boxed(CANVAS *c, int l, int t, int r, int b, int rad, COLORREF fill, COLORREF edge)
{
    round_fill(c, l, t, r, b, rad, edge);
    round_fill(c, l + 1, t + 1, r - 1, b - 1, rad - 1, fill);
}

static void canvas_text_font(CANVAS *c, HFONT font, const char *s, RECT rc, UINT fmt,
                             COLORREF color)
{
    HGDIOBJ old = SelectObject(c->dc, font ? font : g_font);
    SetBkMode(c->dc, TRANSPARENT);
    SetTextColor(c->dc, color);
    DrawTextA(c->dc, s, -1, &rc, fmt | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    SelectObject(c->dc, old);
}

static void canvas_text(CANVAS *c, const char *s, RECT rc, UINT fmt, COLORREF color)
{
    canvas_text_font(c, g_font, s, rc, fmt, color);
}

static void canvas_text_w(CANVAS *c, HFONT font, const wchar_t *s, RECT rc, UINT fmt,
                           COLORREF color)
{
    HGDIOBJ old = SelectObject(c->dc, font ? font : g_font);
    SetBkMode(c->dc, TRANSPARENT);
    SetTextColor(c->dc, color);
    DrawTextW(c->dc, s, -1, &rc, fmt | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    SelectObject(c->dc, old);
}

static COLORREF mix_color(COLORREF a, COLORREF b, double t)
{
    int r = (int)(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t + 0.5);
    int g = (int)(GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t + 0.5);
    int bl = (int)(GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t + 0.5);
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (bl < 0) bl = 0; else if (bl > 255) bl = 255;
    return RGB(r, g, bl);
}

static int focus_visible(HWND hwnd)
{
    return GetFocus() == hwnd && !(SendMessageA(hwnd, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
}

static void track_hover(HWND hwnd, UINT msg)
{
    if (msg == WM_MOUSEMOVE && !GetPropA(hwnd, "hot")) {
        TRACKMOUSEEVENT e = { sizeof(e), TME_LEAVE, hwnd, 0 };
        TrackMouseEvent(&e);
        SetPropA(hwnd, "hot", (HANDLE)1);
        InvalidateRect(hwnd, NULL, FALSE);
    } else if (msg == WM_MOUSELEAVE) {
        RemovePropA(hwnd, "hot");
        InvalidateRect(hwnd, NULL, FALSE);
    } else if (msg == WM_NCDESTROY) {
        RemovePropA(hwnd, "hot");
    }
}

static LRESULT CALLBACK track_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_MOUSEWHEEL) {
        if (!IsWindowEnabled(hwnd))
            return 0;
        int wheel = GET_WHEEL_DELTA_WPARAM(wp);
        if (wheel == 0)
            return 0;
        static int accum;
        if (accum != 0 && ((accum > 0) != (wheel > 0)))
            accum = 0;
        accum += wheel;
        int steps = accum / WHEEL_DELTA;
        accum -= steps * WHEEL_DELTA;
        if (steps == 0)
            return 0;
        int line = (int)SendMessageA(hwnd, TBM_GETLINESIZE, 0, 0);
        if (line <= 0)
            line = 1;
        int lo = (int)SendMessageA(hwnd, TBM_GETRANGEMIN, 0, 0);
        int hi = (int)SendMessageA(hwnd, TBM_GETRANGEMAX, 0, 0);
        int pos = (int)SendMessageA(hwnd, TBM_GETPOS, 0, 0);
        int target = pos + steps * line;
        if (target < lo) target = lo;
        if (target > hi) target = hi;
        if (target != pos) {
            SendMessageA(hwnd, TBM_SETPOS, TRUE, (LPARAM)target);
            HWND parent = GetParent(hwnd);
            if (parent)
                SendMessageA(parent, WM_HSCROLL, 0, (LPARAM)hwnd);
        }
        return 0;
    }
    track_hover(hwnd, msg);
    if (msg == WM_ERASEBKGND)
        return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        RECT rc, th, ch;
        CANVAS c;
        InvalidateRect(hwnd, NULL, FALSE); /* always repaint the whole control */
        HDC dc = BeginPaint(hwnd, &ps);
        GetClientRect(hwnd, &rc);
        SendMessageA(hwnd, TBM_GETTHUMBRECT, 0, (LPARAM)&th);
        SendMessageA(hwnd, TBM_GETCHANNELRECT, 0, (LPARAM)&ch);
        if (canvas_begin(&c, dc, rc.right, rc.bottom, T.card)) {
            int on = IsWindowEnabled(hwnd);
            int x = (th.left + th.right) / 2, y = (th.top + th.bottom) / 2;
            COLORREF accent = on ? T.accent : T.track;
            round_fill(&c, ch.left, y - S(2), ch.right, y + S(2), S(2), on ? T.track : T.border);
            round_fill(&c, ch.left, y - S(2), x, y + S(2), S(2), accent);
            int o = S(10);
            int in = GetCapture() == hwnd ? S(4) : (GetPropA(hwnd, "hot") ? S(7) : S(6));
            COLORREF edge = focus_visible(hwnd) ? T.text : (g_dark ? T.border : RGB(204,204,204));
            boxed(&c, x - o, y - o, x + o, y + o, o, T.thumb, edge);
            round_fill(&c, x - in, y - in, x + in, y + in, in, accent);
            canvas_end(&c, 0, 0);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    LRESULT r = CallWindowProcA(g_track_proc, hwnd, msg, wp, lp);
    if (msg == TBM_SETPOS || msg == WM_ENABLE || msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP ||
        msg == WM_KEYDOWN || msg == WM_SETFOCUS || msg == WM_KILLFOCUS)
        InvalidateRect(hwnd, NULL, FALSE);
    return r;
}

static LRESULT CALLBACK combo_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    track_hover(hwnd, msg);
    if (msg == WM_ERASEBKGND)
        return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        RECT rc;
        CANVAS c;
        HDC dc = BeginPaint(hwnd, &ps);
        GetClientRect(hwnd, &rc);
        if (canvas_begin(&c, dc, rc.right, rc.bottom, T.card)) {
            char text[64] = "";
            int sel = (int)SendMessageA(hwnd, CB_GETCURSEL, 0, 0);
            if (sel >= 0)
                SendMessageA(hwnd, CB_GETLBTEXT, sel, (LPARAM)text);
            boxed(&c, 0, 0, rc.right, rc.bottom, S(5),
                  GetPropA(hwnd, "hot") ? T.hover : T.control,
                  focus_visible(hwnd) ? T.accent : T.border);
            RECT tr = { S(11), 0, rc.right - S(30), rc.bottom };
            canvas_text(&c, text, tr, DT_LEFT | DT_END_ELLIPSIS, T.text);
            HPEN pen = CreatePen(PS_SOLID, S(1), T.text2);
            HGDIOBJ old = SelectObject(c.dc, pen);
            int x = rc.right - S(16), y = rc.bottom / 2 - S(2);
            MoveToEx(c.dc, x - S(4), y, NULL);
            LineTo(c.dc, x, y + S(4));
            LineTo(c.dc, x + S(5), y - S(1));
            SelectObject(c.dc, old);
            DeleteObject(pen);
            canvas_end(&c, 0, 0);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    LRESULT r = CallWindowProcA(g_combo_proc, hwnd, msg, wp, lp);
    if (msg == CB_SETCURSEL || msg == WM_KEYDOWN || msg == WM_MOUSEWHEEL ||
        msg == WM_COMMAND || msg == WM_SETFOCUS || msg == WM_KILLFOCUS)
        InvalidateRect(hwnd, NULL, FALSE);
    return r;
}

static LRESULT CALLBACK button_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    track_hover(hwnd, msg);
    if (msg == WM_ERASEBKGND)
        return 1;
    return CallWindowProcA(g_button_proc, hwnd, msg, wp, lp);
}

static WNDPROC subclass(HWND hwnd, WNDPROC proc)
{
    return (WNDPROC)SetWindowLongPtrA(hwnd, GWLP_WNDPROC, (LONG_PTR)proc);
}

static void apply_window_theme(HWND hwnd)
{
    dwm_set(hwnd, 20, (DWORD)g_dark); /* dark title bar */
    dwm_set(hwnd, 35, T.bg);          /* caption color  */
    dwm_set(hwnd, 36, T.text);        /* caption text   */
}

/* Messages shared by the main window. */
static int ui_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT *result)
{
    *result = 1;
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        RECT rc;
        CANVAS c;
        HDC dc = BeginPaint(hwnd, &ps);
        GetClientRect(hwnd, &rc);
        if (canvas_begin(&c, dc, rc.right, rc.bottom, T.bg)) {
            boxed(&c, S(12), S(8), rc.right - S(12), S(378), S(8), T.card, T.border);
            boxed(&c, S(12), S(386), rc.right - S(12), S(646), S(8), T.card, T.border);
            boxed(&c, S(12), S(654), rc.right - S(12), S(730), S(8), T.card, T.border);
            canvas_end(&c, 0, 0);
        }
        EndPaint(hwnd, &ps);
        *result = 0;
        return 1;
    }

    case WM_CTLCOLORSTATIC: {
        HWND ctl = (HWND)lp;
        int status = GetDlgCtrlID(ctl) == ID_STATUS ||
                     GetDlgCtrlID(ctl) == ID_HEAD_MON ||
                     GetDlgCtrlID(ctl) == ID_HEAD_DRV;
        SetTextColor((HDC)wp, (status || !IsWindowEnabled(ctl)) ? T.text2 : T.text);
        SetBkColor((HDC)wp, T.card);
        *result = (LRESULT)g_card_brush;
        return 1;
    }

    case WM_CTLCOLORLISTBOX:
        SetBkColor((HDC)wp, T.card);
        SetTextColor((HDC)wp, T.text);
        *result = (LRESULT)g_card_brush;
        return 1;

    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT *d = (const DRAWITEMSTRUCT *)lp;
        int w = d->rcItem.right - d->rcItem.left, h = d->rcItem.bottom - d->rcItem.top;
        char text[64] = "";
        CANVAS c;
        RECT r = { 0, 0, w, h };
        if (d->CtlType == ODT_BUTTON && d->CtlID == ID_STARTUP) {
            GetWindowTextA(d->hwndItem, text, sizeof(text));
            int checked = startup_is_enabled();
            int box = S(18);
            int bx = S(2), by = (h - box) / 2;
            if (canvas_begin(&c, d->hDC, w, h, T.card)) {
                COLORREF fill = checked ? T.accent
                               : (GetPropA(d->hwndItem, "hot") ? T.hover : T.control);
                COLORREF edge = (checked || focus_visible(d->hwndItem)) ? T.accent : T.border;
                boxed(&c, bx, by, bx + box, by + box, S(4), fill, edge);
                RECT tr = { bx + box + S(10), 0, w, h };
                canvas_text(&c, text, tr, DT_LEFT, T.text);
                canvas_end(&c, d->rcItem.left, d->rcItem.top);
            }
            if (checked) {
                int ox = d->rcItem.left + bx, oy = d->rcItem.top + by;
                HPEN pen = CreatePen(PS_SOLID, S(2), T.on_accent);
                HGDIOBJ old = SelectObject(d->hDC, pen);
                MoveToEx(d->hDC, ox + S(4), oy + S(9), NULL);
                LineTo(d->hDC, ox + S(8), oy + S(13));
                LineTo(d->hDC, ox + S(14), oy + S(5));
                SelectObject(d->hDC, old);
                DeleteObject(pen);
            }
        } else if (d->CtlType == ODT_BUTTON) {
            int down = d->itemState & ODS_SELECTED;
            GetWindowTextA(d->hwndItem, text, sizeof(text));
            if (canvas_begin(&c, d->hDC, w, h, T.card)) {
                boxed(&c, 0, 0, w, h, S(5),
                      down ? T.pressed : (GetPropA(d->hwndItem, "hot") ? T.hover : T.control),
                      focus_visible(d->hwndItem) ? T.accent : T.border);
                canvas_text(&c, text, r, DT_CENTER, down ? T.text2 : T.text);
                canvas_end(&c, d->rcItem.left, d->rcItem.top);
            }
        } else if (d->CtlType == ODT_COMBOBOX) {
            if (d->itemState & ODS_COMBOBOXEDIT) {
                InvalidateRect(d->hwndItem, NULL, FALSE);
                return 1;
            }
            if ((int)d->itemID >= 0)
                SendMessageA(d->hwndItem, CB_GETLBTEXT, d->itemID, (LPARAM)text);
            if (canvas_begin(&c, d->hDC, w, h, T.card)) {
                if (d->itemState & ODS_SELECTED) {
                    round_fill(&c, S(3), S(1), w - S(3), h - S(1), S(4), T.pressed);
                    round_fill(&c, S(3), h / 4, S(6), h - h / 4, S(1), T.accent);
                }
                r.left = S(12);
                canvas_text(&c, text, r, DT_LEFT, T.text);
                canvas_end(&c, d->rcItem.left, d->rcItem.top);
            }
        }
        return 1;
    }

    case WM_SETTINGCHANGE:
        load_theme();
        apply_window_theme(g_main);
        dark_control(GetDlgItem(g_main, ID_MONITOR));
        dark_control(GetDlgItem(g_main, ID_PRESET));
        dark_control(GetDlgItem(g_main, ID_INPUT));
        RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        *result = 0;
        return 1;
    }
    return 0;
}

static void caps_reset(void)
{
    g_caps_known = 0;
    memset(g_vcp_supported, 0, sizeof(g_vcp_supported));
    for (int i = 0; i < SLIDER_COUNT; i++)
        g_slider_supported[i] = 1;
    g_preset_supported = 1;
    g_input_supported = 1;
}

/* Parses the vcp(...) list from an MCCS capabilities string. Malformed or
   missing lists leave capabilities unknown, in which case all controls stay
   enabled and DDC/CI failures are reported per control. */
static void caps_parse(const char *s)
{
    if (!s)
        return;
    for (const char *p = s; *p; p++) {
        if ((p[0] == 'v' || p[0] == 'V') &&
            (p[1] == 'c' || p[1] == 'C') &&
            (p[2] == 'p' || p[2] == 'P') && p[3] == '(') {
            const char *q = p + 4;
            int depth = 1, any = 0;
            while (*q && depth > 0) {
                while (*q == ' ' || *q == '\t' || *q == ',' || *q == '\r' || *q == '\n')
                    q++;
                if (*q == '(') {
                    depth++;
                    q++;
                    continue;
                }
                if (*q == ')') {
                    depth--;
                    q++;
                    continue;
                }
                if (!*q)
                    break;
                if (depth == 1 && isxdigit((unsigned char)*q)) {
                    char *end = NULL;
                    unsigned long v = strtoul(q, &end, 16);
                    if (end > q) {
                        if (v <= 255) {
                            g_vcp_supported[v] = 1;
                            any = 1;
                        }
                        q = end;
                        continue;
                    }
                }
                while (*q && *q != ' ' && *q != '\t' && *q != ',' && *q != '(' &&
                       *q != ')' && *q != '\r' && *q != '\n')
                    q++;
            }
            if (depth == 0 && any) {
                g_caps_known = 1;
                for (int i = 0; i < SLIDER_COUNT; i++)
                    g_slider_supported[i] = g_vcp_supported[sliders[i].code] ? 1 : 0;
                g_preset_supported = g_vcp_supported[0x14] ? 1 : 0;
                g_input_supported = g_vcp_supported[0x60] ? 1 : 0;
            }
            return;
        }
    }
}

static void query_capabilities(void)
{
    caps_reset();
    if (!g_mon_ok || !pCapsLen || !pCapsReply)
        return;
    DWORD len = 0;
    if (!pCapsLen(g_monitor, &len) || len == 0 || len > 8192)
        return;
    char *buf = (char *)calloc(len + 1, 1);
    if (!buf)
        return;
    if (pCapsReply(g_monitor, buf, len)) {
        buf[len] = '\0';
        caps_parse(buf);
    }
    free(buf);
}

static void release_monitor_handle(void)
{
    if (g_mon_array) {
        if (pDestroy && g_mon_array_count > 0)
            pDestroy(g_mon_array_count, g_mon_array);
        free(g_mon_array);
    }
    g_mon_array = NULL;
    g_mon_array_count = 0;
    g_monitor = NULL;
    g_mon_ok = 0;
    g_ddc_ok = 0;
    caps_reset();
}

static int open_monitor(int idx)
{
    release_monitor_handle();
    if (idx < 0 || idx >= g_mon_info_count)
        return 0;
    lstrcpynA(g_monitor_name, g_mon_infos[idx].name, sizeof(g_monitor_name));

    HMONITOR h = g_mon_infos[idx].hmon;
    DWORD count = 0;
    if (!pGetCount(h, &count) || count == 0)
        return 0;
    if (count > MAX_PHYS_MONITORS)
        count = MAX_PHYS_MONITORS;
    PHYS_MON *arr = (PHYS_MON *)calloc(count, sizeof(PHYS_MON));
    if (!arr)
        return 0;
    if (!pGetPhys(h, count, arr)) {
        free(arr);
        return 0;
    }

    int local = g_mon_infos[idx].index;
    if (local < 0 || local >= (int)count)
        local = 0;
    g_mon_array = arr;
    g_mon_array_count = count;
    g_monitor = arr[local].handle; /* may be 0 on some drivers and still work */
    g_mon_ok = 1;
    query_capabilities();
    return 1;
}

static BOOL CALLBACK collect_monitor(HMONITOR h, HDC hdc, LPRECT rc, LPARAM data)
{
    (void)hdc; (void)rc; (void)data;
    if (g_mon_info_count >= MAX_DISPLAY_MONITORS)
        return FALSE;

    DWORD count = 0;
    if (!pGetCount(h, &count) || count == 0)
        return TRUE;
    if (count > MAX_PHYS_MONITORS)
        count = MAX_PHYS_MONITORS;

    PHYS_MON *arr = (PHYS_MON *)calloc(count, sizeof(PHYS_MON));
    if (!arr)
        return TRUE;
    if (pGetPhys(h, count, arr)) {
        for (DWORD i = 0; i < count && g_mon_info_count < MAX_DISPLAY_MONITORS; i++) {
            MON_INFO *info = &g_mon_infos[g_mon_info_count];
            info->hmon = h;
            info->index = (int)i;
            if (!WideCharToMultiByte(CP_UTF8, 0, arr[i].desc, -1,
                                     info->name, sizeof(info->name), NULL, NULL) ||
                !info->name[0])
                wsprintfA(info->name, "Monitor %d", g_mon_info_count + 1);
            g_mon_info_count++;
        }
    }
    if (pDestroy)
        pDestroy(count, arr);
    free(arr);
    return TRUE;
}

static int enumerate_monitors(void)
{
    g_mon_info_count = 0;
    if (pEnumMonitors)
        pEnumMonitors(NULL, NULL, collect_monitor, 0);
    return g_mon_info_count;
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

    return pEnumMonitors && pGetCount && pGetPhys && pGetVcp && pSetVcp;
}

static void load_saved_monitor(int *index)
{
    *index = 0;
    char buf[DESC_LEN];
    DWORD size = sizeof(buf);
    if (RegGetValueA(HKEY_CURRENT_USER, kAppKey, "Monitor",
                     RRF_RT_REG_SZ, NULL, buf, &size) != ERROR_SUCCESS)
        return;
    buf[sizeof(buf) - 1] = '\0';
    for (int i = 0; i < g_mon_info_count; i++) {
        if (lstrcmpiA(g_mon_infos[i].name, buf) == 0) {
            *index = i;
            return;
        }
    }
}

static void save_selected_monitor(void)
{
    if (g_selected_mon < 0 || g_selected_mon >= g_mon_info_count)
        return;
    HKEY key = NULL;
    if (RegCreateKeyExA(HKEY_CURRENT_USER, kAppKey, 0, NULL, 0, KEY_SET_VALUE, NULL,
                        &key, NULL) != ERROR_SUCCESS)
        return;
    const char *name = g_mon_infos[g_selected_mon].name;
    RegSetValueExA(key, "Monitor", 0, REG_SZ, (const BYTE *)name,
                   (DWORD)(lstrlenA(name) + 1));
    RegCloseKey(key);
}

static int vcp_get(BYTE code, DWORD *cur, DWORD *max)
{
    if (!g_mon_ok) {
        if (cur) *cur = 0;
        if (max) *max = 0;
        return 0;
    }

    DWORD value = 0, limit = 0;
    int ok = 0;

    for (int attempt = 0; attempt < 5 && !ok; attempt++) {
        if (attempt > 0)
            Sleep(80);
        ok = pGetVcp(g_monitor, code, NULL, &value, &limit);
    }

    if (cur) *cur = ok ? value : 0;
    if (max) *max = ok ? limit : 0;
    return ok;
}

static int vcp_set(BYTE code, DWORD value)
{
    if (!g_mon_ok)
        return 0;
    return pSetVcp(g_monitor, code, value) ? 1 : 0;
}

static void set_status(const char *text)
{
    if (g_status)
        SetWindowTextA(g_status, text);
}

/* ---------------- Software color (driver-like, no DDC) ---------------- */

enum { SW_TEMP, SW_BRIGHT, SW_HUE, SW_CONTRAST, SW_SAT, SW_COUNT };

typedef struct {
    int         id;
    const char *label;
    int         min, max, def, initial, step;
} SW_SLIDER;

static const SW_SLIDER sw_sliders[SW_COUNT] = {
    { ID_SW_TEMP,     "Color temperature", 4000, 10000, 6500, 6500, 50 },
    { ID_SW_BRIGHT,   "Brightness",         -100,   100,    0,  -20,  1 },
    { ID_SW_HUE,      "Hue",                 -30,    30,    0,    0,  1 },
    { ID_SW_CONTRAST, "Contrast",              0,   200,  100,   80,  1 },
    { ID_SW_SAT,      "Saturation",            0,   200,  100,   70,  1 },
};

static const char *kSwValueNames[SW_COUNT] = {
    "ColorTemp", "Brightness", "Hue", "Contrast", "Saturation",
};

typedef struct { float transform[5][5]; } MAG_EFFECT;
typedef BOOL (WINAPI *PFN_MagInit)(void);
typedef BOOL (WINAPI *PFN_MagUninit)(void);
typedef BOOL (WINAPI *PFN_MagSetFull)(const void *);
typedef BOOL (WINAPI *PFN_MagGetFull)(void *);

static PFN_MagInit   pMagInit;
static PFN_MagUninit pMagUninit;
static PFN_MagSetFull pMagSetFull;
static PFN_MagGetFull pMagGetFull;
static MAG_EFFECT    g_mag_base;
static int           g_mag_ok;
static int           g_sw_vals[SW_COUNT];
static HWND          g_sw_trackbars[SW_COUNT];
static HWND          g_sw_values[SW_COUNT];
static int           g_sw_dirty[SW_COUNT];

static void mat_identity(MAG_EFFECT *m)
{
    memset(m, 0, sizeof(*m));
    for (int i = 0; i < 5; i++)
        m->transform[i][i] = 1.0f;
}

static void mat_mul(const MAG_EFFECT *a, const MAG_EFFECT *b, MAG_EFFECT *out)
{
    MAG_EFFECT r;
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 5; j++) {
            float sum = 0.0f;
            for (int k = 0; k < 5; k++)
                sum += a->transform[i][k] * b->transform[k][j];
            r.transform[i][j] = sum;
        }
    *out = r;
}

static void kelvin_rgb(double k, double *r, double *g, double *b)
{
    double t = k / 100.0;
    if (t <= 66.0) {
        *r = 255.0;
        *g = 99.4708025861 * log(t) - 161.1195681661;
        *b = t <= 19.0 ? 0.0
                       : 138.5177312231 * log(t - 10.0) - 305.0447927307;
    } else {
        *r = 329.698727446 * pow(t - 60.0, -0.1332047592);
        *g = 288.1221695283 * pow(t - 60.0, -0.0755148492);
        *b = 255.0;
    }
    if (*r < 0.0) *r = 0.0;
    if (*g < 0.0) *g = 0.0;
    if (*b < 0.0) *b = 0.0;
    if (*r > 255.0) *r = 255.0;
    if (*g > 255.0) *g = 255.0;
    if (*b > 255.0) *b = 255.0;
}

static void build_temperature(int kelvin, MAG_EFFECT *m)
{
    double tr, tg, tb, nr, ng, nb, max;
    mat_identity(m);
    kelvin_rgb((double)kelvin, &tr, &tg, &tb);
    kelvin_rgb(6500.0, &nr, &ng, &nb);
    tr /= nr;
    tg /= ng;
    tb /= nb;
    max = tr > tg ? tr : tg;
    if (tb > max)
        max = tb;
    if (max > 0.0) {
        tr /= max;
        tg /= max;
        tb /= max;
    }
    m->transform[0][0] = (float)tr;
    m->transform[1][1] = (float)tg;
    m->transform[2][2] = (float)tb;
}

static void build_saturation(double s, MAG_EFFECT *m)
{
    const double lr = 0.2126, lg = 0.7152, lb = 0.0722;
    mat_identity(m);
    m->transform[0][0] = (float)(lr + s * (1.0 - lr));
    m->transform[1][0] = (float)(lg - s * lg);
    m->transform[2][0] = (float)(lb - s * lb);
    m->transform[0][1] = (float)(lr - s * lr);
    m->transform[1][1] = (float)(lg + s * (1.0 - lg));
    m->transform[2][1] = (float)(lb - s * lb);
    m->transform[0][2] = (float)(lr - s * lr);
    m->transform[1][2] = (float)(lg - s * lg);
    m->transform[2][2] = (float)(lb + s * (1.0 - lb));
}

static void build_hue(double degrees, MAG_EFFECT *m)
{
    double a = degrees * 3.14159265358979323846 / 180.0;
    double c = cos(a), s = sin(a);
    mat_identity(m);
    m->transform[0][0] = (float)(0.213 + 0.787 * c - 0.213 * s);
    m->transform[1][0] = (float)(0.213 - 0.213 * c + 0.143 * s);
    m->transform[2][0] = (float)(0.213 - 0.213 * c - 0.787 * s);
    m->transform[0][1] = (float)(0.715 - 0.715 * c - 0.715 * s);
    m->transform[1][1] = (float)(0.715 + 0.285 * c + 0.140 * s);
    m->transform[2][1] = (float)(0.715 - 0.715 * c + 0.715 * s);
    m->transform[0][2] = (float)(0.072 - 0.072 * c + 0.928 * s);
    m->transform[1][2] = (float)(0.072 - 0.072 * c - 0.283 * s);
    m->transform[2][2] = (float)(0.072 + 0.928 * c + 0.072 * s);
}

static void build_software_matrix(MAG_EFFECT *out)
{
    MAG_EFFECT step, total;
    double contrast = g_sw_vals[SW_CONTRAST] / 100.0;
    double bright = g_sw_vals[SW_BRIGHT] / 100.0 * 0.25;
    double sat = g_sw_vals[SW_SAT] / 100.0;

    mat_identity(&total);
    build_temperature(g_sw_vals[SW_TEMP], &step);
    mat_mul(&total, &step, &total);

    mat_identity(&step);
    step.transform[0][0] = step.transform[1][1] = step.transform[2][2] = (float)contrast;
    step.transform[4][0] = step.transform[4][1] = step.transform[4][2] =
        (float)(0.5 * (1.0 - contrast) + bright);
    mat_mul(&total, &step, &total);

    build_hue((double)g_sw_vals[SW_HUE], &step);
    mat_mul(&total, &step, &total);

    build_saturation(sat, &step);
    mat_mul(&total, &step, &total);
    *out = total;
}

static int clamp_int(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Reads the saved software values from an already-open key (the resident
   helper keeps one handle and reloads only on a registry change); a NULL
   key falls back to the one-shot RegGetValueA path used at startup. */
static void load_sw_values_from_key(HKEY key)
{
    for (int i = 0; i < SW_COUNT; i++) {
        DWORD v = 0, size = sizeof(v), type = 0;
        int val = sw_sliders[i].initial;
        if (key) {
            if (RegQueryValueExA(key, kSwValueNames[i], NULL, &type,
                                 (BYTE *)&v, &size) == ERROR_SUCCESS && type == REG_DWORD)
                val = (int)v;
        } else if (RegGetValueA(HKEY_CURRENT_USER, kAppKey, kSwValueNames[i],
                                RRF_RT_REG_DWORD, NULL, &v, &size) == ERROR_SUCCESS)
            val = (int)v;
        g_sw_vals[i] = clamp_int(val, sw_sliders[i].min, sw_sliders[i].max);
    }
}

static void load_sw_values(void)
{
    load_sw_values_from_key(NULL);
}

static void save_sw_value(int index)
{
    HKEY key = NULL;
    DWORD v = (DWORD)g_sw_vals[index];
    if (RegCreateKeyExA(HKEY_CURRENT_USER, kAppKey, 0, NULL, 0, KEY_SET_VALUE, NULL,
                        &key, NULL) != ERROR_SUCCESS)
        return;
    RegSetValueExA(key, kSwValueNames[index], 0, REG_DWORD, (const BYTE *)&v, sizeof(v));
    RegCloseKey(key);
}

static void update_sw_value_label(int index, int value)
{
    char buf[16];
    if (index == SW_TEMP)
        wsprintfA(buf, "%d K", value);
    else
        wsprintfA(buf, "%d", value);
    SetWindowTextA(g_sw_values[index], buf);
}

/* Magnification API color matrix: affects the entire desktop (not per
   monitor) and is not HDR-aware. SetDeviceGammaRamp is intentionally not used.
   A resident helper process (--service) owns the effect so closing the UI
   does not restore the color. */
static int sw_values_are_default(void)
{
    for (int i = 0; i < SW_COUNT; i++)
        if (g_sw_vals[i] != sw_sliders[i].def)
            return 0;
    return 1;
}

static int init_magnification(void)
{
    HMODULE mag = LoadLibraryA("magnification.dll");
    if (!mag)
        return 0;
    pMagInit = (PFN_MagInit)(void (*)(void))GetProcAddress(mag, "MagInitialize");
    pMagUninit = (PFN_MagUninit)(void (*)(void))GetProcAddress(mag, "MagUninitialize");
    pMagSetFull = (PFN_MagSetFull)(void (*)(void))GetProcAddress(mag, "MagSetFullscreenColorEffect");
    pMagGetFull = (PFN_MagGetFull)(void (*)(void))GetProcAddress(mag, "MagGetFullscreenColorEffect");
    if (!pMagInit || !pMagUninit || !pMagSetFull)
        return 0;
    if (!pMagInit())
        return 0;
    mat_identity(&g_mag_base);
    if (pMagGetFull) {
        MAG_EFFECT current;
        if (pMagGetFull(&current))
            g_mag_base = current;
    }
    return 1;
}

static void shutdown_magnification(void)
{
    if (pMagSetFull)
        pMagSetFull(&g_mag_base);
    if (pMagUninit)
        pMagUninit();
    pMagInit = NULL;
    pMagUninit = NULL;
    pMagSetFull = NULL;
    pMagGetFull = NULL;
}

#define COLOR_SERVICE_MUTEX "Local\\LightMonitor.ColorService"
#define UI_INSTANCE_MUTEX   "Local\\LightMonitor.UI"

static int service_is_running(void)
{
    HANDLE mutex = OpenMutexA(SYNCHRONIZE, FALSE, COLOR_SERVICE_MUTEX);
    if (!mutex)
        return 0;
    CloseHandle(mutex);
    return 1;
}

static int service_ensure_running(void)
{
    if (service_is_running())
        return 1;
    char exe[MAX_PATH], cmd[MAX_PATH + 32];
    if (!GetModuleFileNameA(NULL, exe, sizeof(exe)))
        return 0;
    wsprintfA(cmd, "\"%s\" --service", exe);
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    memset(&pi, 0, sizeof(pi));
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi))
        return service_is_running();
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    for (int i = 0; i < 20 && !service_is_running(); i++)
        Sleep(10);
    return 1;
}

static int run_color_service(void)
{
    HANDLE mutex = CreateMutexA(NULL, TRUE, COLOR_SERVICE_MUTEX);
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex)
            CloseHandle(mutex);
        return 0;
    }
    if (!init_magnification()) {
        CloseHandle(mutex);
        return 0;
    }
    /* Keep the app key open once and block on RegNotifyChangeKeyValue
       instead of polling RegGetValueA every 100 ms. The notification is
       armed BEFORE reloading the values, so a change landing between the
       reload and the wait is not missed; the manual-reset event lives
       for the whole loop because the system keeps a reference to it
       while the notification is pending. If the key or the notification
       cannot be armed, fall back to the old 100 ms poll rather than
       never reloading. */
    HKEY key = NULL;
    HANDLE changed_event = NULL;
    if (RegCreateKeyExA(HKEY_CURRENT_USER, kAppKey, 0, NULL, 0,
                        KEY_QUERY_VALUE | KEY_NOTIFY, NULL, &key, NULL) == ERROR_SUCCESS) {
        changed_event = CreateEventA(NULL, TRUE, FALSE, NULL);
        if (!changed_event) {
            RegCloseKey(key);
            key = NULL;
        }
    }
    int applied = 0, apply_failed = 0, last[SW_COUNT] = { 0 };
    for (;;) {
        int watching = 0;
        if (key && changed_event) {
            ResetEvent(changed_event);
            watching = RegNotifyChangeKeyValue(
                           key, FALSE,
                           REG_NOTIFY_CHANGE_NAME | REG_NOTIFY_CHANGE_LAST_SET,
                           changed_event, TRUE) == ERROR_SUCCESS;
        }
        load_sw_values_from_key(key);
        int changed = !applied;
        for (int i = 0; i < SW_COUNT; i++)
            if (g_sw_vals[i] != last[i])
                changed = 1;
        if (changed) {
            if (sw_values_are_default()) {
                if (pMagSetFull)
                    pMagSetFull(&g_mag_base);
                break;
            }
            MAG_EFFECT color, total;
            build_software_matrix(&color);
            mat_mul(&g_mag_base, &color, &total);
            if (pMagSetFull(&total)) {
                for (int i = 0; i < SW_COUNT; i++)
                    last[i] = g_sw_vals[i];
                applied = 1;
                apply_failed = 0;
            } else {
                /* Retry shortly instead of blocking until the next
                   registry change, as the old polling loop did. */
                apply_failed = 1;
            }
        }
        if (watching)
            WaitForSingleObject(changed_event, apply_failed ? 100 : INFINITE);
        else
            Sleep(100); /* notify unavailable: legacy polling fallback */
    }
    if (key)
        RegCloseKey(key);
    if (changed_event)
        CloseHandle(changed_event);
    shutdown_magnification();
    CloseHandle(mutex);
    return 0;
}

static int init_software_color(void)
{
    HMODULE mag = LoadLibraryA("magnification.dll");
    if (!mag)
        return 0;
    FreeLibrary(mag);
    g_mag_ok = 1;
    if (!sw_values_are_default())
        service_ensure_running();
    return 1;
}

static int apply_software_color(int changed_index)
{
    if (!g_mag_ok)
        return 0;
    if (changed_index >= 0 && changed_index < SW_COUNT)
        save_sw_value(changed_index);
    if (!sw_values_are_default())
        service_ensure_running();
    if (changed_index >= 0 && changed_index < SW_COUNT) {
        char value[16], msg[96];
        if (changed_index == SW_TEMP)
            wsprintfA(value, "%d K", g_sw_vals[changed_index]);
        else
            wsprintfA(value, "%d", g_sw_vals[changed_index]);
        wsprintfA(msg, "%s (software) = %s", sw_sliders[changed_index].label, value);
        set_status(msg);
    }
    return 1;
}

static const char *kRunKey = "Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const char *kRunValue = "LightMonitor";

/* The hidden color helper always starts at sign-in so saved software color
   stays applied. The tray UI is added only when "Start on startup" is checked. */
static int startup_command(char *buf, int cch, int include_tray)
{
    char exe[MAX_PATH];
    if (!GetModuleFileNameA(NULL, exe, sizeof(exe)))
        return 0;
    wsprintfA(buf, include_tray ? "\"%s\" --service --minimized" : "\"%s\" --service", exe);
    (void)cch;
    return 1;
}

static int startup_is_enabled(void)
{
    HKEY key = NULL;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &key) != ERROR_SUCCESS)
        return 0;
    char buf[1024];
    DWORD size = sizeof(buf), type = 0;
    int enabled = 0;
    if (RegQueryValueExA(key, kRunValue, NULL, &type, (BYTE *)buf, &size) == ERROR_SUCCESS &&
        type == REG_SZ) {
        if (size >= sizeof(buf))
            buf[sizeof(buf) - 1] = '\0';
        else
            buf[size] = '\0';
        char expected[MAX_PATH + 48];
        if (startup_command(expected, sizeof(expected), 1))
            enabled = lstrcmpiA(buf, expected) == 0;
    }
    RegCloseKey(key);
    return enabled;
}

static int startup_tray_flag(int *present)
{
    DWORD value = 0, size = sizeof(value);
    *present = 0;
    if (RegGetValueA(HKEY_CURRENT_USER, kAppKey, "StartupTray", RRF_RT_REG_DWORD, NULL,
                     &value, &size) == ERROR_SUCCESS) {
        *present = 1;
        return value != 0;
    }
    return 0;
}

static void startup_set_tray_flag(int enable)
{
    HKEY key = NULL;
    if (RegCreateKeyExA(HKEY_CURRENT_USER, kAppKey, 0, NULL, 0, KEY_SET_VALUE, NULL,
                        &key, NULL) != ERROR_SUCCESS)
        return;
    DWORD value = enable ? 1 : 0;
    RegSetValueExA(key, "StartupTray", 0, REG_DWORD, (const BYTE *)&value, sizeof(value));
    RegCloseKey(key);
}

static int startup_set_enabled(int enable)
{
    HKEY key = NULL;
    if (RegCreateKeyExA(HKEY_CURRENT_USER, kRunKey, 0, NULL, 0, KEY_SET_VALUE, NULL,
                        &key, NULL) != ERROR_SUCCESS)
        return 0;
    char cmd[MAX_PATH + 48];
    if (!startup_command(cmd, sizeof(cmd), enable)) {
        RegCloseKey(key);
        return 0;
    }
    LONG rc = RegSetValueExA(key, kRunValue, 0, REG_SZ, (const BYTE *)cmd,
                             (DWORD)(lstrlenA(cmd) + 1));
    if (rc == ERROR_SUCCESS) {
        RegDeleteValueA(key, "MonitorControl");
        startup_set_tray_flag(enable);
    }
    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}

/* Keeps the Run entry aligned with the current exe. The helper is always
   registered; the tray flag is preserved from the existing entry. Legacy
   entries (no StartupTray flag) existed only when the checkbox was checked. */
static void startup_refresh_existing(void)
{
    HKEY key = NULL;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &key) != ERROR_SUCCESS)
        return;
    char buf[1024];
    DWORD size = sizeof(buf), type = 0;
    int exists = RegQueryValueExA(key, kRunValue, NULL, &type, (BYTE *)buf, &size) == ERROR_SUCCESS &&
                 type == REG_SZ;
    RegCloseKey(key);
    if (exists) {
        if (size >= sizeof(buf))
            buf[sizeof(buf) - 1] = '\0';
        else
            buf[size] = '\0';
    }
    int has_flag = 0;
    int include_tray = startup_tray_flag(&has_flag);
    if (!has_flag)
        include_tray = exists;
    char expected[MAX_PATH + 48];
    if (startup_command(expected, sizeof(expected), include_tray) &&
        (!has_flag || !exists || lstrcmpiA(buf, expected) != 0))
        startup_set_enabled(include_tray);
}

/* Pulls every slider and combo from the monitor. */
static void update_gain_state(HWND hwnd);

static int any_unsupported(void)
{
    if (!g_caps_known)
        return 0;
    for (int i = 0; i < SLIDER_COUNT; i++)
        if (!g_slider_supported[i])
            return 1;
    return !g_preset_supported || !g_input_supported;
}

static void refresh_all(HWND hwnd)
{
    int tested = 0, failures = 0;
    HWND preset_combo = GetDlgItem(hwnd, ID_PRESET);
    HWND input_combo = GetDlgItem(hwnd, ID_INPUT);

    if (!g_mon_ok) {
        for (int i = 0; i < SLIDER_COUNT; i++) {
            SendMessageA(g_trackbars[i], TBM_SETPOS, TRUE, 0);
            SetWindowTextA(g_values[i], "--");
        }
        SendMessageA(preset_combo, CB_SETCURSEL, (WPARAM)-1, 0);
        SendMessageA(input_combo, CB_SETCURSEL, (WPARAM)-1, 0);
        g_ddc_ok = 0;
        update_gain_state(hwnd);
        set_status("Monitor could not be opened - select another monitor");
        return;
    }

    for (int i = 0; i < SLIDER_COUNT; i++) {
        if (!g_slider_supported[i]) {
            SendMessageA(g_trackbars[i], TBM_SETPOS, TRUE, 0);
            SetWindowTextA(g_values[i], "--");
            continue;
        }
        tested++;
        DWORD cur = 0;
        if (vcp_get(sliders[i].code, &cur, NULL)) {
            SendMessageA(g_trackbars[i], TBM_SETPOS, TRUE, (LPARAM)cur);
            char buf[16];
            wsprintfA(buf, "%lu", (unsigned long)cur);
            SetWindowTextA(g_values[i], buf);
        } else {
            failures++;
            SetWindowTextA(g_values[i], "--");
        }
    }

    if (!g_preset_supported) {
        SendMessageA(preset_combo, CB_SETCURSEL, (WPARAM)-1, 0);
    } else {
        tested++;
        DWORD preset = 0;
        if (vcp_get(0x14, &preset, NULL)) {
            for (int i = 0; i < (int)(sizeof(presets) / sizeof(presets[0])); i++)
                if (presets[i].value == preset)
                    SendMessageA(preset_combo, CB_SETCURSEL, i, 0);
        } else {
            failures++;
            SendMessageA(preset_combo, CB_SETCURSEL, (WPARAM)-1, 0);
        }
    }

    if (!g_input_supported) {
        SendMessageA(input_combo, CB_SETCURSEL, (WPARAM)-1, 0);
    } else {
        tested++;
        DWORD input = 0;
        if (vcp_get(0x60, &input, NULL)) {
            for (int i = 0; i < (int)(sizeof(inputs) / sizeof(inputs[0])); i++)
                if (inputs[i].value == input)
                    SendMessageA(input_combo, CB_SETCURSEL, i, 0);
        } else {
            failures++;
            SendMessageA(input_combo, CB_SETCURSEL, (WPARAM)-1, 0);
        }
    }

    g_ddc_ok = !(tested > 0 && failures == tested);
    if (!g_ddc_ok)
        set_status("No DDC/CI response from this monitor - check DDC/CI in the OSD");
    else if (failures > 0)
        set_status("Some values did not answer - check DDC/CI in the monitor OSD");
    else if (any_unsupported())
        set_status("Ready - unsupported controls are disabled");
    else
        set_status("Ready");

    update_gain_state(hwnd);
}

static void update_value_label(int index, int value)
{
    char buf[16];
    wsprintfA(buf, "%d", value);
    SetWindowTextA(g_values[index], buf);
}

/* RGB gains are the User-preset registers: the fixed presets use their own
   firmware white point and ignore them, so grey them out when not in User.
   Controls not advertised in the capabilities string are disabled too. */
static void update_gain_state(HWND hwnd)
{
    int sel = (int)SendMessageA(GetDlgItem(hwnd, ID_PRESET), CB_GETCURSEL, 0, 0);
    int user_mode = (sel >= 0 && presets[sel].value == 0x0B);
    int base = g_mon_ok && g_ddc_ok;

    for (int i = 0; i < SLIDER_COUNT; i++) {
        int on = base && g_slider_supported[i];
        if (i >= 2)
            on = on && user_mode;
        EnableWindow(g_trackbars[i], on);
        EnableWindow(g_values[i], on);
    }
    HWND preset = GetDlgItem(hwnd, ID_PRESET);
    HWND input = GetDlgItem(hwnd, ID_INPUT);
    if (preset)
        EnableWindow(preset, base && g_preset_supported);
    if (input)
        EnableWindow(input, base && g_input_supported);
}

static void apply_slider(int index)
{
    if (!g_mon_ok || !g_ddc_ok || !g_slider_supported[index]) {
        set_status("Control not supported by this monitor");
        return;
    }
    int value = (int)SendMessageA(g_trackbars[index], TBM_GETPOS, 0, 0);
    char buf[96];

    if (vcp_set(sliders[index].code, (DWORD)value))
        wsprintfA(buf, "%s = %d", sliders[index].label, value);
    else
        wsprintfA(buf, "%s failed - check DDC/CI", sliders[index].label);
    set_status(buf);
}

static int get_taskbar_work_area(RECT *work)
{
    HWND taskbar = FindWindowA("Shell_TrayWnd", NULL);
    POINT origin = { 0, 0 };
    HMONITOR mon = taskbar ? MonitorFromWindow(taskbar, MONITOR_DEFAULTTOPRIMARY)
                           : MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoA(mon, &mi)) {
        *work = mi.rcWork;
        return 1;
    }
    return 0;
}

static void center_window(HWND hwnd)
{
    RECT rc, work;
    if (!GetWindowRect(hwnd, &rc))
        return;
    if (!SystemParametersInfoA(SPI_GETWORKAREA, 0, &work, 0))
        return;
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    int x = work.left + (work.right - work.left - w) / 2;
    int y = work.top + (work.bottom - work.top - h) / 2;
    SetWindowPos(hwnd, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void unsilence(HWND hwnd);

static void force_foreground(HWND hwnd)
{
    if (!hwnd || !IsWindow(hwnd))
        return;
    if (GetForegroundWindow() == hwnd)
        return;
    if (SetForegroundWindow(hwnd))
        return;
    DWORD fg_tid = GetWindowThreadProcessId(GetForegroundWindow(), NULL);
    DWORD my_tid = GetCurrentThreadId();
    if (fg_tid && fg_tid != my_tid)
        AttachThreadInput(my_tid, fg_tid, TRUE);
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    if (fg_tid && fg_tid != my_tid)
        AttachThreadInput(my_tid, fg_tid, FALSE);
}

static void show_main_window(HWND hwnd)
{
    if (hwnd == g_main)
        unsilence(hwnd);
    if (IsIconic(hwnd)) {
        ShowWindow(hwnd, SW_RESTORE);
        center_window(hwnd);
    } else {
        center_window(hwnd);
        ShowWindow(hwnd, SW_SHOW);
    }
    force_foreground(hwnd);
}

/* ---------------- LightLink bus (LightSuite hub integration) -------------- */

#define LIGHTLINK_APP_KEY "monitor"

static void link_publish_state(void)
{
    LightLinkState st;
    char monitor[DESC_LEN];
    const char *preset = "";
    const char *input = "";
    int brightness = -1, contrast = -1;

    monitor[0] = '\0';
    if (g_mon_ok && g_monitor_name[0])
        lstrcpynA(monitor, g_monitor_name, sizeof(monitor));

    if (g_mon_ok && g_ddc_ok && g_slider_supported[0])
        brightness = (int)SendMessageA(g_trackbars[0], TBM_GETPOS, 0, 0);
    if (g_mon_ok && g_ddc_ok && g_slider_supported[1])
        contrast = (int)SendMessageA(g_trackbars[1], TBM_GETPOS, 0, 0);

    if (g_mon_ok && g_ddc_ok && g_preset_supported) {
        int sel = (int)SendMessageA(GetDlgItem(g_main, ID_PRESET), CB_GETCURSEL, 0, 0);
        if (sel >= 0 && sel < (int)(sizeof(presets) / sizeof(presets[0])))
            preset = presets[sel].name;
    }
    if (g_mon_ok && g_ddc_ok && g_input_supported) {
        int sel = (int)SendMessageA(GetDlgItem(g_main, ID_INPUT), CB_GETCURSEL, 0, 0);
        if (sel >= 0 && sel < (int)(sizeof(inputs) / sizeof(inputs[0])))
            input = inputs[sel].name;
    }

    lightlink_state_clear(&st);
    lightlink_state_set(&st, "monitor", monitor);
    lightlink_state_set_int(&st, "brightness", brightness);
    lightlink_state_set_int(&st, "contrast", contrast);
    lightlink_state_set(&st, "preset", preset);
    lightlink_state_set(&st, "input", input);
    lightlink_state_set(&st, "software", (g_mag_ok && !sw_values_are_default()) ? "1" : "0");
    lightlink_state_set_int(&st, "count", g_mon_info_count);
    lightlink_state_set(&st, "visible", g_silent ? "0" : "1");
    lightlink_publish(LIGHTLINK_APP_KEY, &st);
}

static void link_set_slider(int index, const char *arg)
{
    char *end = NULL;
    long value;
    if (!g_mon_ok || !g_ddc_ok || !g_slider_supported[index] || !arg)
        return;
    while (*arg == ' ' || *arg == '\t')
        arg++;
    if (!*arg)
        return;
    value = strtol(arg, &end, 10);
    if (end == arg)
        return;
    if (value < 0) value = 0;
    if (value > 100) value = 100;
    SendMessageA(g_trackbars[index], TBM_SETPOS, TRUE, (LPARAM)value);
    update_value_label(index, (int)value);
    g_dirty[index] = 0;
    apply_slider(index);
}

static void link_cycle_combo(HWND hwnd, int id, int count)
{
    HWND combo = GetDlgItem(hwnd, id);
    if (!combo)
        return;
    int sel = (int)SendMessageA(combo, CB_GETCURSEL, 0, 0);
    int next = (sel >= 0 && sel < count - 1) ? sel + 1 : 0;
    SendMessageA(combo, CB_SETCURSEL, (WPARAM)next, 0);
    InvalidateRect(combo, NULL, TRUE);
    SendMessageA(hwnd, WM_COMMAND, MAKEWPARAM(id, CBN_SELCHANGE), (LPARAM)combo);
}

static void link_command_handler(const char *cmd, const char *arg, void *user)
{
    HWND hwnd = (HWND)user;
    if (!cmd || !hwnd || !IsWindow(hwnd))
        return;
    if (strcmp(cmd, "brightness_set") == 0) {
        link_set_slider(0, arg);
    } else if (strcmp(cmd, "contrast_set") == 0) {
        link_set_slider(1, arg);
    } else if (strcmp(cmd, "preset_next") == 0) {
        if (g_mon_ok && g_ddc_ok && g_preset_supported)
            link_cycle_combo(hwnd, ID_PRESET,
                             (int)(sizeof(presets) / sizeof(presets[0])));
    } else if (strcmp(cmd, "input_next") == 0) {
        if (g_mon_ok && g_ddc_ok && g_input_supported)
            link_cycle_combo(hwnd, ID_INPUT,
                             (int)(sizeof(inputs) / sizeof(inputs[0])));
    } else if (strcmp(cmd, "refresh") == 0) {
        refresh_all(hwnd);
    } else if (strcmp(cmd, "show_window") == 0) {
        show_main_window(hwnd);
    }
}

static void link_tick(HWND hwnd)
{
    lightlink_poll_commands(LIGHTLINK_APP_KEY, link_command_handler, (void *)hwnd);
    link_publish_state();
}

/* ---------------- custom tray flyout (original compact layout) ------------ */

enum {
    TRAY_ROW_OPEN = 1,
    TRAY_ROW_REFRESH,
    TRAY_HIT_RESET = 20,
    TRAY_HIT_CONFIRM_YES,
    TRAY_HIT_CONFIRM_NO,
    TRAY_HIT_HW_BASE = 30,
    TRAY_HIT_SCROLLBAR = 90
};
#define QUICK_SLIDER_COUNT 2
#define TRAY_ROW_MAX 2
#define TIMER_FLYOUT_APPLY 4
#define TIMER_FLYOUT_WATCH 5

typedef struct {
    HWND        hwnd;
    int         width, height;
    int         content_h, scroll_y, scroll_max;
    int         hover;
    int         chosen;
    int         done;
    int         armed;
    int         dragging;
    int         scroll_drag_off;
    int         hw_val[QUICK_SLIDER_COUNT];
    int         hw_supported[QUICK_SLIDER_COUNT];
    int         hw_enabled[QUICK_SLIDER_COUNT];
    int         hw_dirty[QUICK_SLIDER_COUNT];
    int         reset_on;
    int         confirm_reset;
    int         row_id[TRAY_ROW_MAX];
    const char *row_label[TRAY_ROW_MAX];
    const wchar_t *row_glyph[TRAY_ROW_MAX];
    RECT        rc_rows[TRAY_ROW_MAX];
    int         row_count;
    char        status[256];
    RECT        rc_card;
    RECT        rc_hw_label[QUICK_SLIDER_COUNT];
    RECT        rc_hw_track[QUICK_SLIDER_COUNT];
    RECT        rc_hw_hit[QUICK_SLIDER_COUNT];
    RECT        rc_reset;
    RECT        rc_confirm_yes, rc_confirm_no;
} TRAY_FLYOUT;

static int pt_in_rect(const RECT *r, POINT p)
{
    return p.x >= r->left && p.x < r->right && p.y >= r->top && p.y < r->bottom;
}

static RECT tray_shift_rect(const TRAY_FLYOUT *f, RECT r)
{
    r.top -= f->scroll_y;
    r.bottom -= f->scroll_y;
    return r;
}

static void tray_flyout_sync_status(TRAY_FLYOUT *f)
{
    char full[256] = "";
    if (g_status)
        GetWindowTextA(g_status, full, sizeof(full));
    const int transient = strstr(full, " = ") != NULL;
    const int error = !g_mon_ok || !g_ddc_ok || strstr(full, "fail") ||
                      strstr(full, "could not") || strstr(full, "No DDC") ||
                      strstr(full, "not supported") || strstr(full, "did not answer");
    if (error && !transient)
        lstrcpynA(f->status, full[0] ? full : "No response", sizeof(f->status));
    else if (g_mon_ok && g_ddc_ok)
        lstrcpynA(f->status, any_unsupported() ? "Ready - unsupported controls are disabled" : "Ready",
                  sizeof(f->status));
    else
        lstrcpynA(f->status, "No response", sizeof(f->status));
}

static void tray_flyout_sync_from_main(TRAY_FLYOUT *f)
{
    for (int i = 0; i < QUICK_SLIDER_COUNT; i++) {
        char vb[16] = "";
        if (g_values[i])
            GetWindowTextA(g_values[i], vb, sizeof(vb));
        const int ok = !(vb[0] == '-' && vb[1] == '-');
        f->hw_supported[i] = ok;
        f->hw_val[i] = ok ? atoi(vb) : 0;
        if (ok && g_trackbars[i]) {
            int pos = (int)SendMessageA(g_trackbars[i], TBM_GETPOS, 0, 0);
            if (pos >= 0 && pos <= 100)
                f->hw_val[i] = pos;
        }
        f->hw_enabled[i] = ok && g_trackbars[i] && IsWindowEnabled(g_trackbars[i]);
        f->hw_dirty[i] = 0;
    }
    f->reset_on = f->hw_enabled[0] || f->hw_enabled[1];
    if (!f->reset_on)
        f->confirm_reset = 0;
    tray_flyout_sync_status(f);
}

static void tray_flyout_layout(TRAY_FLYOUT *f)
{
    const int pad = S(14);
    const int cpad = S(12);
    f->width = S(324);
    const int cx0 = pad + cpad, cx1 = f->width - pad - cpad;
    const int top = pad + S(40) + S(12);
    int cy = top + S(10) + S(18) + S(16) + S(8);
    for (int i = 0; i < QUICK_SLIDER_COUNT; i++) {
        f->rc_hw_label[i] = (RECT){ cx0, cy, cx1, cy + S(18) };
        f->rc_hw_track[i] = (RECT){ cx0, cy + S(24), cx1, cy + S(30) };
        f->rc_hw_hit[i] = (RECT){ cx0 - S(4), cy + S(10), cx1 + S(4), cy + S(44) };
        cy += S(44);
    }
    f->rc_reset = (RECT){ cx0, cy + S(6), cx1, cy + S(40) };
    f->rc_confirm_yes = (RECT){ f->rc_reset.right - S(130), f->rc_reset.top + S(4),
                                f->rc_reset.right - S(70), f->rc_reset.bottom - S(4) };
    f->rc_confirm_no = (RECT){ f->rc_reset.right - S(64), f->rc_reset.top + S(4),
                               f->rc_reset.right - S(4), f->rc_reset.bottom - S(4) };
    cy += S(40) + cpad;
    f->rc_card = (RECT){ pad, top, f->width - pad, cy };
    int y = f->rc_card.bottom + S(10);
    for (int i = 0; i < f->row_count; i++) {
        f->rc_rows[i] = (RECT){ pad - S(4), y, f->width - pad + S(4), y + S(38) };
        y += S(38);
    }
    f->content_h = y + S(10);
    f->height = f->content_h;
    f->scroll_max = 0;
    f->scroll_y = 0;
}

static RECT tray_scroll_thumb(const TRAY_FLYOUT *f)
{
    const int top = S(4), bottom = f->height - S(4);
    int th = (int)((long long)(bottom - top) * f->height / (f->content_h > 0 ? f->content_h : 1));
    if (th < S(28))
        th = S(28);
    if (th > bottom - top)
        th = bottom - top;
    const int travel = (bottom - top) - th;
    const int ty = top + (f->scroll_max > 0 ? (int)((long long)travel * f->scroll_y / f->scroll_max) : 0);
    return (RECT){ f->width - S(7), ty, f->width - S(3), ty + th };
}

static int tray_flyout_hit(const TRAY_FLYOUT *f, POINT pt)
{
    if (f->scroll_max > 0 && pt.x >= f->width - S(10))
        return TRAY_HIT_SCROLLBAR;
    POINT cp = { pt.x, pt.y + f->scroll_y };
    if (f->reset_on) {
        if (f->confirm_reset) {
            if (pt_in_rect(&f->rc_confirm_yes, cp))
                return TRAY_HIT_CONFIRM_YES;
            if (pt_in_rect(&f->rc_confirm_no, cp))
                return TRAY_HIT_CONFIRM_NO;
        } else if (pt_in_rect(&f->rc_reset, cp)) {
            return TRAY_HIT_RESET;
        }
    }
    for (int i = 0; i < QUICK_SLIDER_COUNT; i++)
        if (f->hw_enabled[i] && pt_in_rect(&f->rc_hw_hit[i], cp))
            return TRAY_HIT_HW_BASE + i;
    for (int i = 0; i < f->row_count; i++) {
        if (f->row_id[i] > 0 && pt_in_rect(&f->rc_rows[i], cp))
            return f->row_id[i];
    }
    return -1;
}

static int tray_slider_x(const RECT *track, int value)
{
    const int o = S(7);
    const int l = track->left + o, r = track->right - o;
    if (r <= l)
        return l;
    if (value < 0) value = 0;
    if (value > 100) value = 100;
    return l + (int)((long long)(r - l) * value / 100.0 + 0.5);
}

static int tray_slider_value(const RECT *track, int x)
{
    const int o = S(7);
    const int l = track->left + o, r = track->right - o;
    if (r <= l)
        return 0;
    double t = (double)(x - l) / (double)(r - l);
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    return (int)(t * 100.0 + 0.5);
}

static void tray_draw_slider(CANVAS *c, const TRAY_FLYOUT *f, RECT lr, RECT tr,
                             const char *label, const char *val, int supported, int enabled,
                             int value, int hit_id)
{
    const int cy = (tr.top + tr.bottom) / 2;
    canvas_text_font(c, g_font_small, label,
                     (RECT){ lr.left, lr.top, lr.right - S(70), lr.bottom },
                     DT_LEFT, T.text2);
    canvas_text_font(c, g_font_strong, val,
                     (RECT){ lr.right - S(70), lr.top, lr.right, lr.bottom },
                     DT_RIGHT, enabled ? T.text : T.text2);
    const COLORREF base = supported ? mix_color(T.bg, T.border, 0.7) : T.border;
    round_fill(c, tr.left, cy - S(2), tr.right, cy + S(2), S(2), base);
    if (supported) {
        const int x = tray_slider_x(&tr, value);
        if (enabled)
            round_fill(c, tr.left, cy - S(2), x, cy + S(2), S(2), T.accent);
        const int o = S(7);
        const int hot = enabled && (f->dragging == hit_id || f->hover == hit_id);
        const COLORREF edge = hot ? T.accent : (g_dark ? T.border : RGB(204, 204, 204));
        boxed(c, x - o, cy - o, x + o, cy + o, o, enabled ? T.thumb : T.control, edge);
    } else {
        const int o = S(6);
        const int x = tr.left + o;
        boxed(c, x - o, cy - o, x + o, cy + o, o, T.control, T.border);
    }
}

static void tray_flyout_paint(TRAY_FLYOUT *f, HDC target, int w, int h)
{
    CANVAS c;
    if (!canvas_begin(&c, target, w, h, T.card))
        return;
    boxed(&c, 0, 0, w, h, S(12), T.card, T.border);
    const int saved = SaveDC(c.dc);
    IntersectClipRect(c.dc, S(1), S(1), w - S(1), h - S(1));

    const int pad = S(14);
    const int tile = S(32);
    RECT rTile = tray_shift_rect(f, (RECT){ pad, pad, pad + tile, pad + tile });
    round_fill(&c, rTile.left, rTile.top, rTile.right, rTile.bottom, S(8), T.accent);
    canvas_text_w(&c, g_font_icon, L"\uE7F4", rTile, DT_CENTER, T.on_accent);
    const int tx = pad + tile + S(10);
    canvas_text_font(&c, g_font_strong, "LightMonitor",
                     tray_shift_rect(f, (RECT){ tx, pad + S(1), w - pad, pad + S(20) }),
                     DT_LEFT, T.text);
    canvas_text_font(&c, g_font_small, "v" LIGHTMONITOR_VERSION_ANSI,
                     tray_shift_rect(f, (RECT){ tx, pad + S(19), w - pad, pad + S(34) }),
                     DT_LEFT, T.text2);

    const int cpad = S(12);
    const int cx0 = pad + cpad, cx1 = f->width - pad - cpad;
    RECT card = tray_shift_rect(f, f->rc_card);
    boxed(&c, card.left, card.top, card.right, card.bottom, S(8), T.bg, T.border);
    const int top = f->rc_card.top;
    canvas_text_w(&c, g_font_icon_small, L"\uE7F4",
                  tray_shift_rect(f, (RECT){ cx0, top + S(10), cx0 + S(18), top + S(28) }),
                  DT_CENTER, T.accent);
    canvas_text_font(&c, g_font_strong,
                     g_monitor_name[0] ? g_monitor_name : "Monitor",
                     tray_shift_rect(f, (RECT){ cx0 + S(22), top + S(10), cx1, top + S(28) }),
                     DT_LEFT | DT_END_ELLIPSIS, T.text);
    const int status_err = strstr(f->status, "fail") || strstr(f->status, "could not") ||
                           strstr(f->status, "No DDC") || strstr(f->status, "not supported");
    canvas_text_font(&c, g_font_small, f->status,
                     tray_shift_rect(f, (RECT){ cx0, top + S(28), cx1, top + S(44) }),
                     DT_LEFT | DT_END_ELLIPSIS, status_err ? T.accent : T.text2);

    for (int i = 0; i < QUICK_SLIDER_COUNT; i++) {
        char val[16] = "--";
        if (f->hw_supported[i])
            wsprintfA(val, "%d%%", f->hw_val[i]);
        tray_draw_slider(&c, f,
                         tray_shift_rect(f, f->rc_hw_label[i]),
                         tray_shift_rect(f, f->rc_hw_track[i]),
                         sliders[i].label, val, f->hw_supported[i], f->hw_enabled[i],
                         f->hw_val[i], TRAY_HIT_HW_BASE + i);
    }

    const RECT rb = tray_shift_rect(f, f->rc_reset);
    if (f->reset_on && f->confirm_reset) {
        boxed(&c, rb.left, rb.top, rb.right, rb.bottom, S(6), T.control, T.border);
        const RECT yes = tray_shift_rect(f, f->rc_confirm_yes);
        const RECT no = tray_shift_rect(f, f->rc_confirm_no);
        canvas_text_font(&c, g_font, "Are you sure?",
                         (RECT){ rb.left + S(10), rb.top, yes.left - S(4), rb.bottom },
                         DT_LEFT | DT_END_ELLIPSIS, T.text);
        const COLORREF yfill = f->hover == TRAY_HIT_CONFIRM_YES
                                   ? mix_color(T.accent, RGB(255, 255, 255), 0.14)
                                   : T.accent;
        round_fill(&c, yes.left, yes.top, yes.right, yes.bottom, S(5), yfill);
        canvas_text_font(&c, g_font_strong, "Yes", yes, DT_CENTER, T.on_accent);
        const int no_hot = f->hover == TRAY_HIT_CONFIRM_NO;
        boxed(&c, no.left, no.top, no.right, no.bottom, S(5),
              no_hot ? T.hover : T.bg, no_hot ? T.accent : T.border);
        canvas_text_font(&c, g_font_strong, "No", no, DT_CENTER, T.text);
    } else {
        if (f->reset_on) {
            const COLORREF fill = f->hover == TRAY_HIT_RESET
                                      ? mix_color(T.accent, RGB(255, 255, 255), 0.14)
                                      : T.accent;
            round_fill(&c, rb.left, rb.top, rb.right, rb.bottom, S(6), fill);
        } else {
            round_fill(&c, rb.left, rb.top, rb.right, rb.bottom, S(6), T.border);
            round_fill(&c, rb.left + 1, rb.top + 1, rb.right - 1, rb.bottom - 1, S(5), T.control);
        }
        canvas_text_font(&c, g_font, "Reset brightness & contrast", rb, DT_CENTER,
                         f->reset_on ? T.on_accent : T.text2);
    }

    for (int i = 0; i < f->row_count; i++) {
        const int id = f->row_id[i];
        const RECT r = tray_shift_rect(f, f->rc_rows[i]);
        const int hot = f->hover == id;
        if (hot) {
            round_fill(&c, r.left, r.top + S(1), r.right, r.bottom - S(1), S(6),
                       mix_color(T.card, T.text, g_dark ? 0.10 : 0.05));
        }
        if (f->row_glyph[i] && *f->row_glyph[i])
            canvas_text_w(&c, g_font_icon_small, f->row_glyph[i],
                          (RECT){ r.left + S(10), r.top, r.left + S(34), r.bottom },
                          DT_CENTER, T.text2);
        canvas_text_font(&c, g_font, f->row_label[i],
                         (RECT){ r.left + S(40), r.top, r.right - S(10), r.bottom },
                         DT_LEFT | DT_END_ELLIPSIS, T.text);
    }

    RestoreDC(c.dc, saved);
    if (f->scroll_max > 0) {
        round_fill(&c, w - S(6), S(4), w - S(2), h - S(4), S(2),
                   mix_color(T.card, T.border, 0.6));
        RECT th = tray_scroll_thumb(f);
        round_fill(&c, th.left, th.top, th.right, th.bottom, S(2),
                   mix_color(T.text2, T.card, 0.25));
    }
    canvas_end(&c, 0, 0);
}

static void tray_flyout_flush(TRAY_FLYOUT *f)
{
    for (int i = 0; i < QUICK_SLIDER_COUNT; i++) {
        if (!f->hw_dirty[i])
            continue;
        f->hw_dirty[i] = 0;
        SendMessageA(g_trackbars[i], TBM_SETPOS, TRUE, (LPARAM)f->hw_val[i]);
        update_value_label(i, f->hw_val[i]);
        apply_slider(i);
    }
    tray_flyout_sync_status(f);
}

static void tray_flyout_set_hw(TRAY_FLYOUT *f, HWND hwnd, int i, int x)
{
    if (!f->hw_enabled[i])
        return;
    const int v = tray_slider_value(&f->rc_hw_track[i], x);
    if (v != f->hw_val[i]) {
        f->hw_val[i] = v;
        SendMessageA(g_trackbars[i], TBM_SETPOS, TRUE, (LPARAM)v);
        update_value_label(i, v);
        f->hw_dirty[i] = 1;
        SetTimer(hwnd, TIMER_FLYOUT_APPLY, 120, NULL);
        InvalidateRect(hwnd, NULL, FALSE);
    }
}

static void tray_flyout_reset(TRAY_FLYOUT *f)
{
    if (!f->reset_on)
        return;
    f->confirm_reset = 0;
    int changed = 0;
    for (int i = 0; i < QUICK_SLIDER_COUNT; i++) {
        if (!f->hw_enabled[i])
            continue;
        f->hw_val[i] = 50;
        SendMessageA(g_trackbars[i], TBM_SETPOS, TRUE, (LPARAM)50);
        update_value_label(i, 50);
        apply_slider(i);
        changed = 1;
    }
    f->hw_dirty[0] = 0;
    f->hw_dirty[1] = 0;
    if (!changed)
        set_status("Control not supported by this monitor");
    tray_flyout_sync_from_main(f);
}

static void tray_flyout_scroll_set(TRAY_FLYOUT *f, int y)
{
    if (y < 0) y = 0;
    if (y > f->scroll_max) y = f->scroll_max;
    f->scroll_y = y;
}

static void tray_flyout_scroll_drag(TRAY_FLYOUT *f, int mouse_y)
{
    const int top = S(4), bottom = f->height - S(4);
    RECT th = tray_scroll_thumb(f);
    const int th_h = th.bottom - th.top;
    const int travel = (bottom - top) - th_h;
    if (travel <= 0 || f->scroll_max <= 0) {
        f->scroll_y = 0;
        return;
    }
    int ny = mouse_y - f->scroll_drag_off - top;
    if (ny < 0) ny = 0;
    if (ny > travel) ny = travel;
    f->scroll_y = (int)((long long)ny * f->scroll_max / travel);
}

static LRESULT CALLBACK tray_flyout_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    TRAY_FLYOUT *f = (TRAY_FLYOUT *)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    if (msg == WM_NCCREATE) {
        CREATESTRUCTA *cs = (CREATESTRUCTA *)lp;
        f = (TRAY_FLYOUT *)cs->lpCreateParams;
        f->hwnd = hwnd;
        SetWindowLongPtrA(hwnd, GWLP_USERDATA, (LONG_PTR)f);
        return TRUE;
    }
    if (!f)
        return DefWindowProcA(hwnd, msg, wp, lp);
    switch (msg) {
    case WM_NCHITTEST:
        return HTCLIENT;
    case WM_SETCURSOR:
        SetCursor(LoadCursorA(NULL, IDC_ARROW));
        return TRUE;
    case WM_ERASEBKGND:
        return 1;
    case WM_ACTIVATE:
        if (f->armed && LOWORD(wp) == WA_INACTIVE && !f->done) {
            f->done = 1;
            PostMessageA(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (f->armed && !f->done && (HWND)lp != hwnd) {
            f->done = 1;
            PostMessageA(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        RECT rc;
        HDC dc = BeginPaint(hwnd, &ps);
        GetClientRect(hwnd, &rc);
        tray_flyout_paint(f, dc, rc.right - rc.left, rc.bottom - rc.top);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_MOUSEMOVE: {
        SetCursor(LoadCursorA(NULL, IDC_ARROW));
        POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
        if (f->dragging == TRAY_HIT_SCROLLBAR) {
            tray_flyout_scroll_drag(f, pt.y);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        if (f->dragging >= TRAY_HIT_HW_BASE && f->dragging < TRAY_HIT_HW_BASE + QUICK_SLIDER_COUNT) {
            tray_flyout_set_hw(f, hwnd, f->dragging - TRAY_HIT_HW_BASE, pt.x);
            return 0;
        }
        const int hit = tray_flyout_hit(f, pt);
        if (hit != f->hover) {
            f->hover = hit;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
        const int hit = tray_flyout_hit(f, pt);
        if (hit == TRAY_HIT_SCROLLBAR) {
            RECT th = tray_scroll_thumb(f);
            if (pt_in_rect(&th, pt)) {
                f->scroll_drag_off = pt.y - th.top;
            } else {
                f->scroll_drag_off = (th.bottom - th.top) / 2;
                tray_flyout_scroll_drag(f, pt.y);
            }
            f->dragging = TRAY_HIT_SCROLLBAR;
            SetCapture(hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        if (hit >= TRAY_HIT_HW_BASE && hit < TRAY_HIT_HW_BASE + QUICK_SLIDER_COUNT) {
            const int i = hit - TRAY_HIT_HW_BASE;
            if (f->hw_enabled[i]) {
                f->dragging = hit;
                tray_flyout_set_hw(f, hwnd, i, pt.x);
                SetCapture(hwnd);
            }
        }
        return 0;
    }
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
    case WM_LBUTTONUP: {
        POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
        RECT cr;
        GetClientRect(hwnd, &cr);
        if (msg != WM_LBUTTONUP) {
            if (!pt_in_rect(&cr, pt) && !f->done) {
                f->done = 1;
                PostMessageA(hwnd, WM_CLOSE, 0, 0);
            }
            return 0;
        }
        if (f->dragging == TRAY_HIT_SCROLLBAR) {
            f->dragging = 0;
            return 0;
        }
        if (f->dragging >= TRAY_HIT_HW_BASE && f->dragging < TRAY_HIT_HW_BASE + QUICK_SLIDER_COUNT) {
            const int i = f->dragging - TRAY_HIT_HW_BASE;
            tray_flyout_set_hw(f, hwnd, i, pt.x);
            KillTimer(hwnd, TIMER_FLYOUT_APPLY);
            tray_flyout_flush(f);
            f->dragging = 0;
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        if (!pt_in_rect(&cr, pt)) {
            f->done = 1;
            PostMessageA(hwnd, WM_CLOSE, 0, 0);
            return 0;
        }
        const int hit = tray_flyout_hit(f, pt);
        if (f->confirm_reset) {
            if (hit == TRAY_HIT_CONFIRM_YES)
                tray_flyout_reset(f);
            else
                f->confirm_reset = 0;
            InvalidateRect(hwnd, NULL, FALSE);
        } else if (hit == TRAY_HIT_RESET) {
            if (f->reset_on) {
                f->confirm_reset = 1;
                InvalidateRect(hwnd, NULL, FALSE);
            }
        } else if (hit == TRAY_ROW_REFRESH) {
            refresh_all(g_main);
            tray_flyout_sync_from_main(f);
            InvalidateRect(hwnd, NULL, FALSE);
        } else if (hit > 0) {
            f->chosen = hit;
            f->done = 1;
            PostMessageA(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
        ScreenToClient(hwnd, &pt);
        const int delta = GET_WHEEL_DELTA_WPARAM(wp);
        const int hit = tray_flyout_hit(f, pt);
        if (hit >= TRAY_HIT_HW_BASE && hit < TRAY_HIT_HW_BASE + QUICK_SLIDER_COUNT) {
            const int i = hit - TRAY_HIT_HW_BASE;
            if (f->hw_enabled[i]) {
                int v = f->hw_val[i] + (delta > 0 ? 2 : -2);
                if (v < 0) v = 0;
                if (v > 100) v = 100;
                f->hw_val[i] = v;
                SendMessageA(g_trackbars[i], TBM_SETPOS, TRUE, (LPARAM)v);
                update_value_label(i, v);
                f->hw_dirty[i] = 1;
                tray_flyout_flush(f);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
        }
        if (f->scroll_max > 0) {
            tray_flyout_scroll_set(f, f->scroll_y + (delta > 0 ? -S(48) : S(48)));
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_FLYOUT_APPLY) {
            KillTimer(hwnd, TIMER_FLYOUT_APPLY);
            tray_flyout_flush(f);
            InvalidateRect(hwnd, NULL, FALSE);
        } else if (wp == TIMER_FLYOUT_WATCH) {
            if (f->armed && !f->done && GetForegroundWindow() != hwnd && GetCapture() != hwnd) {
                f->done = 1;
                PostMessageA(hwnd, WM_CLOSE, 0, 0);
            }
        }
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) {
            if (f->confirm_reset) {
                f->confirm_reset = 0;
                InvalidateRect(hwnd, NULL, FALSE);
            } else {
                f->done = 1;
                PostMessageA(hwnd, WM_CLOSE, 0, 0);
            }
        } else if (wp == VK_UP || wp == VK_PRIOR) {
            tray_flyout_scroll_set(f, f->scroll_y - (wp == VK_PRIOR ? S(200) : S(48)));
            InvalidateRect(hwnd, NULL, FALSE);
        } else if (wp == VK_DOWN || wp == VK_NEXT) {
            tray_flyout_scroll_set(f, f->scroll_y + (wp == VK_NEXT ? S(200) : S(48)));
            InvalidateRect(hwnd, NULL, FALSE);
        } else if (wp == VK_HOME) {
            tray_flyout_scroll_set(f, 0);
            InvalidateRect(hwnd, NULL, FALSE);
        } else if (wp == VK_END) {
            tray_flyout_scroll_set(f, f->scroll_max);
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_CLOSE:
        f->done = 1;
        ReleaseCapture();
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, TIMER_FLYOUT_APPLY);
        KillTimer(hwnd, TIMER_FLYOUT_WATCH);
        f->done = 1;
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static int show_tray_flyout(HWND owner, POINT anchor)
{
    static int registered;
    static int open;
    if (open)
        return 0;
    const char *cls = "LightMonitorTrayFlyout";
    if (!registered) {
        WNDCLASSEXA wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = tray_flyout_proc;
        wc.hInstance = GetModuleHandleA(NULL);
        wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
        wc.lpszClassName = cls;
        if (!RegisterClassExA(&wc))
            return 0;
        registered = 1;
    }

    TRAY_FLYOUT f;
    memset(&f, 0, sizeof(f));
    f.hover = -1;
    f.dragging = 0;
    f.row_id[0] = TRAY_ROW_REFRESH;
    f.row_label[0] = "Refresh";
    f.row_glyph[0] = L"\uE72C";
    f.row_id[1] = TRAY_ROW_OPEN; // bottom row of every Light quick panel: Open
    f.row_label[1] = "Open LightMonitor";
    f.row_glyph[1] = L"\uE8A7";
    f.row_count = 2;
    tray_flyout_layout(&f);
    tray_flyout_sync_from_main(&f);

    RECT work;
    HMONITOR mon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoA(mon, &mi)) {
        work = mi.rcWork;
    } else if (!get_taskbar_work_area(&work)) {
        work.left = 0;
        work.top = 0;
        work.right = GetSystemMetrics(SM_CXSCREEN);
        work.bottom = GetSystemMetrics(SM_CYSCREEN);
    }
    int max_h = (work.bottom - work.top) - S(24);
    if (max_h < S(200))
        max_h = work.bottom - work.top;
    if (f.height > max_h) {
        f.height = max_h;
        f.scroll_max = f.content_h - f.height;
        f.scroll_y = 0;
    }

    (void)owner;
    HWND hwnd = CreateWindowExA(WS_EX_TOOLWINDOW, cls, "LightMonitor", WS_POPUP | WS_CLIPCHILDREN,
                                0, 0, f.width, f.height, NULL, NULL, GetModuleHandleA(NULL), &f);
    if (!hwnd)
        return 0;
    open = 1;
    HRGN rgn = CreateRoundRectRgn(0, 0, f.width + 1, f.height + 1, S(24), S(24));
    if (rgn)
        SetWindowRgn(hwnd, rgn, TRUE);

    const int margin = S(8);
    int x = work.right - f.width - margin;
    int y = work.bottom - f.height - margin;
    if (x < work.left)
        x = work.left;
    if (x + f.width > work.right)
        x = work.right - f.width;
    if (y < work.top)
        y = work.top;
    if (y + f.height > work.bottom)
        y = work.bottom - f.height;

    SetWindowPos(hwnd, HWND_TOPMOST, x, y, f.width, f.height, SWP_SHOWWINDOW);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    SetCapture(hwnd);
    f.armed = 1;
    SetTimer(hwnd, TIMER_FLYOUT_WATCH, 200, NULL);
    InvalidateRect(hwnd, NULL, FALSE);
    UpdateWindow(hwnd);

    MSG msg;
    int saw_quit = 0;
    UINT quit_code = 0;
    while (!f.done) {
        const BOOL got = GetMessageA(&msg, NULL, 0, 0);
        if (got <= 0) {
            if (got == 0) {
                saw_quit = 1;
                quit_code = (UINT)msg.wParam;
            }
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    ReleaseCapture();
    if (IsWindow(hwnd))
        DestroyWindow(hwnd);
    open = 0;
    if (saw_quit)
        PostQuitMessage((int)quit_code);
    return f.chosen;
}

static int tray_mini_enabled(void)
{
    DWORD value = 1, size = sizeof(value);
    RegGetValueA(HKEY_CURRENT_USER, kAppKey, "TrayMiniLayout", RRF_RT_REG_DWORD, NULL,
                 &value, &size);
    return value != 0;
}

static void tray_mini_set(int enabled)
{
    HKEY key = NULL;
    if (RegCreateKeyExA(HKEY_CURRENT_USER, kAppKey, 0, NULL, 0, KEY_SET_VALUE, NULL,
                        &key, NULL) != ERROR_SUCCESS)
        return;
    DWORD value = enabled ? 1 : 0;
    RegSetValueExA(key, "TrayMiniLayout", 0, REG_DWORD, (const BYTE *)&value, sizeof(value));
    RegCloseKey(key);
}

static void show_tray_flyout_choice(HWND hwnd, POINT anchor)
{
    const int was_hidden = !IsWindowVisible(hwnd);
    const int was_iconic = IsIconic(hwnd);
    int chosen = show_tray_flyout(hwnd, anchor);
    if (chosen == TRAY_ROW_OPEN) {
        show_main_window(hwnd);
        return;
    }
    if (was_hidden && IsWindowVisible(hwnd))
        ShowWindow(hwnd, SW_HIDE);
    else if (was_iconic && !IsIconic(hwnd))
        ShowWindow(hwnd, SW_MINIMIZE);
    if (chosen == TRAY_ROW_REFRESH)
        refresh_all(hwnd);
}

static void show_tray_context_menu(HWND hwnd)
{
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return;
    AppendMenuA(menu, MF_STRING | (tray_mini_enabled() ? MF_CHECKED : MF_UNCHECKED),
                ID_TRAY_SHOW_MINI, "Show quick panel");
    AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuA(menu, MF_STRING, ID_QUIT, "Quit");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    int cmd = (int)TrackPopupMenuEx(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                                    pt.x, pt.y, hwnd, NULL);
    DestroyMenu(menu);
    PostMessageA(hwnd, WM_NULL, 0, 0);
    if (cmd == ID_TRAY_SHOW_MINI)
        tray_mini_set(!tray_mini_enabled());
    else if (cmd == ID_QUIT)
        PostMessageA(hwnd, WM_APP_QUIT, 0, 0);
}

static void add_tray_icon(HWND hwnd)
{
    memset(&g_nid, 0, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = g_icon_small ? g_icon_small : LoadIconA(NULL, IDI_APPLICATION);
    lstrcpynA(g_nid.szTip, "LightMonitor", sizeof(g_nid.szTip));
    if (Shell_NotifyIconA(NIM_ADD, &g_nid))
        g_tray_added = 1;
}

static void remove_tray_icon(void)
{
    if (g_tray_added) {
        Shell_NotifyIconA(NIM_DELETE, &g_nid);
        g_tray_added = 0;
    }
}

static void unsilence(HWND hwnd)
{
    if (!g_silent)
        return;
    /* Leaving --silent startup: restore the tray icon (visible=1). */
    g_silent = 0;
    if (!g_tray_added)
        add_tray_icon(hwnd);
    link_publish_state();
}

static void create_controls(HWND hwnd)
{
    HINSTANCE inst = (HINSTANCE)GetWindowLongPtrA(hwnd, GWLP_HINSTANCE);
    int y = 80;

    HWND head_mon = CreateWindowExA(0, "STATIC", "Monitor (hardware)", WS_CHILD | WS_VISIBLE,
                                     S(28), S(14), S(220), S(18), hwnd,
                                     (HMENU)(INT_PTR)ID_HEAD_MON, inst, NULL);
    HWND head_drv = CreateWindowExA(0, "STATIC", "Driver (software)", WS_CHILD | WS_VISIBLE,
                                     S(28), S(398), S(220), S(18), hwnd,
                                     (HMENU)(INT_PTR)ID_HEAD_DRV, inst, NULL);

    CreateWindowExA(0, "STATIC", "Monitor", WS_CHILD | WS_VISIBLE,
                    S(28), S(46), S(130), S(20), hwnd, NULL, inst, NULL);
    HWND monitor = CreateWindowExA(0, "COMBOBOX", NULL,
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
                                   CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS,
                                   S(172), S(40), S(220), S(220), hwnd,
                                   (HMENU)(INT_PTR)ID_MONITOR, inst, NULL);
    for (int i = 0; i < g_mon_info_count; i++)
        SendMessageA(monitor, CB_ADDSTRING, 0, (LPARAM)g_mon_infos[i].name);
    if (g_selected_mon >= 0 && g_selected_mon < g_mon_info_count)
        SendMessageA(monitor, CB_SETCURSEL, g_selected_mon, 0);

    for (int i = 0; i < SLIDER_COUNT; i++) {
        CreateWindowExA(0, "STATIC", sliders[i].label, WS_CHILD | WS_VISIBLE,
                        S(28), S(y), S(200), S(20), hwnd, NULL, inst, NULL);

        g_values[i] = CreateWindowExA(0, "STATIC", "0",
                                      WS_CHILD | WS_VISIBLE | SS_RIGHT,
                                      S(342), S(y), S(50), S(20), hwnd, NULL, inst, NULL);

        g_trackbars[i] = CreateWindowExA(0, TRACKBAR_CLASSA, NULL,
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_AUTOTICKS |
                                         TBS_HORZ | TBS_FIXEDLENGTH,
                                         S(20), S(y + 20), S(380), S(22), hwnd,
                                         (HMENU)(INT_PTR)sliders[i].id, inst, NULL);
        SendMessageA(g_trackbars[i], TBM_SETTHUMBLENGTH, S(20), 0);
        SendMessageA(g_trackbars[i], TBM_SETRANGE, TRUE, MAKELONG(0, 100));
        SendMessageA(g_trackbars[i], TBM_SETTICFREQ, 10, 0);
        SendMessageA(g_trackbars[i], TBM_SETLINESIZE, 0, 2);
        SendMessageA(g_trackbars[i], TBM_SETPAGESIZE, 0, 10);
        g_track_proc = subclass(g_trackbars[i], track_proc);

        y += 42;
    }

    CreateWindowExA(0, "STATIC", "Color preset", WS_CHILD | WS_VISIBLE,
                    S(28), S(304), S(130), S(20), hwnd, NULL, inst, NULL);
    HWND preset = CreateWindowExA(0, "COMBOBOX", NULL,
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
                                  CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS,
                                  S(172), S(298), S(220), S(220), hwnd, (HMENU)ID_PRESET, inst, NULL);
    for (int i = 0; i < (int)(sizeof(presets) / sizeof(presets[0])); i++)
        SendMessageA(preset, CB_ADDSTRING, 0, (LPARAM)presets[i].name);

    CreateWindowExA(0, "STATIC", "Input", WS_CHILD | WS_VISIBLE,
                    S(28), S(344), S(130), S(20), hwnd, NULL, inst, NULL);
    HWND input = CreateWindowExA(0, "COMBOBOX", NULL,
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
                                 CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS,
                                 S(172), S(338), S(220), S(220), hwnd, (HMENU)ID_INPUT, inst, NULL);
    for (int i = 0; i < (int)(sizeof(inputs) / sizeof(inputs[0])); i++)
        SendMessageA(input, CB_ADDSTRING, 0, (LPARAM)inputs[i].name);

    HWND combos[3] = { monitor, preset, input };
    for (int i = 0; i < 3; i++) {
        SendMessageA(combos[i], CB_SETITEMHEIGHT, (WPARAM)-1, S(26));
        SendMessageA(combos[i], CB_SETITEMHEIGHT, 0, S(32));
        dark_control(combos[i]);
        g_combo_proc = subclass(combos[i], combo_proc);
    }

    y = 428;
    for (int i = 0; i < SW_COUNT; i++) {
        CreateWindowExA(0, "STATIC", sw_sliders[i].label, WS_CHILD | WS_VISIBLE,
                        S(28), S(y), S(200), S(20), hwnd, NULL, inst, NULL);
        g_sw_values[i] = CreateWindowExA(0, "STATIC", "0",
                                         WS_CHILD | WS_VISIBLE | SS_RIGHT,
                                         S(332), S(y), S(60), S(20), hwnd, NULL, inst, NULL);
        g_sw_trackbars[i] = CreateWindowExA(0, TRACKBAR_CLASSA, NULL,
                                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_AUTOTICKS |
                                            TBS_HORZ | TBS_FIXEDLENGTH,
                                            S(20), S(y + 20), S(380), S(22), hwnd,
                                            (HMENU)(INT_PTR)sw_sliders[i].id, inst, NULL);
        int range = sw_sliders[i].max - sw_sliders[i].min;
        SendMessageA(g_sw_trackbars[i], TBM_SETTHUMBLENGTH, S(20), 0);
        SendMessageA(g_sw_trackbars[i], TBM_SETRANGE, TRUE, MAKELONG(0, range));
        SendMessageA(g_sw_trackbars[i], TBM_SETTICFREQ, 10, 0);
        SendMessageA(g_sw_trackbars[i], TBM_SETLINESIZE, 0, sw_sliders[i].step);
        SendMessageA(g_sw_trackbars[i], TBM_SETPAGESIZE, 0, range / 10 > 0 ? range / 10 : 1);
        SendMessageA(g_sw_trackbars[i], TBM_SETPOS, TRUE, g_sw_vals[i] - sw_sliders[i].min);
        update_sw_value_label(i, g_sw_vals[i]);
        EnableWindow(g_sw_trackbars[i], g_mag_ok);
        EnableWindow(g_sw_values[i], g_mag_ok);
        g_track_proc = subclass(g_sw_trackbars[i], track_proc);

        y += 42;
    }

    HWND reset_sw = CreateWindowExA(0, "BUTTON", "Reset",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                    S(326), S(394), S(66), S(26), hwnd,
                                    (HMENU)(INT_PTR)ID_SW_RESET, inst, NULL);
    EnableWindow(reset_sw, g_mag_ok);
    g_button_proc = subclass(reset_sw, button_proc);

    HWND startup = CreateWindowExA(0, "BUTTON", "Start on startup (minimized)",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                   S(28), S(662), S(244), S(26), hwnd,
                                   (HMENU)(INT_PTR)ID_STARTUP, inst, NULL);
    g_button_proc = subclass(startup, button_proc);

    HWND refresh = CreateWindowExA(0, "BUTTON", "Refresh",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                   S(280), S(662), S(120), S(26), hwnd, (HMENU)ID_REFRESH, inst, NULL);
    g_button_proc = subclass(refresh, button_proc);

    g_status = CreateWindowExA(0, "STATIC", "Starting...",
                               WS_CHILD | WS_VISIBLE | SS_LEFT,
                               S(28), S(696), S(364), S(24), hwnd, (HMENU)ID_STATUS, inst, NULL);

    for (HWND child = GetWindow(hwnd, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
        SendMessageA(child, WM_SETFONT, (WPARAM)g_font, TRUE);
    SendMessageA(g_status, WM_SETFONT, (WPARAM)g_font_small, TRUE);
    SendMessageA(head_mon, WM_SETFONT, (WPARAM)g_font_small, TRUE);
    SendMessageA(head_drv, WM_SETFONT, (WPARAM)g_font_small, TRUE);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (g_msg_taskbar_created && msg == g_msg_taskbar_created) {
        if (!g_silent)
            add_tray_icon(hwnd);
        return 0;
    }

    LRESULT ui;
    if (ui_message(hwnd, msg, wp, lp, &ui))
        return ui;

    switch (msg) {
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE) {
            HWND startup = GetDlgItem(hwnd, ID_STARTUP);
            if (startup)
                InvalidateRect(startup, NULL, FALSE);
        }
        return 0;

    case WM_CREATE:
        g_main = hwnd;
        create_controls(hwnd);
        if (!g_silent)
            add_tray_icon(hwnd);
        refresh_all(hwnd);
        if (!apply_software_color(-1)) {
            for (int i = 0; i < SW_COUNT; i++) {
                EnableWindow(g_sw_trackbars[i], FALSE);
                EnableWindow(g_sw_values[i], FALSE);
            }
            EnableWindow(GetDlgItem(hwnd, ID_SW_RESET), FALSE);
            if (g_mon_ok && g_ddc_ok)
                set_status("Ready - driver color unavailable");
        }
        SetTimer(hwnd, TIMER_LINK, 300, NULL);
        link_tick(hwnd);
        return 0;

    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_MINIMIZE) {
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        }
        break;

    case WM_HSCROLL:
        for (int i = 0; i < SLIDER_COUNT; i++) {
            if ((HWND)lp == g_trackbars[i]) {
                update_value_label(i, (int)SendMessageA(g_trackbars[i], TBM_GETPOS, 0, 0));
                g_dirty[i] = 1;
                SetTimer(hwnd, TIMER_APPLY, 120, NULL);
                return 0;
            }
        }
        for (int i = 0; i < SW_COUNT; i++) {
            if ((HWND)lp == g_sw_trackbars[i]) {
                int pos = (int)SendMessageA(g_sw_trackbars[i], TBM_GETPOS, 0, 0);
                int val = pos + sw_sliders[i].min;
                int step = sw_sliders[i].step;
                if (step > 1) {
                    int snapped = ((val + step / 2) / step) * step;
                    if (snapped != val) {
                        val = snapped;
                        SendMessageA(g_sw_trackbars[i], TBM_SETPOS, TRUE,
                                     (LPARAM)(val - sw_sliders[i].min));
                    }
                }
                g_sw_vals[i] = val;
                update_sw_value_label(i, val);
                g_sw_dirty[i] = 1;
                SetTimer(hwnd, TIMER_APPLY, 120, NULL);
                return 0;
            }
        }
        return 0;

    case WM_TIMER:
        if (wp == TIMER_LINK) {
            link_tick(hwnd);
            /* Poll commands every 300 ms while visible, but only once a
               second while hidden in the tray; the state publish itself
               is dirty-checked with a slow heartbeat in lightlink.c. */
            SetTimer(hwnd, TIMER_LINK, IsWindowVisible(hwnd) ? 300 : 1000, NULL);
            return 0;
        }
        if (wp == TIMER_TRAY_CLICK) {
            KillTimer(hwnd, TIMER_TRAY_CLICK);
            if (tray_mini_enabled())
                show_tray_flyout_choice(hwnd, g_tray_click_pt);
            return 0;
        }
        if (wp == TIMER_APPLY) {
            KillTimer(hwnd, TIMER_APPLY);
            for (int i = 0; i < SLIDER_COUNT; i++) {
                if (g_dirty[i]) {
                    g_dirty[i] = 0;
                    apply_slider(i);
                }
            }
            for (int i = 0; i < SW_COUNT; i++) {
                if (g_sw_dirty[i]) {
                    g_sw_dirty[i] = 0;
                    if (!apply_software_color(i))
                        set_status("Software color change failed");
                }
            }
        }
        return 0;

    case WM_COMMAND: {
        int id = LOWORD(wp);
        int code = HIWORD(wp);

        if (id == ID_MONITOR && code == CBN_SELCHANGE) {
            int sel = (int)SendMessageA(GetDlgItem(hwnd, ID_MONITOR), CB_GETCURSEL, 0, 0);
            if (sel >= 0 && sel < g_mon_info_count) {
                KillTimer(hwnd, TIMER_APPLY);
                for (int i = 0; i < SLIDER_COUNT; i++)
                    g_dirty[i] = 0;
                g_selected_mon = sel;
                save_selected_monitor();
                open_monitor(sel);
                char title[160];
                wsprintfA(title, "LightMonitor - %s",
                          g_monitor_name[0] ? g_monitor_name : "Monitor");
                SetWindowTextA(hwnd, title);
                refresh_all(hwnd);
            }
            return 0;
        }
        if (id == ID_REFRESH) {
            refresh_all(hwnd);
            return 0;
        }
        if (id == ID_STARTUP && code == BN_CLICKED) {
            int enable = !startup_is_enabled();
            if (startup_set_enabled(enable)) {
                set_status(enable ? "Start on startup enabled" : "Start on startup disabled");
            } else {
                set_status("Could not update startup setting");
            }
            InvalidateRect(GetDlgItem(hwnd, ID_STARTUP), NULL, FALSE);
            return 0;
        }
        if (id == ID_SW_RESET) {
            for (int i = 0; i < SW_COUNT; i++) {
                g_sw_vals[i] = sw_sliders[i].def;
                SendMessageA(g_sw_trackbars[i], TBM_SETPOS, TRUE,
                             (LPARAM)(g_sw_vals[i] - sw_sliders[i].min));
                update_sw_value_label(i, g_sw_vals[i]);
                save_sw_value(i);
            }
            if (apply_software_color(-1))
                set_status("Software color reset");
            else
                set_status("Software color change failed");
            return 0;
        }
        if (id == ID_PRESET && code == CBN_SELCHANGE) {
            int sel = (int)SendMessageA(GetDlgItem(hwnd, ID_PRESET), CB_GETCURSEL, 0, 0);
            if (!g_mon_ok || !g_ddc_ok || !g_preset_supported) {
                set_status("Color preset is not supported by this monitor");
                return 0;
            }
            if (sel >= 0 && sel < (int)(sizeof(presets) / sizeof(presets[0]))) {
                char buf[128];
                if (vcp_set(0x14, presets[sel].value)) {
                    Sleep(80);
                    refresh_all(hwnd);
                    if (presets[sel].value == 0x0B)
                        wsprintfA(buf, "Color preset = %s (RGB gains active)", presets[sel].name);
                    else
                        wsprintfA(buf, "Color preset = %s - RGB gains only apply in User 1", presets[sel].name);
                } else {
                    wsprintfA(buf, "Color preset change failed - check DDC/CI");
                }
                set_status(buf);
            }
            return 0;
        }
        if (id == ID_INPUT && code == CBN_SELCHANGE) {
            int sel = (int)SendMessageA(GetDlgItem(hwnd, ID_INPUT), CB_GETCURSEL, 0, 0);
            if (!g_mon_ok || !g_ddc_ok || !g_input_supported) {
                set_status("Input source is not supported by this monitor");
                return 0;
            }
            if (sel >= 0 && sel < (int)(sizeof(inputs) / sizeof(inputs[0]))) {
                char buf[96];
                if (vcp_set(0x60, inputs[sel].value))
                    wsprintfA(buf, "Input = %s", inputs[sel].name);
                else
                    wsprintfA(buf, "Input change failed - check DDC/CI");
                set_status(buf);
            }
            return 0;
        }
        return 0;
    }

    case WM_TRAYICON:
        switch (LOWORD(lp)) {
        case WM_LBUTTONUP:
            if (GetTickCount() - g_last_tray_dblclick_tick > (DWORD)GetDoubleClickTime()) {
                GetCursorPos(&g_tray_click_pt);
                SetTimer(hwnd, TIMER_TRAY_CLICK, GetDoubleClickTime(), NULL);
            }
            break;
        case WM_LBUTTONDBLCLK:
            KillTimer(hwnd, TIMER_TRAY_CLICK);
            g_last_tray_dblclick_tick = GetTickCount();
            show_main_window(hwnd);
            break;
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU:
            KillTimer(hwnd, TIMER_TRAY_CLICK);
            show_tray_context_menu(hwnd);
            break;
        }
        return 0;

    case WM_APP_QUIT:
        DestroyWindow(hwnd);
        return 0;

    case WM_APP_SHOW:
        show_main_window(hwnd);
        return 0;

    case WM_NCHITTEST: {
        LRESULT hit = DefWindowProcA(hwnd, msg, wp, lp);
        if (hit == HTLEFT || hit == HTRIGHT || hit == HTTOP || hit == HTBOTTOM ||
            hit == HTTOPLEFT || hit == HTTOPRIGHT || hit == HTBOTTOMLEFT ||
            hit == HTBOTTOMRIGHT)
            return HTBORDER;
        return hit;
    }

    case WM_CLOSE:
        ShowWindow(hwnd, SW_HIDE);
        return 0;

    case WM_DESTROY:
        KillTimer(hwnd, TIMER_LINK);
        release_monitor_handle();
        remove_tray_icon();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static void ensure_shortcut(int csidl)
{
    WCHAR folder[MAX_PATH];
    WCHAR exe[MAX_PATH];
    WCHAR link[MAX_PATH];
    WCHAR dir[MAX_PATH];
    WCHAR *slash;
    HRESULT hr;
    IShellLinkW *sl = NULL;

    if (!SHGetSpecialFolderPathW(NULL, folder, csidl, FALSE))
        return;
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH))
        return;
    wsprintfW(link, L"%s\\LightMonitor.lnk", folder);
    lstrcpynW(dir, exe, MAX_PATH);
    slash = wcsrchr(dir, L'\\');
    if (slash)
        *slash = L'\0';

    hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                   &IID_IShellLinkW, (void **)&sl))) {
        IPersistFile *pf = NULL;
        sl->lpVtbl->SetPath(sl, exe);
        sl->lpVtbl->SetArguments(sl, L"--window");
        sl->lpVtbl->SetWorkingDirectory(sl, dir);
        sl->lpVtbl->SetIconLocation(sl, exe, 0);
        sl->lpVtbl->SetDescription(sl, L"LightMonitor");
        if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
            pf->lpVtbl->Save(pf, link, TRUE);
            pf->lpVtbl->Release(pf);
        }
        sl->lpVtbl->Release(sl);
    }
    if (SUCCEEDED(hr))
        CoUninitialize();
}

static void ensure_shortcuts(void)
{
    ensure_shortcut(CSIDL_DESKTOPDIRECTORY);
    ensure_shortcut(CSIDL_PROGRAMS);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    (void)prev;
    int want_service = cmdline && strstr(cmdline, "--service") != NULL;
    int explicit_window = cmdline && strstr(cmdline, "--window") != NULL;
    int explicit_minimized = cmdline && strstr(cmdline, "--minimized") != NULL;
    int start_silent = cmdline && strstr(cmdline, "--silent") != NULL;
    g_silent = start_silent;
    int start_hidden = !explicit_window || start_silent;
    if (want_service && !explicit_minimized && !start_silent)
        return run_color_service();

    /* Single UI instance: a second launch restores the running window
       (including one hidden at sign-in or in the tray) and exits. */
    HANDLE ui_mutex = CreateMutexA(NULL, TRUE, UI_INSTANCE_MUTEX);
    if (ui_mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(ui_mutex);
        if (!explicit_minimized && !start_silent) {
            HWND existing = NULL;
            for (int i = 0; i < 50 && !(existing = FindWindowA("LightMonitorWindow", NULL)); i++)
                Sleep(10);
            if (existing) {
                /* The direct show is instant; the LightLink command makes a
                   silent running instance unsilence (tray + visible=1). */
                DWORD existing_pid = 0;
                GetWindowThreadProcessId(existing, &existing_pid);
                if (existing_pid)
                    AllowSetForegroundWindow(existing_pid);
                PostMessageA(existing, WM_APP_SHOW, 0, 0);
                show_main_window(existing);
                lightlink_send_command(LIGHTLINK_APP_KEY, "show_window", NULL);
            }
        }
        return 0;
    }

    lightlink_init(LIGHTLINK_APP_KEY);

    SetProcessDPIAware(); /* sharp text on scaled displays */
    HDC screen = GetDC(NULL);
    g_dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(NULL, screen);
    load_theme();
    g_font = make_font(14, "Segoe UI Variable Text");
    g_font_strong = make_font_weight(14, FW_SEMIBOLD, "Segoe UI Variable Text");
    g_font_small = make_font(12, "Segoe UI Variable Small");
    g_font_icon = make_font_weight(16, FW_NORMAL, "Segoe MDL2 Assets");
    g_font_icon_small = make_font_weight(12, FW_NORMAL, "Segoe MDL2 Assets");

    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_BAR_CLASSES;
    InitCommonControlsEx(&icc);

    if (!load_api()) {
        MessageBoxA(NULL,
                    "Could not load the DDC/CI interface from dxva2.dll.\n\n"
                    "LightMonitor requires Windows 10 or Windows 11 x64.",
                    "LightMonitor", MB_ICONERROR | MB_OK);
        return 1;
    }
    if (enumerate_monitors() == 0) {
        MessageBoxA(NULL,
                    "No physical monitors found.\n\n"
                    "Check the display connection and System > DDC/CI = On "
                    "in the monitor OSD menu.",
                    "LightMonitor", MB_ICONERROR | MB_OK);
        return 1;
    }
    load_saved_monitor(&g_selected_mon);
    if (!open_monitor(g_selected_mon) && g_selected_mon != 0) {
        g_selected_mon = 0;
        open_monitor(0);
    }

    load_sw_values();
    init_software_color();
    if (want_service)
        service_ensure_running();

    startup_refresh_existing();
    ensure_shortcuts();

    char title[160];
    wsprintfA(title, "LightMonitor - %s",
              g_monitor_name[0] ? g_monitor_name : "Monitor");

    g_msg_taskbar_created = RegisterWindowMessageA("TaskbarCreated");

    g_icon_big = (HICON)LoadImageA(inst, MAKEINTRESOURCEA(APP_ICON_ID), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON),
                                   LR_DEFAULTCOLOR);
    g_icon_small = (HICON)LoadImageA(inst, MAKEINTRESOURCEA(APP_ICON_ID), IMAGE_ICON,
                                     GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                     LR_DEFAULTCOLOR);

    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hIcon = g_icon_big;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = "LightMonitorWindow";
    if (!RegisterClassA(&wc))
        return 1;

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX |
                  WS_THICKFRAME | WS_CLIPCHILDREN;
    RECT rc = { 0, 0, S(420), S(742) };
    AdjustWindowRect(&rc, style, FALSE);

    HWND hwnd = CreateWindowExA(0, wc.lpszClassName, title, style,
                                CW_USEDEFAULT, CW_USEDEFAULT,
                                rc.right - rc.left, rc.bottom - rc.top,
                                NULL, NULL, inst, NULL);
    if (!hwnd) {
        release_monitor_handle();
        return 1;
    }

    if (g_icon_big)
        SendMessageA(hwnd, WM_SETICON, ICON_BIG, (LPARAM)g_icon_big);
    if (g_icon_small)
        SendMessageA(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)g_icon_small);

    apply_window_theme(hwnd);
    center_window(hwnd);
    if (start_hidden) {
        ShowWindow(hwnd, SW_HIDE);
    } else {
        ShowWindow(hwnd, show);
        UpdateWindow(hwnd);
        force_foreground(hwnd);
    }

    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageA(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    return 0;
}
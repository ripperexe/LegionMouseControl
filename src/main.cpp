#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <commdlg.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "m410_protocol.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "hid.lib")
#pragma comment(lib, "setupapi.lib")

namespace {

constexpr int kAppIconResId = 1;
constexpr const wchar_t* kAppTitle = L"Legion Mouse Control";

// Minimalist obsidian + restrained Lenovo Legion crimson palette.
constexpr COLORREF kBg           = RGB(13, 13, 15);
constexpr COLORREF kTopBar       = RGB(20, 20, 23);
constexpr COLORREF kSurface      = RGB(23, 23, 27);
constexpr COLORREF kSurfaceSoft  = RGB(31, 31, 36);
constexpr COLORREF kSurfaceHover = RGB(40, 40, 47);
constexpr COLORREF kSurfaceAct   = RGB(52, 52, 60);
constexpr COLORREF kBorder       = RGB(36, 36, 42);
constexpr COLORREF kDivider      = RGB(32, 32, 37);
constexpr COLORREF kAccent       = RGB(225, 24, 55);
constexpr COLORREF kAccentHover  = RGB(242, 46, 76);
constexpr COLORREF kText         = RGB(244, 244, 247);
constexpr COLORREF kTextDim      = RGB(178, 178, 188);
constexpr COLORREF kTextMuted    = RGB(126, 126, 136);
constexpr COLORREF kTrackBg      = RGB(46, 46, 53);
constexpr COLORREF kGreen        = RGB(56, 208, 114);
constexpr COLORREF kAmber        = RGB(242, 176, 52);
constexpr COLORREF kRed          = RGB(235, 64, 78);
constexpr COLORREF kLogBg        = RGB(18, 18, 21);

constexpr int kDefaultWidth  = 880;
constexpr int kDefaultHeight = 524;
constexpr int kMinWidth      = 780;
constexpr int kMinHeight     = 470;
constexpr int kTopBarH       = 52;

constexpr UINT_PTR kTimerInit    = 1;
constexpr UINT_PTR kTimerBattery = 2;
constexpr UINT_PTR kTimerToast   = 3;
constexpr int kLogEditId         = 101;

constexpr UINT WM_TRAYICON       = WM_APP + 1;
constexpr UINT WM_APP_RESTORE    = WM_APP + 2;
constexpr UINT kTrayIconId       = 1;
constexpr UINT kMenuTrayOpen     = 2001;
constexpr UINT kMenuTrayRefresh  = 2002;
constexpr UINT kMenuTrayExit     = 2003;
constexpr const wchar_t* kWindowClassName = L"LegionMouseControlWindow";

enum class TabId {
    Overview = 0,
    Dpi      = 1,
    Lighting = 2,
    Log      = 3
};

enum class ControlKind {
    None,
    Tab,             // index 0..3
    BtnRefresh,
    BtnApply,
    BtnRevert,
    BtnTogglePower,
    BtnRainbow,
    BtnDirection,
    BtnActiveStage,  // index 0..4
    BtnPollRate,     // index 0..3 -> 125/250/500/1000
    BtnLedMode,      // index 0..5
    SliderDpi,       // index 0..4
    BtnDpiMinus,     // index 0..4
    BtnDpiPlus,      // index 0..4
    SwatchDpi,       // index 0..4
    SliderBright,
    SliderSpeed,
    SwatchLed,
    PresetLed,       // index 0..5
    BtnCopyLog,
    BtnClearLog
};

struct HitItem {
    ControlKind kind = ControlKind::None;
    int index = 0;
    RECT rc{};
};

const wchar_t* kTabNames[4] = {
    L"Overview", L"DPI & Sensor", L"Lighting", L"Log"
};
const wchar_t* kLedModeNames[6] = {
    L"Wave", L"Static", L"Breath", L"Neon", L"Dynamic", L"Off"
};
const int kPollRates[4] = { 125, 250, 500, 1000 };
const wchar_t* kPollLabels[4] = { L"125", L"250", L"500", L"1000" };
const wchar_t* kPollMs[4] = { L"8.0 ms", L"4.0 ms", L"2.0 ms", L"1.0 ms" };
const COLORREF kLedPresets[6] = {
    RGB(225, 24, 55),
    RGB(0, 212, 255),
    RGB(28, 227, 122),
    RGB(255, 176, 0),
    RGB(168, 75, 255),
    RGB(255, 255, 255)
};

// Direct 32-bit DIB canvas for silky per-pixel anti-aliased shapes.
struct DibCanvas {
    uint32_t* px = nullptr;
    int w = 0;
    int h = 0;
};

struct PreviewCache {
    HBITMAP bmp = nullptr;
    int w = 0;
    int h = 0;
    uint32_t key = 0;
    bool valid = false;
};

struct AppState {
    HWND hwnd = nullptr;
    HWND log_edit = nullptr;
    int dpi = 96;
    int client_w = kDefaultWidth;
    int client_h = kDefaultHeight;

    HICON icon_big = nullptr;
    HICON icon_small = nullptr;
    bool in_tray = false;
    UINT msg_taskbar_created = 0;

    TabId active_tab = TabId::Overview;
    int last_led_effect = 4;

    m410::M410Client client;
    m410::MouseState live;
    m410::MouseState draft;
    bool dirty = false;
    bool loaded_once = false;

    std::wstring status_note;      // quiet transient feedback (empty when idle & synced)
    COLORREF status_note_col = kTextDim;
    std::vector<std::wstring> log_lines;

    std::vector<HitItem> hits;
    ControlKind hover_kind = ControlKind::None;
    int hover_index = -1;

    bool dragging = false;
    ControlKind drag_kind = ControlKind::None;
    int drag_index = -1;
    RECT drag_rect{};

    HFONT font_tab    = nullptr;
    HFONT font_sec    = nullptr;
    HFONT font_body   = nullptr;
    HFONT font_bold   = nullptr;
    HFONT font_small  = nullptr;
    HFONT font_micro  = nullptr;
    HFONT font_metric = nullptr;
    HFONT font_mono   = nullptr;
    HFONT font_glyph  = nullptr;
    HBRUSH brush_log_bg = nullptr;

    PreviewCache preview_overview;
    PreviewCache preview_lighting;
    COLORREF custom_colors[16]{};

    int S(int px) const { return MulDiv(px, dpi, 96); }
};

AppState g_app;

// =========================================================================
// Minimalist math & per-pixel anti-aliasing helpers
// =========================================================================
inline float clampf(float v, float lo = 0.0f, float hi = 1.0f) {
    return v < lo ? lo : (v > hi ? hi : v);
}
inline float smoothstepf(float e0, float e1, float x) {
    float t = clampf((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}
inline float sd_rbox(float px, float py, float bx, float by, float r) {
    float dx = std::fabs(px) - bx + r;
    float dy = std::fabs(py) - by + r;
    float out = std::sqrt(std::max(dx, 0.0f) * std::max(dx, 0.0f) + std::max(dy, 0.0f) * std::max(dy, 0.0f));
    float in = std::min(std::max(dx, dy), 0.0f);
    return out + in - r;
}
inline float sd_capsule(float px, float py, float y0, float y1, float r) {
    float cy = clampf(py, y0, y1);
    return std::sqrt(px * px + (py - cy) * (py - cy)) - r;
}
inline float col_r(COLORREF c) { return static_cast<float>(c & 0xFF); }
inline float col_g(COLORREF c) { return static_cast<float>((c >> 8) & 0xFF); }
inline float col_b(COLORREF c) { return static_cast<float>((c >> 16) & 0xFF); }

inline void blend_px(DibCanvas& cv, int x, int y, COLORREF c, float a) {
    if (a <= 0.002f || x < 0 || y < 0 || x >= cv.w || y >= cv.h) return;
    if (a > 1.0f) a = 1.0f;
    uint32_t& dst = cv.px[y * cv.w + x];
    float dr = static_cast<float>((dst >> 16) & 0xFF);
    float dg = static_cast<float>((dst >> 8) & 0xFF);
    float db = static_cast<float>(dst & 0xFF);
    float inv = 1.0f - a;
    uint32_t r = static_cast<uint32_t>(dr * inv + col_r(c) * a + 0.5f);
    uint32_t g = static_cast<uint32_t>(dg * inv + col_g(c) * a + 0.5f);
    uint32_t b = static_cast<uint32_t>(db * inv + col_b(c) * a + 0.5f);
    dst = (r << 16) | (g << 8) | b;
}

void aa_circle(DibCanvas& cv, float cx, float cy, float r, COLORREF fill,
               COLORREF border = CLR_INVALID, float border_w = 1.0f) {
    int x0 = std::max(0, static_cast<int>(std::floor(cx - r - border_w - 2.0f)));
    int y0 = std::max(0, static_cast<int>(std::floor(cy - r - border_w - 2.0f)));
    int x1 = std::min(cv.w - 1, static_cast<int>(std::ceil(cx + r + border_w + 2.0f)));
    int y1 = std::min(cv.h - 1, static_cast<int>(std::ceil(cy + r + border_w + 2.0f)));
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            float dx = (x + 0.5f) - cx;
            float dy = (y + 0.5f) - cy;
            float d = std::sqrt(dx * dx + dy * dy) - r;
            if (border != CLR_INVALID) {
                float a_outer = clampf(0.5f - (d - border_w * 0.5f));
                float a_inner = clampf(0.5f - (d + border_w * 0.5f));
                if (fill != CLR_INVALID && a_inner > 0.0f) blend_px(cv, x, y, fill, a_inner);
                float a_ring = std::max(0.0f, a_outer - a_inner);
                if (a_ring > 0.0f) blend_px(cv, x, y, border, a_ring);
            } else {
                blend_px(cv, x, y, fill, clampf(0.5f - d));
            }
        }
    }
}

void aa_round_rect(DibCanvas& cv, RECT rc, float radius, COLORREF fill,
                   COLORREF border = CLR_INVALID, float border_w = 1.0f) {
    float cx = (rc.left + rc.right) * 0.5f;
    float cy = (rc.top + rc.bottom) * 0.5f;
    float bx = (rc.right - rc.left) * 0.5f;
    float by = (rc.bottom - rc.top) * 0.5f;
    radius = std::min(radius, std::min(bx, by));
    int x0 = std::max(0, static_cast<int>(rc.left - 2));
    int y0 = std::max(0, static_cast<int>(rc.top - 2));
    int x1 = std::min(cv.w - 1, static_cast<int>(rc.right + 1));
    int y1 = std::min(cv.h - 1, static_cast<int>(rc.bottom + 1));
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            float d = sd_rbox((x + 0.5f) - cx, (y + 0.5f) - cy, bx, by, radius);
            if (border != CLR_INVALID) {
                float a_outer = clampf(0.5f - d);
                float a_inner = clampf(0.5f - (d + border_w));
                if (fill != CLR_INVALID) blend_px(cv, x, y, fill, a_inner);
                float a_ring = std::max(0.0f, a_outer - a_inner);
                if (a_ring > 0.0f) blend_px(cv, x, y, border, a_ring);
            } else {
                blend_px(cv, x, y, fill, clampf(0.5f - d));
            }
        }
    }
}

// Flat white geometric mouse brand mark drawn straight onto crimson badge (zero double square!).
void aa_brand_mouse(DibCanvas& cv, int size) {
    float half = size * 0.5f;
    float scale = size * 0.30f; // mouse half-height in pixels
    float aa = 1.0f / scale;
    for (int y = 0; y < size; ++y) {
        float v = (y + 0.5f - half) / scale;
        for (int x = 0; x < size; ++x) {
            float u = (x + 0.5f - half) / scale;
            float taper = 1.0f - 0.10f * clampf((v + 0.2f) / 0.9f);
            float d_body = sd_rbox(u / taper, v, 0.58f, 0.96f, 0.50f) * taper;
            float a = 1.0f - smoothstepf(-aa, aa, d_body);
            if (a <= 0.002f) continue;

            // Clean negative-space cutouts (split line, scroll pill, subtle arch)
            float d_split = sd_capsule(u, v, -0.96f, -0.08f, 0.045f);
            float d_wheel = sd_capsule(u, v, -0.62f, -0.28f, 0.11f);
            float curve_y = -0.08f + 0.22f * (u * u) / 0.34f;
            float d_arc = std::max(std::fabs(v - curve_y) - 0.042f, std::fabs(u) - 0.60f);
            float d_cut = std::min(std::min(d_split, d_wheel), d_arc);
            float cut_a = 1.0f - smoothstepf(-aa, aa, d_cut);

            float final_a = a * (1.0f - cut_a);
            blend_px(cv, x, y, RGB(255, 255, 255), final_a);
        }
    }
}

void release_preview(PreviewCache& c) {
    if (c.bmp) {
        DeleteObject(c.bmp);
        c.bmp = nullptr;
    }
    c.w = c.h = 0;
    c.valid = false;
}

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

void show_toast(const wchar_t* msg, COLORREF col = kTextDim, UINT ms = 3500) {
    g_app.status_note = msg;
    g_app.status_note_col = col;
    if (g_app.hwnd) {
        KillTimer(g_app.hwnd, kTimerToast);
        if (ms > 0) SetTimer(g_app.hwnd, kTimerToast, ms, nullptr);
    }
}

void sync_log_control() {
    if (!g_app.log_edit) return;
    std::wstring full;
    full.reserve(g_app.log_lines.size() * 64);
    for (const auto& l : g_app.log_lines) {
        full += l;
        full += L"\r\n";
    }
    SetWindowTextW(g_app.log_edit, full.c_str());
    int len = GetWindowTextLengthW(g_app.log_edit);
    SendMessageW(g_app.log_edit, EM_SETSEL, len, len);
    SendMessageW(g_app.log_edit, EM_SCROLLCARET, 0, 0);
}

void append_log(const std::string& msg) {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t ts[24];
    std::swprintf(ts, 24, L"[%02u:%02u:%02u] ", st.wHour, st.wMinute, st.wSecond);
    g_app.log_lines.push_back(std::wstring(ts) + utf8_to_wide(msg));
    if (g_app.log_lines.size() > 300) {
        g_app.log_lines.erase(g_app.log_lines.begin());
    }
    if (g_app.active_tab == TabId::Log) {
        sync_log_control();
    }
}

int CALLBACK enum_font_cb(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM lparam) {
    *reinterpret_cast<bool*>(lparam) = true;
    return 0;
}

bool font_exists(const wchar_t* face) {
    HDC hdc = GetDC(nullptr);
    if (!hdc) return false;
    LOGFONTW lf{};
    lf.lfCharSet = DEFAULT_CHARSET;
    wcsncpy_s(lf.lfFaceName, LF_FACESIZE, face, _TRUNCATE);
    bool found = false;
    EnumFontFamiliesExW(hdc, &lf, enum_font_cb, reinterpret_cast<LPARAM>(&found), 0);
    ReleaseDC(nullptr, hdc);
    return found;
}

const wchar_t* pick_font(std::initializer_list<const wchar_t*> candidates, const wchar_t* fallback) {
    for (const wchar_t* f : candidates) {
        if (font_exists(f)) return f;
    }
    return fallback;
}

void recreate_fonts() {
    auto del = [](HFONT& f) { if (f) { DeleteObject(f); f = nullptr; } };
    del(g_app.font_tab);
    del(g_app.font_sec);
    del(g_app.font_body);
    del(g_app.font_bold);
    del(g_app.font_small);
    del(g_app.font_micro);
    del(g_app.font_metric);
    del(g_app.font_mono);
    del(g_app.font_glyph);

    const wchar_t* f_disp_sb  = pick_font({ L"Segoe UI Variable Display Semib", L"Segoe UI Semibold" }, L"Segoe UI");
    const wchar_t* f_text     = pick_font({ L"Segoe UI Variable Text" }, L"Segoe UI");
    const wchar_t* f_text_sb  = pick_font({ L"Segoe UI Variable Text Semibold", L"Segoe UI Semibold" }, L"Segoe UI");
    const wchar_t* f_small    = pick_font({ L"Segoe UI Variable Small", L"Segoe UI Variable Text" }, L"Segoe UI");
    const wchar_t* f_small_sb = pick_font({ L"Segoe UI Variable Small Semibol", L"Segoe UI Variable Text Semibold", L"Segoe UI Semibold" }, L"Segoe UI");
    const wchar_t* f_mono     = pick_font({ L"Cascadia Mono" }, L"Consolas");
    const wchar_t* f_glyph    = pick_font({ L"Segoe Fluent Icons", L"Segoe MDL2 Assets" }, L"Segoe UI Symbol");

    auto mk = [](int px, int weight, const wchar_t* face) {
        return CreateFontW(-g_app.S(px), 0, 0, 0, weight,
                           FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_SWISS, face);
    };
    g_app.font_tab    = mk(13, FW_NORMAL, f_text_sb);
    g_app.font_sec    = mk(14, FW_NORMAL, f_disp_sb);
    g_app.font_body   = mk(12, FW_NORMAL, f_text);
    g_app.font_bold   = mk(12, FW_NORMAL, f_text_sb);
    g_app.font_small  = mk(11, FW_NORMAL, f_small);
    g_app.font_micro  = mk(10, FW_NORMAL, f_small_sb);
    g_app.font_metric = mk(21, FW_NORMAL, f_disp_sb);
    g_app.font_mono   = CreateFontW(-g_app.S(11), 0, 0, 0, FW_NORMAL,
                                    FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                                    CLIP_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, FIXED_PITCH | FF_MODERN, f_mono);
    g_app.font_glyph  = CreateFontW(-g_app.S(14), 0, 0, 0, FW_NORMAL,
                                    FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                                    CLIP_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH, f_glyph);
}

void layout_child_controls() {
    if (!g_app.log_edit) return;
    if (g_app.active_tab == TabId::Log) {
        int pad = g_app.S(24);
        int top = g_app.S(kTopBarH + 62);
        int w = std::max(100, g_app.client_w - pad * 2);
        int h = std::max(100, g_app.client_h - top - g_app.S(22));
        MoveWindow(g_app.log_edit, pad + 1, top + 1, w - 2, h - 2, TRUE);
        ShowWindow(g_app.log_edit, SW_SHOW);
        sync_log_control();
    } else {
        ShowWindow(g_app.log_edit, SW_HIDE);
    }
}

void set_tab(TabId tab) {
    if (g_app.active_tab == tab) return;
    g_app.active_tab = tab;
    g_app.hover_kind = ControlKind::None;
    g_app.hover_index = -1;
    layout_child_controls();
    InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

void build_tray_tooltip(wchar_t* buf, size_t n) {
    if (!g_app.live.connected) {
        std::swprintf(buf, n, L"Legion Mouse Control \u2014 Offline");
    } else if (g_app.live.asleep) {
        if (g_app.live.battery.valid) {
            std::swprintf(buf, n, L"Legion Mouse Control \u2014 %d%% (Asleep)", g_app.live.battery.level);
        } else {
            std::swprintf(buf, n, L"Legion Mouse Control \u2014 Asleep");
        }
    } else if (g_app.live.battery.valid) {
        std::swprintf(buf, n, L"Legion Mouse Control \u2014 %d%%%s",
                      g_app.live.battery.level,
                      g_app.live.battery.charging ? L" (Charging)" : L"");
    } else {
        std::swprintf(buf, n, L"Legion Mouse Control \u2014 Connected");
    }
}

void add_tray_icon() {
    if (!g_app.hwnd || g_app.in_tray) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_app.hwnd;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYICON;
    nid.hIcon = g_app.icon_small ? g_app.icon_small : g_app.icon_big;
    build_tray_tooltip(nid.szTip, sizeof(nid.szTip) / sizeof(nid.szTip[0]));
    if (Shell_NotifyIconW(NIM_ADD, &nid)) {
        g_app.in_tray = true;
    }
}

void update_tray_tooltip() {
    if (!g_app.hwnd || !g_app.in_tray) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_app.hwnd;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_TIP;
    build_tray_tooltip(nid.szTip, sizeof(nid.szTip) / sizeof(nid.szTip[0]));
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void remove_tray_icon() {
    if (!g_app.hwnd || !g_app.in_tray) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_app.hwnd;
    nid.uID = kTrayIconId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g_app.in_tray = false;
}

void hide_to_tray() {
    if (!g_app.hwnd) return;
    add_tray_icon();
    ShowWindow(g_app.hwnd, SW_HIDE);
}

void restore_from_tray() {
    if (!g_app.hwnd) return;
    remove_tray_icon();
    ShowWindow(g_app.hwnd, SW_RESTORE);
    SetForegroundWindow(g_app.hwnd);
}

void show_tray_menu() {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING, kMenuTrayOpen, L"Open Legion Mouse Control");
    SetMenuDefaultItem(menu, kMenuTrayOpen, FALSE);

    wchar_t info[96];
    if (!g_app.live.connected) {
        std::swprintf(info, 96, L"Mouse not connected");
    } else if (g_app.live.battery.valid) {
        std::swprintf(info, 96, L"%d%%%s  \u00B7  %d DPI  \u00B7  %d Hz",
                      g_app.live.battery.level,
                      g_app.live.battery.charging ? L" (Charging)" : (g_app.live.asleep ? L" (Asleep)" : L""),
                      g_app.draft.stages[g_app.draft.active_dpi_index].dpi,
                      g_app.draft.polling_hz);
    } else {
        std::swprintf(info, 96, L"%d DPI  \u00B7  %d Hz",
                      g_app.draft.stages[g_app.draft.active_dpi_index].dpi,
                      g_app.draft.polling_hz);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, info);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuTrayRefresh, L"Refresh");
    AppendMenuW(menu, MF_STRING, kMenuTrayExit, L"Exit");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(g_app.hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, g_app.hwnd, nullptr);
    PostMessageW(g_app.hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

void do_refresh() {
    m410::MouseState st{};
    if (!g_app.loaded_once) {
        int defs[5] = { 400, 800, 1600, 3200, 6400 };
        COLORREF cols[5] = { RGB(0, 96, 255), RGB(0, 220, 110), RGB(255, 220, 0), RGB(255, 128, 0), RGB(235, 32, 56) };
        for (int i = 0; i < 5; ++i) {
            st.stages[i].dpi = defs[i];
            st.stages[i].r = GetRValue(cols[i]);
            st.stages[i].g = GetGValue(cols[i]);
            st.stages[i].b = GetBValue(cols[i]);
        }
    } else {
        st = g_app.live;
    }

    m410::Status res = g_app.client.read_all(st);
    if (res == m410::Status::Ok) {
        g_app.live = st;
        g_app.draft = st;
        if (st.led.effect != 5) g_app.last_led_effect = st.led.effect;
        g_app.dirty = false;
        g_app.loaded_once = true;
        show_toast(L"Synced", kGreen, 2200);
    } else if (res == m410::Status::Asleep) {
        g_app.live.connected = true;
        g_app.live.asleep = true;
        g_app.live.is_cable = st.is_cable;
        g_app.live.pid = st.pid;
        if (!g_app.loaded_once) g_app.draft = st;
        show_toast(L"Move mouse to wake", kAmber, 0);
    } else if (res == m410::Status::NotFound) {
        g_app.live.connected = false;
        if (!g_app.loaded_once) g_app.draft = st;
        show_toast(L"Mouse not detected", kTextMuted, 0);
    } else {
        show_toast(L"Read failed — close LADM if open", kRed, 4500);
    }
    update_tray_tooltip();
    InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

void do_battery_poll() {
    if (g_app.dragging || !g_app.loaded_once) return;
    m410::BatteryStatus bat{};
    bool is_cable = g_app.live.is_cable;
    uint16_t pid = g_app.live.pid;
    m410::Status res = g_app.client.read_battery(bat, is_cable, pid);
    if (res == m410::Status::Ok) {
        g_app.live.connected = true;
        g_app.live.asleep = false;
        g_app.live.battery = bat;
        g_app.live.is_cable = is_cable;
        g_app.live.pid = pid;
    } else if (res == m410::Status::Asleep) {
        g_app.live.connected = true;
        g_app.live.asleep = true;
    } else if (res == m410::Status::NotFound) {
        g_app.live.connected = false;
    }
    update_tray_tooltip();
    InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

void do_apply() {
    if (!g_app.live.connected || !g_app.live.has_raw_cfg) {
        show_toast(L"Connect mouse first", kAmber, 3500);
        InvalidateRect(g_app.hwnd, nullptr, FALSE);
        return;
    }
    m410::MouseState updated{};
    m410::Status res = g_app.client.write_config(g_app.draft, updated);
    if (res == m410::Status::Ok) {
        updated.battery = g_app.live.battery;
        updated.fw_version = g_app.live.fw_version;
        g_app.live = updated;
        g_app.draft = updated;
        if (updated.led.effect != 5) g_app.last_led_effect = updated.led.effect;
        g_app.dirty = false;
        show_toast(L"Saved to mouse", kGreen, 2800);
    } else if (res == m410::Status::Asleep) {
        show_toast(L"Mouse asleep — move to wake", kAmber, 4000);
    } else {
        show_toast(L"Save failed — close LADM if open", kRed, 4500);
    }
    InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

void do_revert() {
    if (!g_app.loaded_once) return;
    g_app.draft = g_app.live;
    g_app.dirty = false;
    show_toast(L"Reverted", kTextDim, 2000);
    InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

void copy_log_to_clipboard() {
    std::wstring full;
    for (const auto& l : g_app.log_lines) {
        full += l;
        full += L"\r\n";
    }
    if (full.empty()) {
        show_toast(L"Log is empty", kTextMuted, 2000);
        InvalidateRect(g_app.hwnd, nullptr, FALSE);
        return;
    }
    if (!OpenClipboard(g_app.hwnd)) return;
    EmptyClipboard();
    size_t bytes = (full.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void* p = GlobalLock(mem);
        std::memcpy(p, full.c_str(), bytes);
        GlobalUnlock(mem);
        SetClipboardData(CF_UNICODETEXT, mem);
    }
    CloseClipboard();
    show_toast(L"Copied log", kGreen, 2200);
    InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

// =========================================================================
// Calm, flat drawing primitives (zero harsh box-in-box borders)
// =========================================================================
void fill_rect(HDC hdc, RECT rc, COLORREF fill) {
    HBRUSH br = CreateSolidBrush(fill);
    FillRect(hdc, &rc, br);
    DeleteObject(br);
}

void draw_line(HDC hdc, int x1, int y1, int x2, int y2, COLORREF color, int w = 1) {
    HPEN pen = CreatePen(PS_SOLID, w, color);
    HPEN old = static_cast<HPEN>(SelectObject(hdc, pen));
    MoveToEx(hdc, x1, y1, nullptr);
    LineTo(hdc, x2, y2);
    SelectObject(hdc, old);
    DeleteObject(pen);
}

void draw_text(HDC hdc, const wchar_t* text, RECT rc, HFONT font, COLORREF color, UINT fmt) {
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, color);
    HFONT old = static_cast<HFONT>(SelectObject(hdc, font));
    DrawTextW(hdc, text, -1, &rc, fmt | DT_NOPREFIX);
    SelectObject(hdc, old);
}

bool is_hover(ControlKind k, int idx = 0) {
    return g_app.hover_kind == k && g_app.hover_index == idx;
}

void add_hit(ControlKind k, int idx, RECT rc) {
    g_app.hits.push_back({ k, idx, rc });
}

void draw_card(DibCanvas& cv, RECT rc, COLORREF fill = kSurface, COLORREF border = kBorder) {
    aa_round_rect(cv, rc, static_cast<float>(g_app.S(6)), fill, border, 1.0f);
}

// Borderless tonal button — minimal, calm, modern.
void draw_button(HDC hdc, DibCanvas& cv, RECT rc, const wchar_t* label, ControlKind kind, int idx,
                 bool active, bool primary = false) {
    bool hov = is_hover(kind, idx);
    COLORREF bg, fg;
    if (primary) {
        bg = hov ? kAccentHover : kAccent;
        fg = RGB(255, 255, 255);
    } else if (active) {
        bg = hov ? RGB(64, 64, 74) : kSurfaceAct;
        fg = RGB(255, 255, 255);
    } else {
        bg = hov ? kSurfaceHover : kSurfaceSoft;
        fg = hov ? RGB(255, 255, 255) : kTextDim;
    }
    aa_round_rect(cv, rc, static_cast<float>(g_app.S(4)), bg);
    draw_text(hdc, label, rc, (primary || active) ? g_app.font_bold : g_app.font_body, fg,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    add_hit(kind, idx, rc);
}

// Silky anti-aliased pill toggle (neutral graphite OFF, restrained crimson ON).
void draw_toggle(DibCanvas& cv, int right_x, int cy, bool on, ControlKind kind, int idx = 0) {
    int tw = g_app.S(36);
    int th = g_app.S(20);
    RECT rc{ right_x - tw, cy - th / 2, right_x, cy + th / 2 };
    bool hov = is_hover(kind, idx);
    COLORREF track = on ? (hov ? RGB(236, 48, 76) : RGB(204, 28, 56))
                        : (hov ? RGB(58, 58, 66)  : RGB(44, 44, 51));
    aa_round_rect(cv, rc, th * 0.5f, track);
    float kr = static_cast<float>(g_app.S(7));
    float kx = on ? static_cast<float>(rc.right - g_app.S(10)) : static_cast<float>(rc.left + g_app.S(10));
    aa_circle(cv, kx, static_cast<float>(cy), kr, RGB(248, 248, 250));
    add_hit(kind, idx, rc);
}

// Clean minimalist slider with thin track, subtle crimson fill & smooth circular thumb.
void draw_slider(DibCanvas& cv, RECT rc, int min_v, int max_v, int val, ControlKind kind, int idx) {
    int cy = (rc.top + rc.bottom) / 2;
    int pad = g_app.S(7);
    int left = rc.left + pad;
    int right = rc.right - pad;
    int th = std::max(2, g_app.S(3));
    double t = (max_v > min_v) ? std::clamp(double(val - min_v) / double(max_v - min_v), 0.0, 1.0) : 0.0;
    int tx = left + static_cast<int>(std::round(t * (right - left)));

    RECT track{ left, cy - th / 2, right, cy + (th - th / 2) };
    aa_round_rect(cv, track, th * 0.5f, kTrackBg);
    if (tx > left) {
        RECT fill{ left, track.top, tx, track.bottom };
        aa_round_rect(cv, fill, th * 0.5f, kAccent);
    }
    bool hov = is_hover(kind, idx) || (g_app.dragging && g_app.drag_kind == kind && g_app.drag_index == idx);
    float kr = static_cast<float>(g_app.S(hov ? 7 : 6));
    aa_circle(cv, static_cast<float>(tx), static_cast<float>(cy), kr, RGB(248, 248, 250),
              hov ? kAccent : RGB(30, 30, 35), 1.5f);
    add_hit(kind, idx, rc);
}

// =========================================================================
// Software anti-aliased top-down M410 mouse preview
// =========================================================================
void render_mouse_preview(HDC hdc, RECT rc, PreviewCache& cache) {
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w < 24 || h < 24) return;

    const auto& led = g_app.draft.led;
    const auto& stg = g_app.draft.stages[g_app.draft.active_dpi_index];
    uint32_t key = (uint32_t(led.r) << 24) | (uint32_t(led.g) << 16) | (uint32_t(led.b) << 8)
                 | (uint32_t(led.effect & 7) << 5) | (uint32_t(led.brightness & 7) << 2)
                 | (led.rainbow ? 2u : 0u) | (g_app.live.connected ? 1u : 0u);
    key ^= (uint32_t(stg.r) << 19) ^ (uint32_t(stg.g) << 11) ^ (uint32_t(stg.b) << 3);

    if (!cache.valid || cache.w != w || cache.h != h || cache.key != key) {
        release_preview(cache);
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = w;
        bmi.bmiHeader.biHeight = -h;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        cache.bmp = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!cache.bmp || !bits) return;

        uint32_t* px = static_cast<uint32_t*>(bits);
        float bg_r = col_r(kSurface) / 255.0f;
        float bg_g = col_g(kSurface) / 255.0f;
        float bg_b = col_b(kSurface) / 255.0f;

        bool led_on = (led.effect != 5) && (led.brightness > 0);
        float bright = led_on ? (0.40f + 0.60f * (led.brightness / 4.0f)) : 0.0f;
        float lr = led.r / 255.0f, lg = led.g / 255.0f, lb = led.b / 255.0f;
        float sr = stg.r / 255.0f, sg = stg.g / 255.0f, sb = stg.b / 255.0f;

        float scale = h * 0.41f;
        float cx = w * 0.5f;
        float cy = h * 0.50f;
        float aa = 1.6f / scale;

        for (int y = 0; y < h; ++y) {
            float v = (y + 0.5f - cy) / scale;
            for (int x = 0; x < w; ++x) {
                float u = (x + 0.5f - cx) / scale;

                float taper = 1.0f - 0.11f * clampf((v + 0.15f) / 1.1f);
                float d_body = sd_rbox(u / taper, v, 0.51f, 0.90f, 0.42f) * taper;

                float er = lr, eg = lg, eb = lb;
                if (led.rainbow) {
                    float t = clampf((u + 0.55f) / 1.10f);
                    if (t < 0.5f) {
                        float k = t * 2.0f;
                        er = 1.0f * (1.0f - k) + 0.62f * k;
                        eg = 0.10f * (1.0f - k) + 0.18f * k;
                        eb = 0.25f * (1.0f - k) + 0.96f * k;
                    } else {
                        float k = (t - 0.5f) * 2.0f;
                        er = 0.62f * (1.0f - k) + 0.08f * k;
                        eg = 0.18f * (1.0f - k) + 0.60f * k;
                        eb = 0.96f * (1.0f - k) + 1.00f * k;
                    }
                }

                float r = bg_r, g = bg_g, b = bg_b;
                if (led_on) {
                    float dy_glow = (v - 0.45f) * 0.85f;
                    float dx_glow = u * 0.95f;
                    float dist_glow = std::sqrt(dx_glow * dx_glow + dy_glow * dy_glow);
                    float glow = std::exp(-dist_glow * dist_glow * 3.1f) * 0.46f * bright;
                    r += er * glow;
                    g += eg * glow;
                    b += eb * glow;
                }

                float d_shad = sd_rbox(u / taper, v - 0.05f, 0.53f, 0.92f, 0.44f) * taper;
                float shad = (1.0f - smoothstepf(-0.08f, 0.18f, d_shad)) * 0.48f;
                r *= (1.0f - shad);
                g *= (1.0f - shad);
                b *= (1.0f - shad);

                float a_body = 1.0f - smoothstepf(-aa, aa, d_body);
                if (a_body > 0.001f) {
                    float vt = clampf((v + 0.9f) / 1.8f);
                    float edge_shade = clampf(-d_body * 6.0f);
                    float mr = 0.10f + 0.07f * (1.0f - vt) * edge_shade;
                    float mg = 0.10f + 0.07f * (1.0f - vt) * edge_shade;
                    float mb = 0.11f + 0.08f * (1.0f - vt) * edge_shade;

                    float rim = (1.0f - smoothstepf(0.0f, 0.032f, std::fabs(d_body + 0.015f)));
                    mr += rim * 0.14f;
                    mg += rim * 0.14f;
                    mb += rim * 0.15f;

                    if (led_on) {
                        float lower_mask = smoothstepf(-0.06f, 0.56f, v);
                        float edge_glow = 0.42f + 0.58f * (1.0f - smoothstepf(0.0f, 0.42f, -d_body));
                        float rgb_amt = lower_mask * edge_glow * 0.72f * bright;
                        mr = mr * (1.0f - rgb_amt * 0.55f) + er * rgb_amt;
                        mg = mg * (1.0f - rgb_amt * 0.55f) + eg * rgb_amt;
                        mb = mb * (1.0f - rgb_amt * 0.55f) + eb * rgb_amt;
                    }

                    float d_split = std::fabs(u) - 0.012f;
                    float in_split = (v < -0.10f && v > -0.90f) ? (1.0f - smoothstepf(-aa, aa, d_split)) : 0.0f;
                    float deck_y = -0.05f - 0.24f * (u * u) / 0.26f;
                    float d_deck = std::fabs(v - deck_y) - 0.011f;
                    float in_deck = (std::fabs(u) < 0.50f) ? (1.0f - smoothstepf(-aa, aa, d_deck)) : 0.0f;
                    float crease = std::max(in_split, in_deck) * 0.75f;
                    mr *= (1.0f - crease);
                    mg *= (1.0f - crease);
                    mb *= (1.0f - crease);

                    float d_slot = sd_rbox(u, v + 0.50f, 0.062f, 0.160f, 0.052f);
                    float a_slot = 1.0f - smoothstepf(-aa, aa, d_slot);
                    if (a_slot > 0.001f) {
                        mr = mr * (1.0f - a_slot) + 0.04f * a_slot;
                        mg = mg * (1.0f - a_slot) + 0.04f * a_slot;
                        mb = mb * (1.0f - a_slot) + 0.05f * a_slot;
                    }
                    // Tight subtle glow confined around the wheel slot
                    float wheel_glow = std::exp(-(u * u * 110.0f + (v + 0.50f) * (v + 0.50f) * 38.0f)) * 0.52f;
                    mr += sr * wheel_glow;
                    mg += sg * wheel_glow;
                    mb += sb * wheel_glow;

                    float d_wheel = sd_rbox(u, v + 0.50f, 0.034f, 0.125f, 0.028f);
                    float a_wheel = 1.0f - smoothstepf(-aa, aa, d_wheel);
                    if (a_wheel > 0.001f) {
                        mr = mr * (1.0f - a_wheel) + (0.16f + sr * 0.78f) * a_wheel;
                        mg = mg * (1.0f - a_wheel) + (0.16f + sg * 0.78f) * a_wheel;
                        mb = mb * (1.0f - a_wheel) + (0.18f + sb * 0.78f) * a_wheel;
                    }

                    float d_dpi_btn = sd_rbox(u, v + 0.22f, 0.038f, 0.066f, 0.028f);
                    float a_dpi_btn = 1.0f - smoothstepf(-aa, aa, d_dpi_btn);
                    if (a_dpi_btn > 0.001f) {
                        mr = mr * (1.0f - a_dpi_btn) + 0.18f * a_dpi_btn;
                        mg = mg * (1.0f - a_dpi_btn) + 0.18f * a_dpi_btn;
                        mb = mb * (1.0f - a_dpi_btn) + 0.20f * a_dpi_btn;
                    }

                    float d_side1 = sd_rbox(u + 0.525f, v + 0.20f, 0.024f, 0.12f, 0.015f);
                    float d_side2 = sd_rbox(u + 0.525f, v - 0.08f, 0.024f, 0.10f, 0.015f);
                    float a_side = 1.0f - smoothstepf(-aa, aa, std::min(d_side1, d_side2));
                    if (a_side > 0.001f) {
                        mr = mr * (1.0f - a_side) + 0.25f * a_side;
                        mg = mg * (1.0f - a_side) + 0.25f * a_side;
                        mb = mb * (1.0f - a_side) + 0.28f * a_side;
                    }

                    float d_logo = sd_rbox(u, v - 0.62f, 0.15f, 0.018f, 0.009f);
                    float a_logo = (1.0f - smoothstepf(-aa, aa, d_logo)) * (led_on ? 0.90f : 0.25f);
                    if (a_logo > 0.001f) {
                        float lg_r = led_on ? std::min(1.0f, er + 0.25f) : 0.35f;
                        float lg_g = led_on ? std::min(1.0f, eg + 0.25f) : 0.35f;
                        float lg_b = led_on ? std::min(1.0f, eb + 0.25f) : 0.38f;
                        mr = mr * (1.0f - a_logo) + lg_r * a_logo;
                        mg = mg * (1.0f - a_logo) + lg_g * a_logo;
                        mb = mb * (1.0f - a_logo) + lg_b * a_logo;
                    }

                    r = r * (1.0f - a_body) + mr * a_body;
                    g = g * (1.0f - a_body) + mg * a_body;
                    b = b * (1.0f - a_body) + mb * a_body;
                }

                uint32_t R = static_cast<uint32_t>(clampf(r) * 255.0f + 0.5f);
                uint32_t G = static_cast<uint32_t>(clampf(g) * 255.0f + 0.5f);
                uint32_t B = static_cast<uint32_t>(clampf(b) * 255.0f + 0.5f);
                px[y * w + x] = (R << 16) | (G << 8) | B;
            }
        }

        cache.w = w;
        cache.h = h;
        cache.key = key;
        cache.valid = true;
    }

    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP old = static_cast<HBITMAP>(SelectObject(mem, cache.bmp));
    BitBlt(hdc, rc.left, rc.top, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteDC(mem);
}

void update_slider_from_x(ControlKind kind, int idx, RECT rc, int x) {
    int pad = g_app.S(7);
    int left = rc.left + pad;
    int right = rc.right - pad;
    double t = (right > left) ? std::clamp(double(x - left) / double(right - left), 0.0, 1.0) : 0.0;

    if (kind == ControlKind::SliderDpi && idx >= 0 && idx < 5) {
        int step = g_app.draft.dpi_step > 0 ? g_app.draft.dpi_step : 100;
        int raw = static_cast<int>(std::round(t * double(g_app.draft.dpi_max - g_app.draft.dpi_min) / step));
        int new_dpi = std::clamp(g_app.draft.dpi_min + raw * step, g_app.draft.dpi_min, g_app.draft.dpi_max);
        if (g_app.draft.stages[idx].dpi != new_dpi) {
            g_app.draft.stages[idx].dpi = new_dpi;
            g_app.dirty = true;
        }
    } else if (kind == ControlKind::SliderBright) {
        int v = static_cast<int>(std::round(t * 4.0));
        if (g_app.draft.led.brightness != v) {
            g_app.draft.led.brightness = v;
            g_app.dirty = true;
        }
    } else if (kind == ControlKind::SliderSpeed) {
        int v = static_cast<int>(std::round(t * 4.0));
        if (g_app.draft.led.speed != v) {
            g_app.draft.led.speed = v;
            g_app.dirty = true;
        }
    }
}

// =========================================================================
// Top navigation bar — ONE status, ONE refresh, ONE apply.
// =========================================================================
void paint_topbar(HDC hdc, DibCanvas& cv, int cw) {
    int bar_h = g_app.S(kTopBarH);
    fill_rect(hdc, RECT{ 0, 0, cw, bar_h }, kTopBar);
    draw_line(hdc, 0, bar_h - 1, cw, bar_h - 1, kBorder, 1);

    // Pure flat white mouse glyph directly on crimson badge (no nested rounded box!)
    fill_rect(hdc, RECT{ 0, 0, bar_h, bar_h }, kAccent);
    aa_brand_mouse(cv, bar_h);

    // Clean tabs
    int tx = bar_h + g_app.S(16);
    int tab_widths[4] = { g_app.S(86), g_app.S(110), g_app.S(80), g_app.S(58) };
    for (int i = 0; i < 4; ++i) {
        bool active = (static_cast<int>(g_app.active_tab) == i);
        bool hov = is_hover(ControlKind::Tab, i);
        RECT tr{ tx, 0, tx + tab_widths[i], bar_h - 1 };
        if (hov && !active) {
            fill_rect(hdc, tr, RGB(28, 28, 33));
        }
        draw_text(hdc, kTabNames[i], tr, g_app.font_tab,
                  active ? RGB(255, 255, 255) : (hov ? kText : kTextMuted),
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (active) {
            fill_rect(hdc, RECT{ tr.left + g_app.S(10), bar_h - g_app.S(3), tr.right - g_app.S(10), bar_h }, kAccent);
        }
        add_hit(ControlKind::Tab, i, tr);
        tx += tab_widths[i] + g_app.S(4);
    }

    // Single Apply button (calm neutral when synced, bright crimson ONLY when dirty)
    int rx = cw - g_app.S(18);
    int bh = g_app.S(30);
    int by = (bar_h - bh) / 2;
    int apply_w = g_app.S(g_app.dirty ? 84 : 74);
    RECT apply_rc{ rx - apply_w, by, rx, by + bh };
    draw_button(hdc, cv, apply_rc, g_app.dirty ? L"Apply *" : L"Apply",
                ControlKind::BtnApply, 0, false, g_app.dirty);
    rx = apply_rc.left - g_app.S(8);

    // Single crisp native Windows vector Refresh icon (Segoe Fluent Icons \uE72C)
    int ref_w = g_app.S(30);
    RECT ref_rc{ rx - ref_w, by, rx, by + bh };
    bool rhov = is_hover(ControlKind::BtnRefresh, 0);
    if (rhov) {
        aa_round_rect(cv, ref_rc, static_cast<float>(g_app.S(4)), kSurfaceHover);
    }
    draw_text(hdc, L"\uE72C", ref_rc, g_app.font_glyph,
              rhov ? RGB(255, 255, 255) : kTextDim, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    add_hit(ControlKind::BtnRefresh, 0, ref_rc);
    rx = ref_rc.left - g_app.S(12);

    // Single calm status indicator (shows transient toast if present, else live state)
    COLORREF dot_col = kGreen;
    std::wstring st_lbl;
    if (g_app.dirty) {
        dot_col = kAmber;
        st_lbl = L"Unsaved changes";
    } else if (!g_app.status_note.empty()) {
        dot_col = g_app.status_note_col;
        st_lbl = g_app.status_note;
    } else if (!g_app.live.connected) {
        dot_col = kTextMuted;
        st_lbl = L"Offline";
    } else if (g_app.live.asleep) {
        dot_col = kAmber;
        st_lbl = L"Asleep";
    } else {
        dot_col = kGreen;
        st_lbl = L"Connected";
    }
    if (rx > tx + g_app.S(120)) {
        SIZE sz{};
        HFONT old_f = static_cast<HFONT>(SelectObject(hdc, g_app.font_small));
        GetTextExtentPoint32W(hdc, st_lbl.c_str(), static_cast<int>(st_lbl.size()), &sz);
        SelectObject(hdc, old_f);
        int text_left = rx - sz.cx;
        RECT txt_rc{ text_left, by, rx, by + bh };
        draw_text(hdc, st_lbl.c_str(), txt_rc, g_app.font_small, kTextDim, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        aa_circle(cv, static_cast<float>(text_left - g_app.S(9)), bar_h * 0.5f, static_cast<float>(g_app.S(3)), dot_col);
    }
}

// =========================================================================
// Tab 1: Overview — serene 2-column layout, zero duplication
// =========================================================================
void paint_overview(HDC hdc, DibCanvas& cv, int cw, int ch) {
    int pad = g_app.S(24);
    int top = g_app.S(kTopBarH + 24);
    int bottom = ch - g_app.S(24);
    int gap = g_app.S(20);
    int left_w = (cw - pad * 2 - gap) * 54 / 100;
    int lx = pad;
    int rx = lx + left_w + gap;
    int right_w = cw - pad - rx;

    int y = top;

    // 1. Clean dual-stat status card (CONNECTION | BATTERY)
    int hero_h = g_app.S(112);
    draw_card(cv, RECT{ lx, y, lx + left_w, y + hero_h });
    int mid_x = lx + left_w / 2;
    draw_line(hdc, mid_x, y + g_app.S(20), mid_x, y + hero_h - g_app.S(20), kDivider, 1);

    const wchar_t* conn_val = !g_app.live.connected ? L"Offline"
                            : g_app.live.is_cable   ? L"USB Cable"
                            : L"2.4 GHz";
    const wchar_t* conn_sub = !g_app.live.connected ? L"Plug in receiver or cable"
                            : g_app.live.is_cable   ? L"Wired connection"
                            : L"Wireless receiver";
    draw_text(hdc, L"CONNECTION", RECT{ lx, y + g_app.S(20), mid_x, y + g_app.S(36) },
              g_app.font_micro, kTextMuted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    draw_text(hdc, conn_val, RECT{ lx, y + g_app.S(38), mid_x, y + g_app.S(70) },
              g_app.font_metric, g_app.live.connected ? kText : kTextMuted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    draw_text(hdc, conn_sub, RECT{ lx, y + g_app.S(72), mid_x, y + g_app.S(90) },
              g_app.font_small, kTextDim, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    wchar_t bat_val[24] = L"\u2014";
    const wchar_t* bat_sub = L"Waiting";
    COLORREF bat_col = kTextMuted;
    if (g_app.live.battery.valid) {
        std::swprintf(bat_val, 24, L"%d%%", g_app.live.battery.level);
        bat_sub = g_app.live.battery.charging ? L"Charging"
                : g_app.live.asleep           ? L"Last reading"
                : L"Discharging";
        bat_col = g_app.live.battery.charging ? kGreen
                : g_app.live.battery.level <= 20 ? kRed
                : g_app.live.battery.level <= 40 ? kAmber
                : kText;
    }
    draw_text(hdc, L"BATTERY", RECT{ mid_x, y + g_app.S(20), lx + left_w, y + g_app.S(36) },
              g_app.font_micro, kTextMuted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    draw_text(hdc, bat_val, RECT{ mid_x, y + g_app.S(38), lx + left_w, y + g_app.S(70) },
              g_app.font_metric, bat_col, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    draw_text(hdc, bat_sub, RECT{ mid_x, y + g_app.S(72), lx + left_w, y + g_app.S(90) },
              g_app.font_small, kTextDim, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // Subtle hairline battery level bar along bottom right of hero card
    if (g_app.live.battery.valid) {
        int bar_l = mid_x + g_app.S(28);
        int bar_r = lx + left_w - g_app.S(28);
        int bar_y = y + hero_h - g_app.S(11);
        aa_round_rect(cv, RECT{ bar_l, bar_y, bar_r, bar_y + g_app.S(3) }, 1.5f, kTrackBg);
        int fill_w = std::max(g_app.S(4), (bar_r - bar_l) * std::clamp(g_app.live.battery.level, 0, 100) / 100);
        COLORREF bar_c = g_app.live.battery.charging ? kGreen
                       : g_app.live.battery.level <= 20 ? kRed
                       : g_app.live.battery.level <= 40 ? kAmber
                       : kGreen;
        aa_round_rect(cv, RECT{ bar_l, bar_y, bar_l + fill_w, bar_y + g_app.S(3) }, 1.5f, bar_c);
    }

    y += hero_h + g_app.S(16);

    // 2. Single calm Quick Controls card (no nested boxes — just subtle row dividers!)
    int row_h = g_app.S(58);
    int ctrl_h = row_h * 4;
    draw_card(cv, RECT{ lx, y, lx + left_w, y + ctrl_h });

    auto row_label = [&](int ry, const wchar_t* title, const wchar_t* sub) {
        if (ry > y) draw_line(hdc, lx + g_app.S(18), ry, lx + left_w - g_app.S(18), ry, kDivider, 1);
        int tw = left_w * 46 / 100;
        draw_text(hdc, title, RECT{ lx + g_app.S(18), ry + g_app.S(11), lx + tw, ry + g_app.S(30) },
                  g_app.font_bold, kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        draw_text(hdc, sub, RECT{ lx + g_app.S(18), ry + g_app.S(30), lx + tw, ry + g_app.S(47) },
                  g_app.font_small, kTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        return lx + tw + g_app.S(8);
    };

    // Row 1: Active DPI Stage
    {
        const auto& st = g_app.draft.stages[g_app.draft.active_dpi_index];
        wchar_t sub[48];
        std::swprintf(sub, 48, L"%d DPI  \u00B7  Stage %d of 5", st.dpi, g_app.draft.active_dpi_index + 1);
        int cx0 = row_label(y, L"DPI Stage", sub);
        int avail = (lx + left_w - g_app.S(18)) - cx0;
        int cg = g_app.S(5);
        int cw_c = (avail - cg * 4) / 5;
        int bh = g_app.S(30);
        int by = y + (row_h - bh) / 2;
        for (int i = 0; i < 5; ++i) {
            RECT brc{ cx0 + i * (cw_c + cg), by, cx0 + i * (cw_c + cg) + cw_c, by + bh };
            wchar_t lbl[4];
            std::swprintf(lbl, 4, L"%d", i + 1);
            draw_button(hdc, cv, brc, lbl, ControlKind::BtnActiveStage, i, g_app.draft.active_dpi_index == i);
        }
    }
    // Row 2: Polling Rate
    {
        int ry = y + row_h;
        int cx0 = row_label(ry, L"Polling Rate", L"Report rate (Hz)");
        int avail = (lx + left_w - g_app.S(18)) - cx0;
        int cg = g_app.S(5);
        int cw_c = (avail - cg * 3) / 4;
        int bh = g_app.S(30);
        int by = ry + (row_h - bh) / 2;
        for (int i = 0; i < 4; ++i) {
            RECT brc{ cx0 + i * (cw_c + cg), by, cx0 + i * (cw_c + cg) + cw_c, by + bh };
            draw_button(hdc, cv, brc, kPollLabels[i], ControlKind::BtnPollRate, i, g_app.draft.polling_hz == kPollRates[i]);
        }
    }
    // Row 3: RGB Lighting toggle
    {
        int ry = y + row_h * 2;
        bool rgb_on = (g_app.draft.led.effect != 5);
        wchar_t sub[48];
        std::swprintf(sub, 48, L"%s  \u00B7  Brightness %d/4",
                      kLedModeNames[std::clamp(g_app.draft.led.effect, 0, 5)],
                      g_app.draft.led.brightness);
        row_label(ry, L"RGB Lighting", sub);
        draw_toggle(cv, lx + left_w - g_app.S(18), ry + row_h / 2, rgb_on, ControlKind::BtnTogglePower);
    }
    // Row 4: Rainbow toggle
    {
        int ry = y + row_h * 3;
        row_label(ry, L"Rainbow", L"Multi-color shell cycle");
        draw_toggle(cv, lx + left_w - g_app.S(18), ry + row_h / 2, g_app.draft.led.rainbow, ControlKind::BtnRainbow);
    }

    y += ctrl_h + g_app.S(16);

    // 3. Minimal quiet specs bar (no duplicate buttons, no filler links!)
    int sp_h = std::max(g_app.S(54), bottom - y);
    draw_card(cv, RECT{ lx, y, lx + left_w, y + sp_h });
    int third = left_w / 3;
    wchar_t fw_v[24] = L"\u2014";
    if (g_app.live.fw_version) {
        std::swprintf(fw_v, 24, L"v%X.%02X", (g_app.live.fw_version >> 8) & 0xFF, g_app.live.fw_version & 0xFF);
    }
    wchar_t rate_v[24];
    std::swprintf(rate_v, 24, L"%d Hz", g_app.draft.polling_hz);

    auto mini_stat = [&](int x0, int w, const wchar_t* lbl, const wchar_t* val) {
        draw_text(hdc, lbl, RECT{ x0, y + g_app.S(12), x0 + w, y + g_app.S(26) },
                  g_app.font_micro, kTextMuted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        draw_text(hdc, val, RECT{ x0, y + g_app.S(28), x0 + w, y + sp_h - g_app.S(10) },
                  g_app.font_bold, kText, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    };
    mini_stat(lx, third, L"FIRMWARE", fw_v);
    draw_line(hdc, lx + third, y + g_app.S(16), lx + third, y + sp_h - g_app.S(16), kDivider, 1);
    mini_stat(lx + third, third, L"POLLING", rate_v);
    draw_line(hdc, lx + third * 2, y + g_app.S(16), lx + third * 2, y + sp_h - g_app.S(16), kDivider, 1);
    mini_stat(lx + third * 2, left_w - third * 2, L"SENSOR MAX", L"16,000 DPI");

    // ---- RIGHT COLUMN: Full-height serene Live Mouse Preview ----
    int pv_h = bottom - top;
    draw_card(cv, RECT{ rx, top, rx + right_w, top + pv_h });

    RECT img_rc{ rx + g_app.S(18), top + g_app.S(22), rx + right_w - g_app.S(18), top + pv_h - g_app.S(54) };
    render_mouse_preview(hdc, img_rc, g_app.preview_overview);

    // Subtle label + silky anti-aliased DPI stage color dots
    int cap_y = top + pv_h - g_app.S(42);
    draw_text(hdc, L"Lenovo Legion M410",
              RECT{ rx + g_app.S(20), cap_y, rx + right_w - g_app.S(110), top + pv_h - g_app.S(14) },
              g_app.font_small, kTextDim, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    float dot_x = static_cast<float>(rx + right_w - g_app.S(24));
    float dot_y = (cap_y + top + pv_h - g_app.S(14)) * 0.5f;
    for (int i = 4; i >= 0; --i) {
        const auto& s = g_app.draft.stages[i];
        bool act = (i == g_app.draft.active_dpi_index);
        if (act) {
            aa_circle(cv, dot_x, dot_y, static_cast<float>(g_app.S(7)), CLR_INVALID, RGB(240, 240, 245), 1.4f);
        }
        aa_circle(cv, dot_x, dot_y, static_cast<float>(g_app.S(act ? 4 : 3)), RGB(s.r, s.g, s.b));
        dot_x -= static_cast<float>(g_app.S(18));
    }
}

// =========================================================================
// Tab 2: DPI & Sensor — clean tonal rows, no duplicate Apply
// =========================================================================
void paint_dpi(HDC hdc, DibCanvas& cv, int cw, int ch) {
    int pad = g_app.S(24);
    int top = g_app.S(kTopBarH + 24);
    int bottom = ch - g_app.S(24);
    int gap = g_app.S(20);
    int left_w = (cw - pad * 2 - gap) * 60 / 100;
    int lx = pad;
    int rx = lx + left_w + gap;
    int right_w = cw - pad - rx;

    draw_text(hdc, L"DPI Stages", RECT{ lx, top, lx + left_w, top + g_app.S(22) },
              g_app.font_sec, kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_text(hdc, L"Polling Rate", RECT{ rx, top, rx + right_w, top + g_app.S(22) },
              g_app.font_sec, kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    int y = top + g_app.S(34);
    int card_h = std::min(g_app.S(365), bottom - y);
    draw_card(cv, RECT{ lx, y, lx + left_w, y + card_h });

    int row_h = card_h / 5;
    for (int i = 0; i < 5; ++i) {
        int ry = y + i * row_h;
        if (i > 0) draw_line(hdc, lx + g_app.S(16), ry, lx + left_w - g_app.S(16), ry, kDivider, 1);

        const auto& s = g_app.draft.stages[i];
        bool active = (g_app.draft.active_dpi_index == i);
        if (active) {
            fill_rect(hdc, RECT{ lx + 1, ry + g_app.S(14), lx + g_app.S(4), ry + row_h - g_app.S(14) }, kAccent);
        }

        // Active selector pill
        int sy = ry + (row_h - g_app.S(28)) / 2;
        RECT sel_rc{ lx + g_app.S(16), sy, lx + g_app.S(54), sy + g_app.S(28) };
        wchar_t s_lbl[8];
        std::swprintf(s_lbl, 8, L"S%d", i + 1);
        draw_button(hdc, cv, sel_rc, s_lbl, ControlKind::BtnActiveStage, i, active);

        // Smooth AA color dot swatch
        int sw_cx = sel_rc.right + g_app.S(24);
        int sw_cy = ry + row_h / 2;
        int sw_r = g_app.S(9);
        bool swhov = is_hover(ControlKind::SwatchDpi, i);
        aa_circle(cv, static_cast<float>(sw_cx), static_cast<float>(sw_cy), static_cast<float>(sw_r),
                  RGB(s.r, s.g, s.b), swhov ? RGB(255, 255, 255) : RGB(62, 62, 70), swhov ? 1.8f : 1.0f);
        add_hit(ControlKind::SwatchDpi, i, RECT{ sw_cx - sw_r - 3, sw_cy - sw_r - 3, sw_cx + sw_r + 3, sw_cy + sw_r + 3 });

        // Right-aligned readout + subtle +/- buttons
        int val_r = lx + left_w - g_app.S(18);
        int val_w = g_app.S(54);
        wchar_t dtxt[16];
        std::swprintf(dtxt, 16, L"%d", s.dpi);
        draw_text(hdc, dtxt, RECT{ val_r - val_w, ry + row_h / 2 - g_app.S(14), val_r, ry + row_h / 2 + g_app.S(6) },
                  g_app.font_bold, active ? RGB(255, 255, 255) : kText, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        draw_text(hdc, L"DPI", RECT{ val_r - val_w, ry + row_h / 2 + g_app.S(4), val_r, ry + row_h / 2 + g_app.S(18) },
                  g_app.font_micro, kTextMuted, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        int pm_sz = g_app.S(24);
        int pm_y = ry + (row_h - pm_sz) / 2;
        RECT plus_rc{ val_r - val_w - g_app.S(8) - pm_sz, pm_y, val_r - val_w - g_app.S(8), pm_y + pm_sz };
        RECT minus_rc{ plus_rc.left - g_app.S(4) - pm_sz, pm_y, plus_rc.left - g_app.S(4), pm_y + pm_sz };
        draw_button(hdc, cv, minus_rc, L"\u2212", ControlKind::BtnDpiMinus, i, false);
        draw_button(hdc, cv, plus_rc, L"+", ControlKind::BtnDpiPlus, i, false);

        // Slider
        RECT sl_rc{ sw_cx + sw_r + g_app.S(14), ry + g_app.S(14), minus_rc.left - g_app.S(12), ry + row_h - g_app.S(14) };
        draw_slider(cv, sl_rc, g_app.draft.dpi_min, g_app.draft.dpi_max, s.dpi, ControlKind::SliderDpi, i);
    }

    // ---- RIGHT COLUMN ----
    int ry = top + g_app.S(34);
    const auto& act_s = g_app.draft.stages[g_app.draft.active_dpi_index];
    int hero_h = g_app.S(102);
    draw_card(cv, RECT{ rx, ry, rx + right_w, ry + hero_h });
    wchar_t big_dpi[24], sub_col[32];
    std::swprintf(big_dpi, 24, L"%d DPI", act_s.dpi);
    std::swprintf(sub_col, 32, L"Stage %d  \u00B7  #%02X%02X%02X",
                  g_app.draft.active_dpi_index + 1, act_s.r, act_s.g, act_s.b);
    draw_text(hdc, L"ACTIVE STAGE", RECT{ rx, ry + g_app.S(16), rx + right_w, ry + g_app.S(32) },
              g_app.font_micro, kTextMuted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    draw_text(hdc, big_dpi, RECT{ rx, ry + g_app.S(34), rx + right_w, ry + g_app.S(66) },
              g_app.font_metric, RGB(255, 255, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    {
        SIZE sz{};
        HFONT old_f = static_cast<HFONT>(SelectObject(hdc, g_app.font_small));
        GetTextExtentPoint32W(hdc, sub_col, static_cast<int>(std::wcslen(sub_col)), &sz);
        SelectObject(hdc, old_f);
        int tot = g_app.S(14) + sz.cx;
        int sx0 = rx + (right_w - tot) / 2;
        aa_circle(cv, static_cast<float>(sx0 + g_app.S(4)), static_cast<float>(ry + g_app.S(78)),
                  static_cast<float>(g_app.S(4)), RGB(act_s.r, act_s.g, act_s.b));
        draw_text(hdc, sub_col, RECT{ sx0 + g_app.S(14), ry + g_app.S(68), rx + right_w, ry + g_app.S(88) },
                  g_app.font_small, kTextDim, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
    ry += hero_h + g_app.S(16);

    // 2x2 Polling Rate card
    int pg = g_app.S(8);
    int ph = g_app.S(58);
    int pw = (right_w - pg) / 2;
    for (int i = 0; i < 4; ++i) {
        int col = i % 2;
        int row = i / 2;
        RECT prc{ rx + col * (pw + pg), ry + row * (ph + pg), rx + col * (pw + pg) + pw, ry + row * (ph + pg) + ph };
        bool act = (g_app.draft.polling_hz == kPollRates[i]);
        bool hov = is_hover(ControlKind::BtnPollRate, i);
        aa_round_rect(cv, prc, static_cast<float>(g_app.S(6)),
                      act ? kSurfaceAct : (hov ? kSurfaceHover : kSurface),
                      act ? RGB(86, 86, 98) : kBorder, 1.0f);
        wchar_t hz[16];
        std::swprintf(hz, 16, L"%d Hz", kPollRates[i]);
        draw_text(hdc, hz, RECT{ prc.left, prc.top + g_app.S(10), prc.right, prc.top + g_app.S(34) },
                  g_app.font_bold, act ? RGB(255, 255, 255) : kText, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        draw_text(hdc, kPollMs[i], RECT{ prc.left, prc.top + g_app.S(32), prc.right, prc.bottom - g_app.S(8) },
                  g_app.font_small, act ? kTextDim : kTextMuted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        add_hit(ControlKind::BtnPollRate, i, prc);
    }
    ry += ph * 2 + pg + g_app.S(18);

    // Subtle Revert button + minimalist range caption
    if (g_app.dirty) {
        draw_button(hdc, cv, RECT{ rx, ry, rx + right_w, ry + g_app.S(34) }, L"Revert Changes", ControlKind::BtnRevert, 0, false);
        ry += g_app.S(46);
    }
    draw_text(hdc, L"Range: 100 \u2013 16,000 DPI  \u00B7  Step: 100 DPI\r\nClick any stage color dot to customize it.",
              RECT{ rx + g_app.S(4), ry, rx + right_w - g_app.S(4), ry + g_app.S(44) },
              g_app.font_small, kTextMuted, DT_LEFT | DT_TOP | DT_WORDBREAK);
}

// =========================================================================
// Tab 3: Lighting — clean RGB controls + spacious live preview
// =========================================================================
void paint_lighting(HDC hdc, DibCanvas& cv, int cw, int ch) {
    int pad = g_app.S(24);
    int top = g_app.S(kTopBarH + 24);
    int bottom = ch - g_app.S(24);
    int gap = g_app.S(20);
    int left_w = (cw - pad * 2 - gap) * 52 / 100;
    int lx = pad;
    int rx = lx + left_w + gap;
    int right_w = cw - pad - rx;

    draw_text(hdc, L"Effect", RECT{ lx, top, lx + left_w, top + g_app.S(22) },
              g_app.font_sec, kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_text(hdc, L"Preview", RECT{ rx, top, rx + right_w, top + g_app.S(22) },
              g_app.font_sec, kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    int y = top + g_app.S(34);
    int mg = g_app.S(8);
    int mw = (left_w - mg * 2) / 3;
    int mh = g_app.S(42);
    for (int i = 0; i < 6; ++i) {
        int col = i % 3;
        int row = i / 3;
        RECT mrc{ lx + col * (mw + mg), y + row * (mh + mg),
                  lx + col * (mw + mg) + mw, y + row * (mh + mg) + mh };
        bool act = (g_app.draft.led.effect == i);
        bool hov = is_hover(ControlKind::BtnLedMode, i);
        aa_round_rect(cv, mrc, static_cast<float>(g_app.S(5)),
                      act ? kSurfaceAct : (hov ? kSurfaceHover : kSurface),
                      act ? RGB(86, 86, 98) : kBorder, 1.0f);
        draw_text(hdc, kLedModeNames[i], mrc, act ? g_app.font_bold : g_app.font_body,
                  act ? RGB(255, 255, 255) : kTextDim, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        add_hit(ControlKind::BtnLedMode, i, mrc);
    }
    y += mh * 2 + mg + g_app.S(16);

    // Single combined Settings Card (sliders + toggles separated by whisper hairlines)
    int sl_h = g_app.S(58);
    int tg_h = g_app.S(50);
    int card_h = sl_h * 2 + tg_h * 2;
    draw_card(cv, RECT{ lx, y, lx + left_w, y + card_h });

    auto slider_row = [&](int ry, const wchar_t* label, int val, ControlKind kind) {
        if (ry > y) draw_line(hdc, lx + g_app.S(16), ry, lx + left_w - g_app.S(16), ry, kDivider, 1);
        wchar_t vt[16];
        std::swprintf(vt, 16, L"%d / 4", val);
        draw_text(hdc, label, RECT{ lx + g_app.S(18), ry + g_app.S(8), lx + left_w / 2, ry + g_app.S(26) },
                  g_app.font_bold, kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        draw_text(hdc, vt, RECT{ lx + left_w / 2, ry + g_app.S(8), lx + left_w - g_app.S(18), ry + g_app.S(26) },
                  g_app.font_small, kTextDim, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        draw_slider(cv, RECT{ lx + g_app.S(14), ry + g_app.S(28), lx + left_w - g_app.S(14), ry + sl_h - g_app.S(4) },
                    0, 4, val, kind, 0);
    };
    slider_row(y, L"Brightness", g_app.draft.led.brightness, ControlKind::SliderBright);
    slider_row(y + sl_h, L"Speed", g_app.draft.led.speed, ControlKind::SliderSpeed);

    auto toggle_row = [&](int ry, const wchar_t* title, const wchar_t* sub, bool on, ControlKind kind) {
        draw_line(hdc, lx + g_app.S(16), ry, lx + left_w - g_app.S(16), ry, kDivider, 1);
        draw_text(hdc, title, RECT{ lx + g_app.S(18), ry + g_app.S(8), lx + left_w - g_app.S(70), ry + g_app.S(26) },
                  g_app.font_bold, kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        draw_text(hdc, sub, RECT{ lx + g_app.S(18), ry + g_app.S(26), lx + left_w - g_app.S(70), ry + g_app.S(42) },
                  g_app.font_small, kTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        draw_toggle(cv, lx + left_w - g_app.S(18), ry + tg_h / 2, on, kind);
    };
    toggle_row(y + sl_h * 2, L"Rainbow Spectrum", L"Override color with multi-color cycle",
               g_app.draft.led.rainbow, ControlKind::BtnRainbow);
    toggle_row(y + sl_h * 2 + tg_h, L"Reverse Direction", L"Flip animation sweep direction",
               g_app.draft.led.direction != 0, ControlKind::BtnDirection);

    y += card_h + g_app.S(14);
    if (g_app.dirty && y + g_app.S(34) <= bottom) {
        draw_button(hdc, cv, RECT{ lx, y, lx + g_app.S(136), y + g_app.S(34) },
                    L"Revert Changes", ControlKind::BtnRevert, 0, false);
    }

    // ---- RIGHT COLUMN: Preview + Clean Color Picker ----
    int ry = top + g_app.S(34);
    int picker_h = g_app.S(96);
    int pv_h = std::max(g_app.S(170), bottom - ry - picker_h - g_app.S(14));
    draw_card(cv, RECT{ rx, ry, rx + right_w, ry + pv_h });

    RECT img_rc{ rx + g_app.S(18), ry + g_app.S(12), rx + right_w - g_app.S(18), ry + pv_h - g_app.S(32) };
    render_mouse_preview(hdc, img_rc, g_app.preview_lighting);

    wchar_t cap[96];
    std::swprintf(cap, 96, L"%s  \u00B7  Brightness %d  \u00B7  Speed %d%s",
                  kLedModeNames[std::clamp(g_app.draft.led.effect, 0, 5)],
                  g_app.draft.led.brightness,
                  g_app.draft.led.speed,
                  g_app.draft.led.rainbow ? L"  \u00B7  Rainbow" : L"");
    draw_text(hdc, cap, RECT{ rx + 8, ry + pv_h - g_app.S(26), rx + right_w - 8, ry + pv_h - g_app.S(8) },
              g_app.font_small, kTextMuted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    ry += pv_h + g_app.S(14);
    draw_card(cv, RECT{ rx, ry, rx + right_w, ry + picker_h });

    COLORREF led_col = RGB(g_app.draft.led.r, g_app.draft.led.g, g_app.draft.led.b);
    int sw_cx = rx + g_app.S(30);
    int sw_cy = ry + g_app.S(28);
    int sw_r = g_app.S(11);
    bool swhov = is_hover(ControlKind::SwatchLed, 0);
    aa_circle(cv, static_cast<float>(sw_cx), static_cast<float>(sw_cy), static_cast<float>(sw_r),
              led_col, swhov ? RGB(255, 255, 255) : RGB(62, 62, 70), swhov ? 1.8f : 1.0f);
    add_hit(ControlKind::SwatchLed, 0, RECT{ sw_cx - sw_r - 3, sw_cy - sw_r - 3, sw_cx + sw_r + 3, sw_cy + sw_r + 3 });

    wchar_t hex[16];
    std::swprintf(hex, 16, L"#%02X%02X%02X", g_app.draft.led.r, g_app.draft.led.g, g_app.draft.led.b);
    draw_text(hdc, L"Shell Color", RECT{ rx + g_app.S(52), ry + g_app.S(12), rx + right_w - g_app.S(110), ry + g_app.S(28) },
              g_app.font_bold, kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_text(hdc, hex, RECT{ rx + g_app.S(52), ry + g_app.S(28), rx + right_w - g_app.S(110), ry + g_app.S(44) },
              g_app.font_small, kTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    draw_button(hdc, cv, RECT{ rx + right_w - g_app.S(102), ry + g_app.S(14), rx + right_w - g_app.S(16), ry + g_app.S(42) },
                L"Pick Color", ControlKind::SwatchLed, 0, false);

    draw_line(hdc, rx + g_app.S(16), ry + g_app.S(54), rx + right_w - g_app.S(16), ry + g_app.S(54), kDivider, 1);
    draw_text(hdc, L"PRESETS", RECT{ rx + g_app.S(18), ry + g_app.S(63), rx + g_app.S(80), ry + g_app.S(87) },
              g_app.font_micro, kTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    float px_x = static_cast<float>(rx + g_app.S(92));
    float py_y = static_cast<float>(ry + g_app.S(75));
    for (int i = 0; i < 6; ++i) {
        bool phov = is_hover(ControlKind::PresetLed, i);
        bool pact = (led_col == kLedPresets[i]) && !g_app.draft.led.rainbow;
        if (phov || pact) {
            aa_circle(cv, px_x, py_y, static_cast<float>(g_app.S(11)), CLR_INVALID, RGB(240, 240, 245), 1.4f);
        }
        aa_circle(cv, px_x, py_y, static_cast<float>(g_app.S(8)), kLedPresets[i]);
        add_hit(ControlKind::PresetLed, i, RECT{ int(px_x) - g_app.S(12), int(py_y) - g_app.S(12),
                                                 int(px_x) + g_app.S(12), int(py_y) + g_app.S(12) });
        px_x += static_cast<float>(g_app.S(30));
    }
}

// =========================================================================
// Tab 4: Log (technical device metadata lives cleanly here)
// =========================================================================
void paint_log_tab(HDC hdc, DibCanvas& cv, int cw, int ch) {
    int pad = g_app.S(24);
    int top = g_app.S(kTopBarH + 20);
    wchar_t meta[96];
    std::swprintf(meta, 96, L"17EF:%04X  \u00B7  HID FF1C:0092 (IF 1)  \u00B7  FW v%X.%02X (0x%04X)",
                  g_app.live.pid ? g_app.live.pid : 0x6198,
                  (g_app.live.fw_version >> 8) & 0xFF, g_app.live.fw_version & 0xFF, g_app.live.fw_version);
    draw_text(hdc, L"HID Packet Log", RECT{ pad, top, cw - g_app.S(200), top + g_app.S(18) },
              g_app.font_sec, kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_text(hdc, meta, RECT{ pad, top + g_app.S(18), cw - g_app.S(200), top + g_app.S(34) },
              g_app.font_small, kTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    int bh = g_app.S(28);
    int bw = g_app.S(76);
    RECT clr_rc{ cw - pad - bw, top + g_app.S(3), cw - pad, top + g_app.S(3) + bh };
    RECT cpy_rc{ clr_rc.left - g_app.S(8) - bw, top + g_app.S(3), clr_rc.left - g_app.S(8), top + g_app.S(3) + bh };
    draw_button(hdc, cv, cpy_rc, L"Copy", ControlKind::BtnCopyLog, 0, false);
    draw_button(hdc, cv, clr_rc, L"Clear", ControlKind::BtnClearLog, 0, false);

    draw_card(cv, RECT{ pad, g_app.S(kTopBarH + 62), cw - pad, ch - g_app.S(22) }, kLogBg, kBorder);
}

void paint_all(HDC hdc, DibCanvas& cv, int cw, int ch) {
    g_app.hits.clear();
    fill_rect(hdc, RECT{ 0, 0, cw, ch }, kBg);
    paint_topbar(hdc, cv, cw);

    switch (g_app.active_tab) {
        case TabId::Overview: paint_overview(hdc, cv, cw, ch); break;
        case TabId::Dpi:      paint_dpi(hdc, cv, cw, ch); break;
        case TabId::Lighting: paint_lighting(hdc, cv, cw, ch); break;
        case TabId::Log:      paint_log_tab(hdc, cv, cw, ch); break;
    }
}

bool pick_color(COLORREF current, uint8_t& r, uint8_t& g, uint8_t& b) {
    CHOOSECOLORW cc{};
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = g_app.hwnd;
    cc.lpCustColors = g_app.custom_colors;
    cc.rgbResult = current;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (ChooseColorW(&cc)) {
        r = GetRValue(cc.rgbResult);
        g = GetGValue(cc.rgbResult);
        b = GetBValue(cc.rgbResult);
        return true;
    }
    return false;
}

const HitItem* hit_test(int x, int y) {
    POINT pt{ x, y };
    for (auto it = g_app.hits.rbegin(); it != g_app.hits.rend(); ++it) {
        if (PtInRect(&it->rc, pt)) return &(*it);
    }
    return nullptr;
}

void handle_click(const HitItem& h, int x) {
    switch (h.kind) {
        case ControlKind::Tab:
            set_tab(static_cast<TabId>(h.index));
            return;
        case ControlKind::BtnRefresh:
            do_refresh();
            return;
        case ControlKind::BtnApply:
            do_apply();
            return;
        case ControlKind::BtnRevert:
            do_revert();
            return;
        case ControlKind::BtnCopyLog:
            copy_log_to_clipboard();
            return;
        case ControlKind::BtnClearLog:
            g_app.log_lines.clear();
            sync_log_control();
            show_toast(L"Log cleared", kTextDim, 2000);
            InvalidateRect(g_app.hwnd, nullptr, FALSE);
            return;
        case ControlKind::BtnActiveStage:
            if (g_app.draft.active_dpi_index != h.index) {
                g_app.draft.active_dpi_index = h.index;
                g_app.dirty = true;
            }
            break;
        case ControlKind::BtnPollRate:
            if (g_app.draft.polling_hz != kPollRates[h.index]) {
                g_app.draft.polling_hz = kPollRates[h.index];
                g_app.dirty = true;
            }
            break;
        case ControlKind::BtnLedMode:
            if (g_app.draft.led.effect != h.index) {
                g_app.draft.led.effect = h.index;
                if (h.index != 5) g_app.last_led_effect = h.index;
                g_app.dirty = true;
            }
            break;
        case ControlKind::BtnTogglePower:
            if (g_app.draft.led.effect == 5) {
                g_app.draft.led.effect = (g_app.last_led_effect == 5) ? 4 : g_app.last_led_effect;
            } else {
                g_app.last_led_effect = g_app.draft.led.effect;
                g_app.draft.led.effect = 5;
            }
            g_app.dirty = true;
            break;
        case ControlKind::BtnRainbow:
            g_app.draft.led.rainbow = !g_app.draft.led.rainbow;
            g_app.dirty = true;
            break;
        case ControlKind::BtnDirection:
            g_app.draft.led.direction = g_app.draft.led.direction ? 0 : 1;
            g_app.dirty = true;
            break;
        case ControlKind::BtnDpiMinus: {
            int step = g_app.draft.dpi_step > 0 ? g_app.draft.dpi_step : 100;
            int nd = std::max(g_app.draft.dpi_min, g_app.draft.stages[h.index].dpi - step);
            if (nd != g_app.draft.stages[h.index].dpi) {
                g_app.draft.stages[h.index].dpi = nd;
                g_app.dirty = true;
            }
            break;
        }
        case ControlKind::BtnDpiPlus: {
            int step = g_app.draft.dpi_step > 0 ? g_app.draft.dpi_step : 100;
            int nd = std::min(g_app.draft.dpi_max, g_app.draft.stages[h.index].dpi + step);
            if (nd != g_app.draft.stages[h.index].dpi) {
                g_app.draft.stages[h.index].dpi = nd;
                g_app.dirty = true;
            }
            break;
        }
        case ControlKind::SwatchDpi: {
            auto& s = g_app.draft.stages[h.index];
            if (pick_color(RGB(s.r, s.g, s.b), s.r, s.g, s.b)) {
                g_app.dirty = true;
            }
            break;
        }
        case ControlKind::SwatchLed: {
            auto& l = g_app.draft.led;
            if (pick_color(RGB(l.r, l.g, l.b), l.r, l.g, l.b)) {
                l.rainbow = false;
                if (l.effect == 5) l.effect = 1;
                g_app.dirty = true;
            }
            break;
        }
        case ControlKind::PresetLed: {
            COLORREF c = kLedPresets[h.index];
            g_app.draft.led.r = GetRValue(c);
            g_app.draft.led.g = GetGValue(c);
            g_app.draft.led.b = GetBValue(c);
            g_app.draft.led.rainbow = false;
            if (g_app.draft.led.effect == 5) g_app.draft.led.effect = 1;
            g_app.dirty = true;
            break;
        }
        case ControlKind::SliderDpi:
        case ControlKind::SliderBright:
        case ControlKind::SliderSpeed:
            g_app.dragging = true;
            g_app.drag_kind = h.kind;
            g_app.drag_index = h.index;
            g_app.drag_rect = h.rc;
            SetCapture(g_app.hwnd);
            update_slider_from_x(h.kind, h.index, h.rc, x);
            break;
        default:
            break;
    }
    InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            g_app.hwnd = hwnd;
            g_app.dpi = GetDpiForWindow(hwnd);
            g_app.msg_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
            recreate_fonts();
            g_app.brush_log_bg = CreateSolidBrush(kLogBg);

            HINSTANCE hi = GetModuleHandleW(nullptr);
            g_app.icon_big = static_cast<HICON>(LoadImageW(hi, MAKEINTRESOURCEW(kAppIconResId),
                                                           IMAGE_ICON, g_app.S(32), g_app.S(32), LR_DEFAULTCOLOR));
            g_app.icon_small = static_cast<HICON>(LoadImageW(hi, MAKEINTRESOURCEW(kAppIconResId),
                                                             IMAGE_ICON, g_app.S(16), g_app.S(16), LR_DEFAULTCOLOR));
            if (g_app.icon_big) SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(g_app.icon_big));
            if (g_app.icon_small) SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(g_app.icon_small));

            BOOL dark = TRUE;
            DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
            COLORREF cap_col = RGB(16, 16, 18);
            COLORREF brd_col = RGB(36, 36, 42);
            DwmSetWindowAttribute(hwnd, 35, &cap_col, sizeof(cap_col));
            DwmSetWindowAttribute(hwnd, 34, &brd_col, sizeof(brd_col));

            int defs[5] = { 400, 800, 1600, 3200, 6400 };
            COLORREF cols[5] = { RGB(0, 96, 255), RGB(0, 220, 110), RGB(255, 220, 0), RGB(255, 128, 0), RGB(235, 32, 56) };
            for (int i = 0; i < 5; ++i) {
                g_app.draft.stages[i].dpi = defs[i];
                g_app.draft.stages[i].r = GetRValue(cols[i]);
                g_app.draft.stages[i].g = GetGValue(cols[i]);
                g_app.draft.stages[i].b = GetBValue(cols[i]);
            }
            std::copy(std::begin(kLedPresets), std::end(kLedPresets), std::begin(g_app.custom_colors));

            g_app.log_edit = CreateWindowExW(
                0, L"EDIT", L"",
                WS_CHILD | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                0, 0, 100, 100, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(kLogEditId)), hi, nullptr);
            SendMessageW(g_app.log_edit, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font_mono), TRUE);

            g_app.client.set_logger(append_log);
            SetTimer(hwnd, kTimerInit, 80, nullptr);
            SetTimer(hwnd, kTimerBattery, 30000, nullptr);
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            mmi->ptMinTrackSize.x = g_app.S(kMinWidth);
            mmi->ptMinTrackSize.y = g_app.S(kMinHeight);
            return 0;
        }
        case WM_SYSCOMMAND:
            if ((wp & 0xFFF0) == SC_MINIMIZE) {
                hide_to_tray();
                return 0;
            }
            break;
        case WM_SIZE:
            if (wp == SIZE_MINIMIZED) {
                hide_to_tray();
                return 0;
            }
            g_app.client_w = LOWORD(lp);
            g_app.client_h = HIWORD(lp);
            layout_child_controls();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_TRAYICON:
            switch (LOWORD(lp)) {
                case WM_LBUTTONUP:
                case WM_LBUTTONDBLCLK:
                    restore_from_tray();
                    return 0;
                case WM_RBUTTONUP:
                case WM_CONTEXTMENU:
                    show_tray_menu();
                    return 0;
            }
            return 0;
        case WM_APP_RESTORE:
            restore_from_tray();
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case kMenuTrayOpen:
                    restore_from_tray();
                    return 0;
                case kMenuTrayRefresh:
                    do_refresh();
                    return 0;
                case kMenuTrayExit:
                    DestroyWindow(hwnd);
                    return 0;
            }
            break;
        case WM_TIMER:
            if (wp == kTimerInit) {
                KillTimer(hwnd, kTimerInit);
                do_refresh();
            } else if (wp == kTimerBattery) {
                do_battery_poll();
            } else if (wp == kTimerToast) {
                KillTimer(hwnd, kTimerToast);
                g_app.status_note.clear();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_DPICHANGED: {
            g_app.dpi = HIWORD(wp);
            recreate_fonts();
            SendMessageW(g_app.log_edit, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font_mono), TRUE);
            auto* suggested = reinterpret_cast<RECT*>(lp);
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, RGB(196, 196, 208));
            SetBkColor(hdc, kLogBg);
            return reinterpret_cast<LRESULT>(g_app.brush_log_bg);
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT cr{};
            GetClientRect(hwnd, &cr);
            int w = std::max(1, static_cast<int>(cr.right - cr.left));
            int h = std::max(1, static_cast<int>(cr.bottom - cr.top));

            // 32-bit top-down DIB backbuffer for silky per-pixel anti-aliasing + zero flicker
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = w;
            bmi.bmiHeader.biHeight = -h;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;

            void* bits = nullptr;
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
            HBITMAP old = static_cast<HBITMAP>(SelectObject(mem, bmp));

            if (bits) {
                DibCanvas cv{ static_cast<uint32_t*>(bits), w, h };
                paint_all(mem, cv, w, h);
                BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            }

            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            int x = GET_X_LPARAM(lp);
            int y = GET_Y_LPARAM(lp);
            if (g_app.dragging) {
                update_slider_from_x(g_app.drag_kind, g_app.drag_index, g_app.drag_rect, x);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);

            const HitItem* h = hit_test(x, y);
            ControlKind nk = h ? h->kind : ControlKind::None;
            int ni = h ? h->index : -1;
            if (nk != g_app.hover_kind || ni != g_app.hover_index) {
                g_app.hover_kind = nk;
                g_app.hover_index = ni;
                SetCursor(LoadCursorW(nullptr, h ? IDC_HAND : IDC_ARROW));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (g_app.hover_kind != ControlKind::None) {
                g_app.hover_kind = ControlKind::None;
                g_app.hover_index = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(lp);
            int y = GET_Y_LPARAM(lp);
            if (const HitItem* h = hit_test(x, y)) {
                handle_click(*h, x);
            }
            return 0;
        }
        case WM_LBUTTONUP:
            if (g_app.dragging) {
                g_app.dragging = false;
                ReleaseCapture();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_F5) {
                do_refresh();
                return 0;
            } else if (wp == 'S' && (GetKeyState(VK_CONTROL) & 0x8000)) {
                do_apply();
                return 0;
            } else if (wp == '1') {
                set_tab(TabId::Overview);
                return 0;
            } else if (wp == '2') {
                set_tab(TabId::Dpi);
                return 0;
            } else if (wp == '3') {
                set_tab(TabId::Lighting);
                return 0;
            } else if (wp == '4') {
                set_tab(TabId::Log);
                return 0;
            }
            break;
        case WM_DESTROY:
            remove_tray_icon();
            KillTimer(hwnd, kTimerInit);
            KillTimer(hwnd, kTimerBattery);
            KillTimer(hwnd, kTimerToast);
            release_preview(g_app.preview_overview);
            release_preview(g_app.preview_lighting);
            if (g_app.brush_log_bg) DeleteObject(g_app.brush_log_bg);
            if (g_app.icon_big) DestroyIcon(g_app.icon_big);
            if (g_app.icon_small) DestroyIcon(g_app.icon_small);
            PostQuitMessage(0);
            return 0;
    }
    if (g_app.msg_taskbar_created && msg == g_app.msg_taskbar_created && g_app.in_tray) {
        g_app.in_tray = false;
        add_tray_icon();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nShow) {
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\LegionMouseControl_SingleInstance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(kWindowClassName, nullptr);
        if (existing) {
            PostMessageW(existing, WM_APP_RESTORE, 0, 0);
        }
        CloseHandle(mutex);
        return 0;
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hInst;
    wc.lpszClassName = kWindowClassName;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(kAppIconResId), IMAGE_ICON,
                                             GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    wc.hIconSm = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(kAppIconResId), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    wc.hbrBackground = nullptr;
    RegisterClassExW(&wc);

    UINT sys_dpi = GetDpiForSystem();
    RECT rc{ 0, 0, MulDiv(kDefaultWidth, sys_dpi, 96), MulDiv(kDefaultHeight, sys_dpi, 96) };
    DWORD style = WS_OVERLAPPEDWINDOW;
    AdjustWindowRectExForDpi(&rc, style, FALSE, 0, sys_dpi);

    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, kAppTitle, style,
        sx, sy, w, h, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;

    ShowWindow(hwnd, nShow);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (mutex) CloseHandle(mutex);
    return static_cast<int>(msg.wParam);
}

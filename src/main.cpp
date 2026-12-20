#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <commdlg.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "m410_protocol.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "hid.lib")
#pragma comment(lib, "setupapi.lib")

namespace {

// Theme palette matching compact dark slate utility style.
constexpr COLORREF kBg           = RGB(25, 26, 34);
constexpr COLORREF kCard         = RGB(35, 37, 48);
constexpr COLORREF kCardBorder   = RGB(50, 53, 68);
constexpr COLORREF kControlBg    = RGB(45, 48, 62);
constexpr COLORREF kControlHover = RGB(58, 62, 80);
constexpr COLORREF kAccent       = RGB(79, 139, 255);
constexpr COLORREF kAccentHover  = RGB(104, 157, 255);
constexpr COLORREF kGreen        = RGB(62, 213, 152);
constexpr COLORREF kAmber        = RGB(245, 166, 35);
constexpr COLORREF kRed          = RGB(240, 93, 94);
constexpr COLORREF kText         = RGB(241, 243, 248);
constexpr COLORREF kMuted        = RGB(154, 160, 176);
constexpr COLORREF kTrackBg      = RGB(54, 58, 74);

constexpr int kBaseWidth  = 432;
constexpr int kBaseHeight = 706;
constexpr int kLogHeight  = 160;

constexpr UINT_PTR kTimerInit    = 1;
constexpr UINT_PTR kTimerBattery = 2;
constexpr int kLogEditId         = 101;

enum class ControlKind {
    None,
    BtnRefresh,
    BtnLog,
    BtnApply,
    BtnActiveStage,  // index 0..4
    SliderDpi,       // index 0..4
    SwatchDpi,       // index 0..4
    BtnPollRate,     // index 0..3 -> 125/250/500/1000
    BtnLedMode,      // index 0..5
    SliderBright,
    SliderSpeed,
    BtnRainbow,
    BtnDirection,
    SwatchLed
};

struct HitItem {
    ControlKind kind = ControlKind::None;
    int index = 0;
    RECT rc{};
};

const wchar_t* kLedModeNames[6] = {
    L"Wave", L"Static", L"Breath", L"Neon", L"Dynamic", L"Off"
};
const int kPollRates[4] = { 125, 250, 500, 1000 };

struct AppState {
    HWND hwnd = nullptr;
    HWND log_edit = nullptr;
    int dpi = 96;

    m410::M410Client client;
    m410::MouseState live;
    m410::MouseState draft;
    bool dirty = false;
    bool show_log = false;
    bool loaded_once = false;

    std::wstring status_text = L"Connecting to Lenovo Legion M410...";
    std::vector<std::wstring> log_lines;

    std::vector<HitItem> hits;
    ControlKind hover_kind = ControlKind::None;
    int hover_index = -1;

    bool dragging = false;
    ControlKind drag_kind = ControlKind::None;
    int drag_index = -1;
    RECT drag_rect{};

    HFONT font_title = nullptr;
    HFONT font_card  = nullptr;
    HFONT font_body  = nullptr;
    HFONT font_small = nullptr;
    HFONT font_big   = nullptr;
    HFONT font_mono  = nullptr;
    HBRUSH brush_log_bg = nullptr;

    COLORREF custom_colors[16]{};

    int S(int px) const { return MulDiv(px, dpi, 96); }
};

AppState g_app;

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

void append_log(const std::string& msg) {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t ts[24];
    std::swprintf(ts, 24, L"[%02u:%02u:%02u] ", st.wHour, st.wMinute, st.wSecond);
    std::wstring line = std::wstring(ts) + utf8_to_wide(msg);
    g_app.log_lines.push_back(std::move(line));
    if (g_app.log_lines.size() > 250) {
        g_app.log_lines.erase(g_app.log_lines.begin());
    }
    if (g_app.log_edit && g_app.show_log) {
        std::wstring full;
        for (const auto& l : g_app.log_lines) {
            full += l;
            full += L"\r\n";
        }
        SetWindowTextW(g_app.log_edit, full.c_str());
        int len = GetWindowTextLengthW(g_app.log_edit);
        SendMessageW(g_app.log_edit, EM_SETSEL, len, len);
        SendMessageW(g_app.log_edit, EM_SCROLLCARET, 0, 0);
    }
}

void recreate_fonts() {
    auto del = [](HFONT& f) { if (f) { DeleteObject(f); f = nullptr; } };
    del(g_app.font_title);
    del(g_app.font_card);
    del(g_app.font_body);
    del(g_app.font_small);
    del(g_app.font_big);
    del(g_app.font_mono);

    auto mk = [](int pt, int weight, const wchar_t* face) {
        return CreateFontW(-MulDiv(pt, g_app.dpi, 96), 0, 0, 0, weight,
                           FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
    };
    g_app.font_title = mk(15, FW_BOLD, L"Segoe UI");
    g_app.font_card  = mk(9,  FW_BOLD, L"Segoe UI");
    g_app.font_body  = mk(10, FW_NORMAL, L"Segoe UI");
    g_app.font_small = mk(9,  FW_NORMAL, L"Segoe UI");
    g_app.font_big   = mk(18, FW_BOLD, L"Segoe UI");
    g_app.font_mono  = mk(8,  FW_NORMAL, L"Consolas");
}

void update_window_height() {
    if (!g_app.hwnd) return;
    RECT wr{};
    GetWindowRect(g_app.hwnd, &wr);
    RECT cr{};
    GetClientRect(g_app.hwnd, &cr);
    int frame_h = (wr.bottom - wr.top) - (cr.bottom - cr.top);
    int target_client_h = g_app.S(kBaseHeight + (g_app.show_log ? kLogHeight : 0));
    int target_client_w = g_app.S(kBaseWidth);
    int frame_w = (wr.right - wr.left) - (cr.right - cr.left);
    SetWindowPos(g_app.hwnd, nullptr, 0, 0, target_client_w + frame_w, target_client_h + frame_h,
                 SWP_NOMOVE | SWP_NOZORDER);
    if (g_app.log_edit) {
        if (g_app.show_log) {
            MoveWindow(g_app.log_edit, g_app.S(16), g_app.S(kBaseHeight + 4),
                       g_app.S(kBaseWidth - 32), g_app.S(kLogHeight - 16), TRUE);
            ShowWindow(g_app.log_edit, SW_SHOW);
            std::wstring full;
            for (const auto& l : g_app.log_lines) {
                full += l;
                full += L"\r\n";
            }
            SetWindowTextW(g_app.log_edit, full.c_str());
            int len = GetWindowTextLengthW(g_app.log_edit);
            SendMessageW(g_app.log_edit, EM_SETSEL, len, len);
            SendMessageW(g_app.log_edit, EM_SCROLLCARET, 0, 0);
        } else {
            ShowWindow(g_app.log_edit, SW_HIDE);
        }
    }
}

void set_ready_status() {
    if (!g_app.live.connected) {
        g_app.status_text = L"Mouse not detected — connect receiver or USB cable";
    } else if (g_app.live.asleep) {
        g_app.status_text = L"Mouse is asleep — move it and click Refresh";
    } else if (g_app.dirty) {
        g_app.status_text = L"Unsaved changes — click Apply (Ctrl+S)";
    } else if (g_app.live.battery.valid) {
        wchar_t buf[128];
        std::swprintf(buf, 128, L"Ready  \u00B7  %d DPI  \u00B7  %d Hz  \u00B7  %d%%%s",
                      g_app.draft.stages[g_app.draft.active_dpi_index].dpi,
                      g_app.draft.polling_hz,
                      g_app.live.battery.level,
                      g_app.live.battery.charging ? L" (Charging)" : L"");
        g_app.status_text = buf;
    } else {
        g_app.status_text = L"Ready";
    }
}

void do_refresh() {
    m410::MouseState st{};
    if (!g_app.loaded_once) {
        // Sensible default preview values before hardware responds.
        int defs[5] = { 400, 800, 1600, 3200, 6400 };
        COLORREF cols[5] = { RGB(0,0,255), RGB(0,255,0), RGB(255,255,0), RGB(255,128,0), RGB(255,0,0) };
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
        g_app.dirty = false;
        g_app.loaded_once = true;
        set_ready_status();
    } else if (res == m410::Status::Asleep) {
        g_app.live.connected = true;
        g_app.live.asleep = true;
        g_app.live.is_cable = st.is_cable;
        g_app.live.pid = st.pid;
        if (!g_app.loaded_once) g_app.draft = st;
        g_app.status_text = L"Mouse is asleep — move it and click Refresh";
    } else if (res == m410::Status::NotFound) {
        g_app.live.connected = false;
        if (!g_app.loaded_once) g_app.draft = st;
        g_app.status_text = L"M410 not found — plug in receiver or USB cable";
    } else {
        g_app.status_text = L"Could not read mouse (close LADM if open)";
    }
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
        if (!g_app.dirty) set_ready_status();
    } else if (res == m410::Status::Asleep) {
        g_app.live.connected = true;
        g_app.live.asleep = true;
    } else if (res == m410::Status::NotFound) {
        g_app.live.connected = false;
    }
    InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

void do_apply() {
    if (!g_app.live.connected || !g_app.live.has_raw_cfg) {
        g_app.status_text = L"Connect and wake the mouse first";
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
        g_app.dirty = false;
        g_app.status_text = L"Saved and verified on mouse!";
    } else if (res == m410::Status::Asleep) {
        g_app.status_text = L"Mouse asleep — move it and click Apply again";
    } else {
        g_app.status_text = L"Failed to save — close LADM if open";
    }
    InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

void round_rect_fill(HDC hdc, RECT rc, int radius, COLORREF fill, COLORREF border = CLR_INVALID, int bw = 1) {
    HBRUSH br = CreateSolidBrush(fill);
    HBRUSH old_br = static_cast<HBRUSH>(SelectObject(hdc, br));
    HPEN pen = (border == CLR_INVALID) ? static_cast<HPEN>(GetStockObject(NULL_PEN))
                                       : CreatePen(PS_SOLID, bw, border);
    HPEN old_pen = static_cast<HPEN>(SelectObject(hdc, pen));
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, radius * 2, radius * 2);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);
    DeleteObject(br);
    if (border != CLR_INVALID) DeleteObject(pen);
}

void draw_circle(HDC hdc, int cx, int cy, int r, COLORREF fill, COLORREF border = CLR_INVALID) {
    HBRUSH br = CreateSolidBrush(fill);
    HBRUSH old_br = static_cast<HBRUSH>(SelectObject(hdc, br));
    HPEN pen = (border == CLR_INVALID) ? static_cast<HPEN>(GetStockObject(NULL_PEN))
                                       : CreatePen(PS_SOLID, 1, border);
    HPEN old_pen = static_cast<HPEN>(SelectObject(hdc, pen));
    Ellipse(hdc, cx - r, cy - r, cx + r, cy + r);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);
    DeleteObject(br);
    if (border != CLR_INVALID) DeleteObject(pen);
}

void draw_text(HDC hdc, const wchar_t* text, RECT rc, HFONT font, COLORREF color, UINT fmt) {
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, color);
    HFONT old = static_cast<HFONT>(SelectObject(hdc, font));
    DrawTextW(hdc, text, -1, &rc, fmt | DT_NOPREFIX);
    SelectObject(hdc, old);
}

bool is_hover(ControlKind k, int idx) {
    return g_app.hover_kind == k && g_app.hover_index == idx;
}

void add_hit(ControlKind k, int idx, RECT rc) {
    g_app.hits.push_back({ k, idx, rc });
}

void draw_pill_button(HDC hdc, RECT rc, const wchar_t* label, ControlKind kind, int idx,
                      bool active, bool accent_primary = false, COLORREF dot_color = CLR_INVALID) {
    bool hov = is_hover(kind, idx);
    COLORREF bg = active ? (hov ? kAccentHover : kAccent)
                : accent_primary ? (hov ? kAccentHover : kAccent)
                : (hov ? kControlHover : kControlBg);
    COLORREF bd = active || accent_primary ? bg : kCardBorder;
    round_rect_fill(hdc, rc, g_app.S(7), bg, bd, 1);

    RECT tr = rc;
    if (dot_color != CLR_INVALID) {
        int r = g_app.S(4);
        draw_circle(hdc, rc.left + g_app.S(11), (rc.top + rc.bottom) / 2, r, dot_color,
                    active ? RGB(255, 255, 255) : kCardBorder);
        tr.left += g_app.S(16);
    }
    draw_text(hdc, label, tr, g_app.font_small,
              (active || accent_primary) ? RGB(255, 255, 255) : kText,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    add_hit(kind, idx, rc);
}

void draw_slider(HDC hdc, RECT rc, int min_v, int max_v, int val, ControlKind kind, int idx) {
    int cy = (rc.top + rc.bottom) / 2;
    int pad = g_app.S(8);
    int left = rc.left + pad;
    int right = rc.right - pad;
    int track_h = g_app.S(5);
    double t = (max_v > min_v) ? std::clamp(double(val - min_v) / double(max_v - min_v), 0.0, 1.0) : 0.0;
    int thumb_x = left + static_cast<int>(std::round(t * (right - left)));

    RECT track{ left, cy - track_h / 2, right, cy + (track_h - track_h / 2) };
    round_rect_fill(hdc, track, track_h / 2, kTrackBg);

    if (thumb_x > left) {
        RECT fill{ left, track.top, thumb_x, track.bottom };
        round_rect_fill(hdc, fill, track_h / 2, kAccent);
    }
    bool hov = is_hover(kind, idx) || (g_app.dragging && g_app.drag_kind == kind && g_app.drag_index == idx);
    draw_circle(hdc, thumb_x, cy, g_app.S(hov ? 8 : 7), RGB(255, 255, 255), kAccent);
    add_hit(kind, idx, rc);
}

void update_slider_from_x(ControlKind kind, int idx, RECT rc, int x) {
    int pad = g_app.S(8);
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
            set_ready_status();
        }
    } else if (kind == ControlKind::SliderBright) {
        int v = static_cast<int>(std::round(t * 4.0));
        if (g_app.draft.led.brightness != v) {
            g_app.draft.led.brightness = v;
            g_app.dirty = true;
            set_ready_status();
        }
    } else if (kind == ControlKind::SliderSpeed) {
        int v = static_cast<int>(std::round(t * 4.0));
        if (g_app.draft.led.speed != v) {
            g_app.draft.led.speed = v;
            g_app.dirty = true;
            set_ready_status();
        }
    }
}

void pick_color(uint8_t& r, uint8_t& g, uint8_t& b) {
    CHOOSECOLORW cc{};
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = g_app.hwnd;
    cc.lpCustColors = g_app.custom_colors;
    cc.rgbResult = RGB(r, g, b);
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (ChooseColorW(&cc)) {
        r = GetRValue(cc.rgbResult);
        g = GetGValue(cc.rgbResult);
        b = GetBValue(cc.rgbResult);
        g_app.dirty = true;
        set_ready_status();
        InvalidateRect(g_app.hwnd, nullptr, FALSE);
    }
}

void paint(HDC hdc_out) {
    RECT client{};
    GetClientRect(g_app.hwnd, &client);
    int W = client.right;
    int H = client.bottom;
    if (W <= 0 || H <= 0) return;

    HDC mem = CreateCompatibleDC(hdc_out);
    HBITMAP bmp = CreateCompatibleBitmap(hdc_out, W, H);
    HBITMAP old_bmp = static_cast<HBITMAP>(SelectObject(mem, bmp));

    HBRUSH bg_br = CreateSolidBrush(kBg);
    FillRect(mem, &client, bg_br);
    DeleteObject(bg_br);

    g_app.hits.clear();

    const int S_pad = g_app.S(16);
    const int card_w = W - S_pad * 2;
    const int r_card = g_app.S(12);

    // ---- Header Bar ----
    draw_circle(mem, S_pad + g_app.S(8), g_app.S(27), g_app.S(6),
                g_app.live.connected ? (g_app.live.asleep ? kAmber : kGreen) : kRed);
    draw_text(mem, L"Legion M410", { S_pad + g_app.S(22), g_app.S(12), g_app.S(260), g_app.S(42) },
              g_app.font_title, kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    RECT btn_refresh{ W - S_pad - g_app.S(68), g_app.S(15), W - S_pad, g_app.S(39) };
    draw_pill_button(mem, btn_refresh, L"Refresh", ControlKind::BtnRefresh, 0, false);

    RECT btn_log{ btn_refresh.left - g_app.S(52), g_app.S(15), btn_refresh.left - g_app.S(6), g_app.S(39) };
    draw_pill_button(mem, btn_log, L"Log", ControlKind::BtnLog, 0, g_app.show_log);

    // ---- Card 1: DEVICE ----
    int y = g_app.S(52);
    RECT c1{ S_pad, y, S_pad + card_w, y + g_app.S(96) };
    round_rect_fill(mem, c1, r_card, kCard, kCardBorder, 1);

    draw_text(mem, L"DEVICE", { c1.left + g_app.S(16), c1.top + g_app.S(12), c1.left + g_app.S(120), c1.top + g_app.S(30) },
              g_app.font_card, kMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    const wchar_t* conn_label = !g_app.live.connected ? L"Disconnected"
                              : g_app.live.asleep ? L"Asleep"
                              : g_app.live.is_cable ? L"USB Cable"
                              : L"2.4 GHz Receiver";
    COLORREF conn_col = !g_app.live.connected ? kRed : (g_app.live.asleep ? kAmber : kGreen);
    wchar_t meta[64];
    if (g_app.live.fw_version) {
        std::swprintf(meta, 64, L"%s  \u00B7  FW v%u.%02u", conn_label,
                      (g_app.live.fw_version >> 8) & 0xFF, g_app.live.fw_version & 0xFF);
    } else {
        std::swprintf(meta, 64, L"%s", conn_label);
    }
    draw_text(mem, meta, { c1.left + g_app.S(120), c1.top + g_app.S(12), c1.right - g_app.S(16), c1.top + g_app.S(30) },
              g_app.font_small, conn_col, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    // Battery display + bar + Apply button
    wchar_t bat_str[32];
    if (g_app.live.battery.valid) {
        std::swprintf(bat_str, 32, L"%d%%%s", g_app.live.battery.level,
                      g_app.live.battery.charging ? L" \u26A1" : L"");
    } else {
        std::swprintf(bat_str, 32, L"\u2014");
    }
    COLORREF bat_col = !g_app.live.battery.valid ? kMuted
                     : g_app.live.battery.charging ? kGreen
                     : g_app.live.battery.level <= 20 ? kRed
                     : g_app.live.battery.level <= 35 ? kAmber : kText;
    draw_text(mem, bat_str, { c1.left + g_app.S(16), c1.top + g_app.S(38), c1.left + g_app.S(110), c1.top + g_app.S(76) },
              g_app.font_big, bat_col, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    int bar_left = c1.left + g_app.S(16);
    int bar_right = c1.right - g_app.S(114);
    RECT bat_track{ bar_left, c1.top + g_app.S(76), bar_right, c1.top + g_app.S(82) };
    round_rect_fill(mem, bat_track, g_app.S(3), kTrackBg);
    if (g_app.live.battery.valid && g_app.live.battery.level > 0) {
        int fw = static_cast<int>((bat_track.right - bat_track.left) * std::clamp(g_app.live.battery.level, 0, 100) / 100.0);
        if (fw > 0) {
            RECT bf{ bat_track.left, bat_track.top, bat_track.left + fw, bat_track.bottom };
            round_rect_fill(mem, bf, g_app.S(3), g_app.live.battery.charging ? kGreen : (g_app.live.battery.level <= 20 ? kRed : kAccent));
        }
    }

    RECT btn_apply{ c1.right - g_app.S(98), c1.top + g_app.S(46), c1.right - g_app.S(16), c1.top + g_app.S(80) };
    draw_pill_button(mem, btn_apply, g_app.dirty ? L"Apply *" : L"Apply",
                     ControlKind::BtnApply, 0, false, g_app.dirty);

    // ---- Card 2: ACTIVE DPI STAGE ----
    y = c1.bottom + g_app.S(10);
    RECT c2{ S_pad, y, S_pad + card_w, y + g_app.S(76) };
    round_rect_fill(mem, c2, r_card, kCard, kCardBorder, 1);
    draw_text(mem, L"ACTIVE DPI STAGE", { c2.left + g_app.S(16), c2.top + g_app.S(10), c2.right - g_app.S(16), c2.top + g_app.S(26) },
              g_app.font_card, kMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    int gap = g_app.S(6);
    int inner_w = card_w - g_app.S(32);
    int pill_w = (inner_w - gap * 4) / 5;
    for (int i = 0; i < 5; ++i) {
        int px = c2.left + g_app.S(16) + i * (pill_w + gap);
        RECT pr{ px, c2.top + g_app.S(34), px + pill_w, c2.top + g_app.S(64) };
        wchar_t lbl[16];
        std::swprintf(lbl, 16, L"%d", g_app.draft.stages[i].dpi);
        COLORREF dc = RGB(g_app.draft.stages[i].r, g_app.draft.stages[i].g, g_app.draft.stages[i].b);
        draw_pill_button(mem, pr, lbl, ControlKind::BtnActiveStage, i, g_app.draft.active_dpi_index == i, false, dc);
    }

    // ---- Card 3: DPI STAGES ----
    y = c2.bottom + g_app.S(10);
    RECT c3{ S_pad, y, S_pad + card_w, y + g_app.S(190) };
    round_rect_fill(mem, c3, r_card, kCard, kCardBorder, 1);
    draw_text(mem, L"DPI STAGES", { c3.left + g_app.S(16), c3.top + g_app.S(10), c3.left + g_app.S(160), c3.top + g_app.S(26) },
              g_app.font_card, kMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_text(mem, L"100 \u2013 16,000 DPI", { c3.left + g_app.S(160), c3.top + g_app.S(10), c3.right - g_app.S(16), c3.top + g_app.S(26) },
              g_app.font_small, kMuted, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    int row_y = c3.top + g_app.S(32);
    int row_h = g_app.S(30);
    for (int i = 0; i < 5; ++i) {
        wchar_t slbl[8];
        std::swprintf(slbl, 8, L"S%d", i + 1);
        draw_text(mem, slbl, { c3.left + g_app.S(16), row_y, c3.left + g_app.S(42), row_y + row_h },
                  g_app.font_body, (g_app.draft.active_dpi_index == i) ? kAccent : kMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        RECT s_rc{ c3.left + g_app.S(44), row_y + g_app.S(3), c3.right - g_app.S(106), row_y + row_h - g_app.S(3) };
        draw_slider(mem, s_rc, g_app.draft.dpi_min, g_app.draft.dpi_max, g_app.draft.stages[i].dpi, ControlKind::SliderDpi, i);

        wchar_t vstr[16];
        std::swprintf(vstr, 16, L"%d", g_app.draft.stages[i].dpi);
        draw_text(mem, vstr, { c3.right - g_app.S(100), row_y, c3.right - g_app.S(48), row_y + row_h },
                  g_app.font_body, kText, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        RECT sw{ c3.right - g_app.S(38), row_y + g_app.S(5), c3.right - g_app.S(18), row_y + row_h - g_app.S(5) };
        COLORREF sc = RGB(g_app.draft.stages[i].r, g_app.draft.stages[i].g, g_app.draft.stages[i].b);
        round_rect_fill(mem, sw, g_app.S(5), sc, is_hover(ControlKind::SwatchDpi, i) ? RGB(255, 255, 255) : kCardBorder, 1);
        add_hit(ControlKind::SwatchDpi, i, sw);

        row_y += row_h;
    }

    // ---- Card 4: POLLING RATE ----
    y = c3.bottom + g_app.S(10);
    RECT c4{ S_pad, y, S_pad + card_w, y + g_app.S(70) };
    round_rect_fill(mem, c4, r_card, kCard, kCardBorder, 1);
    draw_text(mem, L"POLLING RATE", { c4.left + g_app.S(16), c4.top + g_app.S(10), c4.right - g_app.S(16), c4.top + g_app.S(26) },
              g_app.font_card, kMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    int pw4 = (inner_w - gap * 3) / 4;
    for (int i = 0; i < 4; ++i) {
        int px = c4.left + g_app.S(16) + i * (pw4 + gap);
        RECT pr{ px, c4.top + g_app.S(32), px + pw4, c4.top + g_app.S(58) };
        wchar_t lbl[16];
        std::swprintf(lbl, 16, L"%d Hz", kPollRates[i]);
        draw_pill_button(mem, pr, lbl, ControlKind::BtnPollRate, i, g_app.draft.polling_hz == kPollRates[i]);
    }

    // ---- Card 5: RGB LIGHTING ----
    y = c4.bottom + g_app.S(10);
    RECT c5{ S_pad, y, S_pad + card_w, y + g_app.S(152) };
    round_rect_fill(mem, c5, r_card, kCard, kCardBorder, 1);
    draw_text(mem, L"RGB LIGHTING", { c5.left + g_app.S(16), c5.top + g_app.S(10), c5.right - g_app.S(16), c5.top + g_app.S(26) },
              g_app.font_card, kMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    int pw6 = (inner_w - gap * 5) / 6;
    for (int i = 0; i < 6; ++i) {
        int px = c5.left + g_app.S(16) + i * (pw6 + gap);
        RECT pr{ px, c5.top + g_app.S(32), px + pw6, c5.top + g_app.S(56) };
        draw_pill_button(mem, pr, kLedModeNames[i], ControlKind::BtnLedMode, i, g_app.draft.led.effect == i);
    }

    // Brightness slider
    int ly = c5.top + g_app.S(64);
    draw_text(mem, L"Brightness", { c5.left + g_app.S(16), ly, c5.left + g_app.S(92), ly + g_app.S(24) },
              g_app.font_small, kMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_slider(mem, { c5.left + g_app.S(94), ly, c5.right - g_app.S(44), ly + g_app.S(24) },
                0, 4, g_app.draft.led.brightness, ControlKind::SliderBright, 0);
    wchar_t bval[8];
    std::swprintf(bval, 8, L"%d/4", g_app.draft.led.brightness);
    draw_text(mem, bval, { c5.right - g_app.S(42), ly, c5.right - g_app.S(16), ly + g_app.S(24) },
              g_app.font_small, kText, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    // Speed slider
    ly += g_app.S(28);
    draw_text(mem, L"Speed", { c5.left + g_app.S(16), ly, c5.left + g_app.S(92), ly + g_app.S(24) },
              g_app.font_small, kMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_slider(mem, { c5.left + g_app.S(94), ly, c5.right - g_app.S(44), ly + g_app.S(24) },
                0, 4, g_app.draft.led.speed, ControlKind::SliderSpeed, 0);
    wchar_t sval[8];
    std::swprintf(sval, 8, L"%d/4", g_app.draft.led.speed);
    draw_text(mem, sval, { c5.right - g_app.S(42), ly, c5.right - g_app.S(16), ly + g_app.S(24) },
              g_app.font_small, kText, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    // Rainbow / Direction / Color swatch
    ly += g_app.S(30);
    RECT btn_rb{ c5.left + g_app.S(16), ly, c5.left + g_app.S(112), ly + g_app.S(24) };
    draw_pill_button(mem, btn_rb, L"Rainbow", ControlKind::BtnRainbow, 0, g_app.draft.led.rainbow);

    RECT btn_dir{ btn_rb.right + g_app.S(8), ly, btn_rb.right + g_app.S(104), ly + g_app.S(24) };
    draw_pill_button(mem, btn_dir, g_app.draft.led.direction ? L"Dir: Rev" : L"Dir: Fwd",
                     ControlKind::BtnDirection, 0, g_app.draft.led.direction != 0);

    draw_text(mem, L"Color", { c5.right - g_app.S(88), ly, c5.right - g_app.S(44), ly + g_app.S(24) },
              g_app.font_small, kMuted, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    RECT lsw{ c5.right - g_app.S(38), ly + g_app.S(2), c5.right - g_app.S(18), ly + g_app.S(22) };
    COLORREF lc = RGB(g_app.draft.led.r, g_app.draft.led.g, g_app.draft.led.b);
    round_rect_fill(mem, lsw, g_app.S(5), lc, is_hover(ControlKind::SwatchLed, 0) ? RGB(255, 255, 255) : kCardBorder, 1);
    add_hit(ControlKind::SwatchLed, 0, lsw);

    // ---- Status Bar ----
    RECT sr{ S_pad + g_app.S(2), c5.bottom + g_app.S(6), W - S_pad, c5.bottom + g_app.S(28) };
    draw_text(mem, g_app.status_text.c_str(), sr, g_app.font_small,
              g_app.dirty ? kAmber : kMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    BitBlt(hdc_out, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old_bmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

const HitItem* hit_test(int x, int y) {
    POINT pt{ x, y };
    for (auto it = g_app.hits.rbegin(); it != g_app.hits.rend(); ++it) {
        if (PtInRect(&it->rc, pt)) return &(*it);
    }
    return nullptr;
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            g_app.hwnd = hwnd;
            g_app.dpi = GetDpiForWindow(hwnd);
            if (g_app.dpi <= 0) g_app.dpi = 96;
            recreate_fonts();
            g_app.brush_log_bg = CreateSolidBrush(RGB(18, 19, 25));

            BOOL dark = TRUE;
            DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));

            g_app.log_edit = CreateWindowExW(
                0, L"EDIT", L"",
                WS_CHILD | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
                0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kLogEditId)),
                GetModuleHandleW(nullptr), nullptr);
            SendMessageW(g_app.log_edit, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font_mono), TRUE);

            g_app.client.set_logger([](const std::string& m) { append_log(m); });
            SetTimer(hwnd, kTimerInit, 60, nullptr);
            SetTimer(hwnd, kTimerBattery, 30000, nullptr);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT: {
            if (reinterpret_cast<HWND>(lp) == g_app.log_edit) {
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetTextColor(hdc, RGB(180, 200, 230));
                SetBkColor(hdc, RGB(18, 19, 25));
                return reinterpret_cast<LRESULT>(g_app.brush_log_bg);
            }
            break;
        }
        case WM_TIMER: {
            if (wp == kTimerInit) {
                KillTimer(hwnd, kTimerInit);
                do_refresh();
            } else if (wp == kTimerBattery) {
                do_battery_poll();
            }
            return 0;
        }
        case WM_KEYDOWN: {
            if (wp == VK_F5) { do_refresh(); return 0; }
            if (wp == 'S' && (GetKeyState(VK_CONTROL) & 0x8000)) { do_apply(); return 0; }
            break;
        }
        case WM_MOUSEMOVE: {
            int x = GET_X_LPARAM(lp);
            int y = GET_Y_LPARAM(lp);
            if (g_app.dragging) {
                update_slider_from_x(g_app.drag_kind, g_app.drag_index, g_app.drag_rect, x);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            auto* hit = hit_test(x, y);
            ControlKind nk = hit ? hit->kind : ControlKind::None;
            int ni = hit ? hit->index : -1;
            if (nk != g_app.hover_kind || ni != g_app.hover_index) {
                g_app.hover_kind = nk;
                g_app.hover_index = ni;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            SetCursor(LoadCursorW(nullptr, hit ? IDC_HAND : IDC_ARROW));
            return 0;
        }
        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(lp);
            int y = GET_Y_LPARAM(lp);
            auto* hit = hit_test(x, y);
            if (!hit) return 0;

            switch (hit->kind) {
                case ControlKind::BtnRefresh:
                    do_refresh();
                    break;
                case ControlKind::BtnLog:
                    g_app.show_log = !g_app.show_log;
                    update_window_height();
                    InvalidateRect(hwnd, nullptr, FALSE);
                    break;
                case ControlKind::BtnApply:
                    do_apply();
                    break;
                case ControlKind::BtnActiveStage:
                    g_app.draft.active_dpi_index = hit->index;
                    g_app.dirty = true;
                    set_ready_status();
                    InvalidateRect(hwnd, nullptr, FALSE);
                    break;
                case ControlKind::BtnPollRate:
                    g_app.draft.polling_hz = kPollRates[hit->index];
                    g_app.dirty = true;
                    set_ready_status();
                    InvalidateRect(hwnd, nullptr, FALSE);
                    break;
                case ControlKind::BtnLedMode:
                    g_app.draft.led.effect = hit->index;
                    g_app.dirty = true;
                    set_ready_status();
                    InvalidateRect(hwnd, nullptr, FALSE);
                    break;
                case ControlKind::BtnRainbow:
                    g_app.draft.led.rainbow = !g_app.draft.led.rainbow;
                    g_app.dirty = true;
                    set_ready_status();
                    InvalidateRect(hwnd, nullptr, FALSE);
                    break;
                case ControlKind::BtnDirection:
                    g_app.draft.led.direction = g_app.draft.led.direction ? 0 : 1;
                    g_app.dirty = true;
                    set_ready_status();
                    InvalidateRect(hwnd, nullptr, FALSE);
                    break;
                case ControlKind::SwatchDpi:
                    pick_color(g_app.draft.stages[hit->index].r,
                               g_app.draft.stages[hit->index].g,
                               g_app.draft.stages[hit->index].b);
                    break;
                case ControlKind::SwatchLed:
                    pick_color(g_app.draft.led.r, g_app.draft.led.g, g_app.draft.led.b);
                    break;
                case ControlKind::SliderDpi:
                case ControlKind::SliderBright:
                case ControlKind::SliderSpeed:
                    g_app.dragging = true;
                    g_app.drag_kind = hit->kind;
                    g_app.drag_index = hit->index;
                    g_app.drag_rect = hit->rc;
                    SetCapture(hwnd);
                    update_slider_from_x(hit->kind, hit->index, hit->rc, x);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    break;
                default:
                    break;
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            if (g_app.dragging) {
                g_app.dragging = false;
                ReleaseCapture();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            paint(hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DESTROY:
            KillTimer(hwnd, kTimerBattery);
            if (g_app.brush_log_bg) DeleteObject(g_app.brush_log_bg);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nShow) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"LegionM410ControlClass";
    RegisterClassExW(&wc);

    HDC screen = GetDC(nullptr);
    int dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(nullptr, screen);
    if (dpi <= 0) dpi = 96;

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rc{ 0, 0, MulDiv(kBaseWidth, dpi, 96), MulDiv(kBaseHeight, dpi, 96) };
    AdjustWindowRectEx(&rc, style, FALSE, 0);

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"Legion M410",
        style, CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;

    ShowWindow(hwnd, nShow);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

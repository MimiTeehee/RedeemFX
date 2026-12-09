#include "plugin_ui.h"
#include "live_captions.h"
#include "obs_executor.h"
#include "obs_min_api.h"
#include "win_util.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <objidl.h>
#include <shellapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace Gdiplus {
using std::max;
using std::min;
} // namespace Gdiplus
#pragma warning(push)
#pragma warning(disable : 4458)
#include <gdiplus.h>
#pragma warning(pop)

namespace trfx {

namespace {

constexpr UINT WM_TRFX_SYNC = WM_APP + 42;

// Official Apple iOS Dark Mode Human Interface Guidelines Color System
using Gdiplus::Color;

const Color HIG_BG            (255, 0x00, 0x00, 0x00); // systemGroupedBackground
const Color HIG_SECONDARY_BG  (255, 0x1C, 0x1C, 0x1E); // secondarySystemGroupedBackground (cards & sidebar)
const Color HIG_TERTIARY_BG   (255, 0x2C, 0x2C, 0x2E); // tertiarySystemGroupedBackground (fields & popovers)
const Color HIG_TERTIARY_DN   (255, 0x3A, 0x3A, 0x3C); // systemGray4
const Color HIG_SEPARATOR     (255, 0x38, 0x38, 0x3A); // opaque separator
const Color HIG_LABEL         (255, 0xFF, 0xFF, 0xFF); // label
const Color HIG_SECONDARY_LBL (255, 0x98, 0x98, 0x9F); // secondaryLabel (rgba 235,235,245,0.6)
const Color HIG_TERTIARY_LBL  (255, 0x5A, 0x5A, 0x5E); // tertiaryLabel

// Single unified system accent (Apple systemBlue) + semantic status/destructive colors
const Color HIG_BLUE          (255, 0x0A, 0x84, 0xFF); // systemBlue
const Color HIG_BLUE_DN       (255, 0x00, 0x66, 0xD6);
const Color HIG_BLUE_TINT     ( 42, 0x0A, 0x84, 0xFF); // iOS .tinted button fill
const Color HIG_BLUE_TINT_DN  ( 72, 0x0A, 0x84, 0xFF);
const Color HIG_GREEN         (255, 0x30, 0xD1, 0x58); // systemGreen (switches & connected dot)
const Color HIG_ORANGE        (255, 0xFF, 0x9F, 0x0A); // systemOrange (pending dot)
const Color HIG_RED           (255, 0xFF, 0x45, 0x3A); // systemRed (destructive)
const Color HIG_RED_TINT      ( 40, 0xFF, 0x45, 0x3A);
const Color HIG_RED_TINT_DN   ( 70, 0xFF, 0x45, 0x3A);
const Color HIG_SEG_THUMB     (255, 0x63, 0x63, 0x66); // systemGray2 (iOS UISegmentedControl active thumb)
const Color HIG_SWITCH_OFF    (255, 0x39, 0x39, 0x3D); // iOS UISwitch off track

constexpr COLORREF CREF_BG      = RGB(0x00, 0x00, 0x00);
constexpr COLORREF CREF_CARD    = RGB(0x1C, 0x1C, 0x1E);
constexpr COLORREF CREF_FIELD   = RGB(0x2C, 0x2C, 0x2E);
constexpr COLORREF CREF_LABEL   = RGB(0xFF, 0xFF, 0xFF);
constexpr COLORREF CREF_LOG_TXT = RGB(0xD1, 0xD1, 0xD6);

constexpr int WIN_W = 860;
constexpr int WIN_H = 694;
constexpr int SIDEBAR_W = 232;

enum ActivePage : int {
    PAGE_RULE    = 0,
    PAGE_REWARDS = 1,
    PAGE_SETUP   = 2
};

enum ControlIds : int {
    // Sidebar
    IDC_RULES_LIST       = 1001,
    IDC_BTN_ADD_RULE     = 1002,
    IDC_NAV_REWARDS      = 1003,
    IDC_NAV_SETUP        = 1004,

    // Page 0: Rule Editor
    IDC_TOG_ENABLED      = 1101,
    IDC_EDT_REWARD       = 1102,
    IDC_BTN_PICK_REWARD  = 1103,
    IDC_BTN_CREATE_ONE   = 1104,
    IDC_EDT_COST         = 1105,
    IDC_EDT_BITS         = 1132,
    IDC_TOG_REQ_INPUT    = 1106,

    IDC_TOG_ALL_SCENES   = 1107,
    IDC_PKR_SOURCE       = 1108,
    IDC_PKR_FILTER       = 1109,
    IDC_SEG_MODE         = 1110,
    IDC_EDT_DURATION     = 1111,

    // Laser Eyes adaptive controls
    IDC_SEG_LASER_GAIN   = 1112,
    IDC_PKR_LASER_AUDIO  = 1113,

    // W Speed / Phonk / Generic adaptive controls
    IDC_PKR_SOUND_CLIP   = 1114,
    IDC_PKR_TEXT_SRC     = 1115,
    IDC_EDT_TEXT_TMPL    = 1116,
    IDC_TOG_MOBILE_BARS  = 1122,

    // Audio Wobble, Octave Pitch, Bounce & Emote Rain adaptive controls
    IDC_SEG_WOBBLE_STYLE = 1123,
    IDC_EDT_WOBBLE_RATE  = 1124,
    IDC_EDT_WOBBLE_DEPTH = 1127,
    IDC_SEG_OCTAVE_DIR   = 1128,
    IDC_SEG_BOUNCE_STYLE = 1125,
    IDC_EDT_BOUNCE_SPD   = 1126,
    IDC_EDT_RAIN_COUNT   = 1129,
    IDC_EDT_RAIN_SIZE    = 1130,
    IDC_PKR_BOSS_MIC        = 1131,
    IDC_EDT_PITCH_SEMITONES = 1134,
    IDC_EDT_BITRATE_KBPS    = 1133,
    IDC_EDT_MAX_QUEUE       = 1135,
    IDC_EDT_COOLDOWN_SEC    = 1136,

    // Rule Editor bottom bar
    IDC_BTN_SAVE_RULE    = 1117,
    IDC_BTN_TEST_RULE    = 1118,
    IDC_BTN_DUP_RULE     = 1119,
    IDC_BTN_GEN_ASSETS   = 1120,
    IDC_BTN_DEL_RULE     = 1121,

    // Page 1: All Twitch Rewards
    IDC_TWITCH_LIST      = 1201,
    IDC_BTN_REFRESH_RW   = 1202,
    IDC_BTN_MAP_REWARD   = 1203,
    IDC_BTN_CREATE_ALL   = 1204,

    // Page 2: Setup
    IDC_EDT_CLIENT_ID    = 1301,
    IDC_BTN_DEVCONSOLE   = 1302,
    IDC_BTN_CONNECT      = 1303,
    IDC_BTN_RECONNECT    = 1304,
    IDC_BTN_DISCONNECT   = 1305,
    IDC_TOG_AUTOCONN     = 1306,
    IDC_LOG_BOX          = 1307
};

// Global UI state
std::mutex g_ui_mu;
UiCallbacks g_cb;
HWND g_hwnd = nullptr;
bool g_class_registered = false;
bool g_popup_registered = false;
ULONG_PTR g_gdiplus_token = 0;

HFONT g_font_edit = nullptr;
HFONT g_font_mono = nullptr;
HBRUSH g_br_bg    = nullptr;
HBRUSH g_br_card  = nullptr;
HBRUSH g_br_field = nullptr;

std::string g_status_text = "Not Connected";
bool g_connected = false;
std::deque<std::string> g_log_lines;
std::vector<TwitchRewardInfo> g_rewards_cache;
PluginConfig g_local_cfg;

ActivePage g_active_page = PAGE_RULE;
int g_selected_rule = -1;

// Live editor state
bool        g_ed_enabled         = true;
bool        g_ed_req_input       = false;
bool        g_ed_all_scenes      = true;
std::string g_ed_source;
std::string g_ed_filter;
TriggerMode g_ed_mode            = TriggerMode::TimedBurst;
bool        g_ed_laser_full_gain = false;
std::string g_ed_laser_audio;
std::string g_ed_sound_clip;
std::string g_ed_text_source;
std::string g_ed_boss_mic;
bool        g_ed_mobile_bars     = true;
bool        g_ed_wobble_chaotic  = false;
bool        g_ed_octave_down     = false;
bool        g_ed_bounce_throw    = false;
bool        g_ed_auto_connect    = true;

// Dynamic y-positions for Rule Editor cards (so layout adapts seamlessly)
int g_y_trigger_row = 250;
int g_y_queue_row   = 296;
int g_y_card3       = 334;

ObsSourceLists g_cached_sources;
std::vector<std::string> g_cached_filters;

// -----------------------------------------------------------------------------
// String & GDI+ Helpers
// -----------------------------------------------------------------------------

static std::string get_ctrl_text(HWND parent, int id) {
    HWND h = GetDlgItem(parent, id);
    if (!h) return "";
    int len = GetWindowTextLengthW(h);
    if (len <= 0) return "";
    std::wstring buf(static_cast<size_t>(len + 1), L'\0');
    GetWindowTextW(h, buf.data(), len + 1);
    buf.resize(static_cast<size_t>(len));
    return wide_to_utf8(buf);
}

static void set_ctrl_text(HWND parent, int id, const std::string &s) {
    HWND h = GetDlgItem(parent, id);
    if (!h) return;
    std::wstring w = utf8_to_wide(s);
    SetWindowTextW(h, w.c_str());
}

static void add_round_rect(Gdiplus::GraphicsPath &path, float x, float y, float w, float h, float r) {
    float rr = (std::min)(r, (std::min)(w, h) * 0.5f);
    float d = rr * 2.0f;
    if (rr <= 0.1f) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

static void fill_round_rect(Gdiplus::Graphics &g, float x, float y, float w, float h, float r, Color fill, Color border = Color(0, 0, 0, 0), float bw = 1.0f) {
    Gdiplus::GraphicsPath path;
    add_round_rect(path, x, y, w, h, r);
    if (fill.GetA() > 0) {
        Gdiplus::SolidBrush br(fill);
        g.FillPath(&br, &path);
    }
    if (border.GetA() > 0 && bw > 0.0f) {
        Gdiplus::Pen pen(border, bw);
        g.DrawPath(&pen, &path);
    }
}

static void setup_hq(Gdiplus::Graphics &g) {
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    g.SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
}

static void draw_text_gp(
    Gdiplus::Graphics &g,
    const std::wstring &txt,
    float x, float y, float w, float h,
    float font_px,
    Gdiplus::FontStyle style,
    Color col,
    Gdiplus::StringAlignment h_align = Gdiplus::StringAlignmentNear,
    Gdiplus::StringAlignment v_align = Gdiplus::StringAlignmentCenter,
    bool ellipsis = true
) {
    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font font(&ff, font_px, style, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush br(col);
    Gdiplus::StringFormat fmt;
    fmt.SetAlignment(h_align);
    fmt.SetLineAlignment(v_align);
    fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    if (ellipsis) {
        fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    }
    g.DrawString(txt.c_str(), -1, &font, Gdiplus::RectF(x, y, w, h), &fmt, &br);
}

static void draw_chevron_updown(Gdiplus::Graphics &g, float cx, float cy, Color col) {
    Gdiplus::Pen pen(col, 1.5f);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    Gdiplus::PointF up[3] = {
        { cx - 3.4f, cy - 2.2f },
        { cx,        cy - 5.4f },
        { cx + 3.4f, cy - 2.2f }
    };
    Gdiplus::PointF dn[3] = {
        { cx - 3.4f, cy + 2.2f },
        { cx,        cy + 5.4f },
        { cx + 3.4f, cy + 2.2f }
    };
    g.DrawLines(&pen, up, 3);
    g.DrawLines(&pen, dn, 3);
}

static void draw_checkmark(Gdiplus::Graphics &g, float cx, float cy, Color col) {
    Gdiplus::Pen pen(col, 1.9f);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    Gdiplus::PointF pts[3] = {
        { cx - 4.4f, cy + 0.2f },
        { cx - 1.1f, cy + 3.4f },
        { cx + 4.7f, cy - 3.4f }
    };
    g.DrawLines(&pen, pts, 3);
}

// -----------------------------------------------------------------------------
// Custom Antialiased iOS Dark Popover Picker
// -----------------------------------------------------------------------------

struct PickerPopupState {
    std::vector<std::string> items;
    std::string current;
    bool allow_none = true;
    int hover_idx = -1;
    int scroll_top = 0;
    int visible_rows = 0;
    std::function<void(const std::string &)> on_pick;
};

static PickerPopupState *g_active_popup = nullptr;
static HWND g_popup_hwnd = nullptr;
constexpr int POPUP_ROW_H = 34;
constexpr int POPUP_PAD   = 6;

static LRESULT CALLBACK picker_popup_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            int w = rc.right - rc.left;
            int h = rc.bottom - rc.top;

            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
            HGDIOBJ oldB = SelectObject(mem, bmp);

            {
                Gdiplus::Graphics g(mem);
                setup_hq(g);
                g.Clear(HIG_TERTIARY_BG);
                fill_round_rect(g, 0.5f, 0.5f, static_cast<float>(w) - 1.0f, static_cast<float>(h) - 1.0f, 11.0f, HIG_TERTIARY_BG, Color(255, 0x48, 0x48, 0x4A), 1.0f);

                if (g_active_popup) {
                    int total = static_cast<int>(g_active_popup->items.size());
                    for (int i = 0; i < g_active_popup->visible_rows; ++i) {
                        int idx = g_active_popup->scroll_top + i;
                        if (idx >= total) break;
                        float ry = static_cast<float>(POPUP_PAD + i * POPUP_ROW_H);
                        bool hovered = (idx == g_active_popup->hover_idx);
                        const std::string &val = g_active_popup->items[static_cast<size_t>(idx)];
                        bool is_none = (g_active_popup->allow_none && idx == 0);
                        bool selected = is_none ? g_active_popup->current.empty() : (val == g_active_popup->current);

                        if (hovered) {
                            fill_round_rect(g, 6.0f, ry + 1.0f, static_cast<float>(w) - 12.0f, static_cast<float>(POPUP_ROW_H) - 2.0f, 7.0f, HIG_BLUE);
                        }

                        std::wstring label = is_none ? L"None" : utf8_to_wide(val);
                        Color txt_col = hovered ? HIG_LABEL : (is_none ? HIG_SECONDARY_LBL : HIG_LABEL);
                        draw_text_gp(
                            g, label,
                            28.0f, ry, static_cast<float>(w) - 40.0f, static_cast<float>(POPUP_ROW_H),
                            13.5f,
                            selected ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                            txt_col
                        );
                        if (selected) {
                            draw_checkmark(g, 16.0f, ry + POPUP_ROW_H * 0.5f, hovered ? HIG_LABEL : HIG_BLUE);
                        }
                    }

                    if (total > g_active_popup->visible_rows && g_active_popup->visible_rows > 0) {
                        float track_h = static_cast<float>(h - POPUP_PAD * 2);
                        float thumb_h = (std::max)(24.0f, track_h * (static_cast<float>(g_active_popup->visible_rows) / static_cast<float>(total)));
                        float max_scroll = static_cast<float>(total - g_active_popup->visible_rows);
                        float thumb_y = static_cast<float>(POPUP_PAD) + (track_h - thumb_h) * (static_cast<float>(g_active_popup->scroll_top) / max_scroll);
                        fill_round_rect(g, static_cast<float>(w) - 6.0f, thumb_y, 3.0f, thumb_h, 1.5f, Color(140, 0xFF, 0xFF, 0xFF));
                    }
                }
            }

            BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, oldB);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_MOUSEMOVE: {
            if (!g_active_popup) return 0;
            int my = static_cast<short>(HIWORD(lp));
            int rel = (my - POPUP_PAD) / POPUP_ROW_H;
            int idx = g_active_popup->scroll_top + rel;
            if (my < POPUP_PAD || rel >= g_active_popup->visible_rows || idx < 0 || idx >= static_cast<int>(g_active_popup->items.size())) {
                idx = -1;
            }
            if (idx != g_active_popup->hover_idx) {
                g_active_popup->hover_idx = idx;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            if (!g_active_popup) return 0;
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            int total = static_cast<int>(g_active_popup->items.size());
            int max_top = (std::max)(0, total - g_active_popup->visible_rows);
            g_active_popup->scroll_top += (delta > 0) ? -2 : 2;
            g_active_popup->scroll_top = (std::clamp)(g_active_popup->scroll_top, 0, max_top);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONUP: {
            if (!g_active_popup) { DestroyWindow(hwnd); return 0; }
            int my = static_cast<short>(HIWORD(lp));
            int rel = (my - POPUP_PAD) / POPUP_ROW_H;
            int idx = g_active_popup->scroll_top + rel;
            if (my >= POPUP_PAD && rel >= 0 && rel < g_active_popup->visible_rows && idx >= 0 && idx < static_cast<int>(g_active_popup->items.size())) {
                bool is_none = (g_active_popup->allow_none && idx == 0);
                std::string picked = is_none ? "" : g_active_popup->items[static_cast<size_t>(idx)];
                auto cb = g_active_popup->on_pick;
                DestroyWindow(hwnd);
                if (cb) cb(picked);
            } else {
                DestroyWindow(hwnd);
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                DestroyWindow(hwnd);
                return 0;
            }
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) {
                DestroyWindow(hwnd);
            }
            return 0;
        case WM_DESTROY:
            if (g_popup_hwnd == hwnd) g_popup_hwnd = nullptr;
            delete g_active_popup;
            g_active_popup = nullptr;
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static HINSTANCE get_core_hinstance() {
    HMODULE hm = nullptr;
    GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&get_core_hinstance),
        &hm
    );
    return hm ? static_cast<HINSTANCE>(hm) : GetModuleHandleW(nullptr);
}

static void show_ios_picker_popup(
    HWND parent,
    HWND anchor,
    const std::vector<std::string> &raw_items,
    const std::string &current,
    bool allow_none,
    std::function<void(const std::string &)> on_pick
) {
    if (g_popup_hwnd) DestroyWindow(g_popup_hwnd);
    HINSTANCE hInst = get_core_hinstance();
    if (!g_popup_registered) {
        WNDCLASSEXW wc{};
        wc.cbSize        = sizeof(wc);
        wc.style         = CS_DROPSHADOW;
        wc.lpfnWndProc   = picker_popup_proc;
        wc.hInstance     = hInst;
        wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"RedeemFXIosPopover";
        RegisterClassExW(&wc);
        g_popup_registered = true;
    }

    auto *st = new PickerPopupState();
    st->current = current;
    st->allow_none = allow_none;
    st->on_pick = std::move(on_pick);
    if (allow_none) st->items.push_back("");
    for (const auto &it : raw_items) {
        if (!it.empty()) st->items.push_back(it);
    }
    if (st->items.empty()) {
        st->allow_none = true;
        st->items.push_back("");
    }
    st->visible_rows = (std::min)(static_cast<int>(st->items.size()), 9);

    RECT arc{};
    GetWindowRect(anchor, &arc);
    int w = (std::max)(static_cast<int>(arc.right - arc.left), 210);
    int h = st->visible_rows * POPUP_ROW_H + POPUP_PAD * 2;
    int x = arc.left;
    int y = arc.bottom + 4;
    if (y + h > GetSystemMetrics(SM_CYSCREEN) - 12) {
        y = arc.top - h - 4;
    }

    g_active_popup = st;
    g_popup_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        L"RedeemFXIosPopover",
        L"",
        WS_POPUP | WS_VISIBLE,
        x, y, w, h,
        parent, nullptr, hInst, nullptr
    );
    if (g_popup_hwnd) {
        HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, h + 1, 22, 22);
        SetWindowRgn(g_popup_hwnd, rgn, TRUE);
        SetForegroundWindow(g_popup_hwnd);
    }
}

// -----------------------------------------------------------------------------
// Adaptive Layout & Visibility
// -----------------------------------------------------------------------------

static EffectKind current_editor_effect_kind() {
    RedeemRule probe;
    probe.reward_title = g_hwnd ? get_ctrl_text(g_hwnd, IDC_EDT_REWARD) : "";
    probe.filter_name  = g_ed_filter;
    return detect_effect_kind(probe);
}

static bool is_reward_mapped_in_rules(const std::string &title) {
    for (const auto &r : g_local_cfg.rules) {
        if (reward_matches(r, title)) return true;
    }
    return false;
}

static void place_ctrl(HWND hwnd, int id, int x, int y, int w, int h, bool vis) {
    HWND c = GetDlgItem(hwnd, id);
    if (!c) return;
    if (vis) {
        MoveWindow(c, x, y, w, h, FALSE);
        ShowWindow(c, SW_SHOW);
    } else {
        ShowWindow(c, SW_HIDE);
    }
}

static void show_ctrl(HWND hwnd, int id, bool vis) {
    HWND c = GetDlgItem(hwnd, id);
    if (c) ShowWindow(c, vis ? SW_SHOW : SW_HIDE);
}

static void update_page_visibility(HWND hwnd) {
    bool p0 = (g_active_page == PAGE_RULE) && (g_selected_rule >= 0 && g_selected_rule < static_cast<int>(g_local_cfg.rules.size()));
    bool p1 = (g_active_page == PAGE_REWARDS);
    bool p2 = (g_active_page == PAGE_SETUP);

    EffectKind kind = p0 ? current_editor_effect_kind() : EffectKind::Generic;
    bool is_laser   = p0 && (kind == EffectKind::LaserEyes);
    bool is_wspeed  = p0 && (kind == EffectKind::WSpeed);
    bool is_phonk   = p0 && (kind == EffectKind::PhonkEdit);
    bool is_wobble  = p0 && (kind == EffectKind::AudioWobble);
    bool is_octave  = p0 && (kind == EffectKind::OctavePitch);
    bool is_lowbr   = p0 && (kind == EffectKind::LowBitrate);
    bool is_bounce  = p0 && (kind == EffectKind::Bounce);
    bool is_hasan   = p0 && (kind == EffectKind::Hasan);
    bool is_rain    = p0 && (kind == EffectKind::EmoteRain);
    bool is_boss    = p0 && (kind == EffectKind::BossEdit);
    bool is_musor   = p0 && (kind == EffectKind::MusorDrop);
    bool is_tomato  = p0 && (kind == EffectKind::TomatoSplat);
    bool is_punch   = p0 && (kind == EffectKind::FacePunch);
    bool is_all_fx  = p0 && (kind == EffectKind::ToggleAll);
    bool is_rand    = p0 && (kind == EffectKind::RandomEffect);
    bool is_meta    = is_all_fx || is_rand;
    bool is_scene_fx = is_wspeed || is_phonk || is_boss;
    bool is_generic = p0 && (kind == EffectKind::Generic);
    bool is_timed   = p0 && (g_ed_mode == TriggerMode::TimedBurst || is_rain || is_musor || is_tomato);
    bool has_queue_row = p0 && is_timed && !is_rain && !is_tomato && !is_meta;

    // Card 1: Twitch Trigger (y = 82..174)
    show_ctrl(hwnd, IDC_TOG_ENABLED,     p0);
    show_ctrl(hwnd, IDC_EDT_REWARD,      p0);
    show_ctrl(hwnd, IDC_BTN_PICK_REWARD, p0);
    show_ctrl(hwnd, IDC_BTN_CREATE_ONE,  p0);
    show_ctrl(hwnd, IDC_EDT_COST,        p0);
    show_ctrl(hwnd, IDC_EDT_BITS,        p0);
    show_ctrl(hwnd, IDC_TOG_REQ_INPUT,   p0 && (is_wspeed || is_phonk || is_rain || is_generic));

    // Card 2: Adaptive Target & Timing (starts at y = 204)
    if (is_scene_fx) {
        place_ctrl(hwnd, IDC_TOG_ALL_SCENES, 774, 214, 46, 26, true);
        if (g_ed_all_scenes) {
            show_ctrl(hwnd, IDC_PKR_SOURCE, false);
            show_ctrl(hwnd, IDC_PKR_FILTER, false);
            g_y_trigger_row = 250;
        } else {
            place_ctrl(hwnd, IDC_PKR_SOURCE, 396, 257, 424, 32, true);
            show_ctrl(hwnd, IDC_PKR_FILTER, false);
            g_y_trigger_row = 296;
        }
    } else if (is_tomato) {
        // 3-row Card 2: Row 1 Apply to All Scenes, Row 2 Optional Webcam, Row 3 Duration
        place_ctrl(hwnd, IDC_TOG_ALL_SCENES, 774, 214, 46, 26, true);
        place_ctrl(hwnd, IDC_PKR_SOURCE, 396, 257, 424, 32, true);
        show_ctrl(hwnd, IDC_PKR_FILTER, false);
        g_y_trigger_row = 296;
    } else if (is_rain || is_musor) {
        // 2-row Card 2: Row 1 Apply to All Scenes, Row 2 Duration
        place_ctrl(hwnd, IDC_TOG_ALL_SCENES, 774, 214, 46, 26, true);
        show_ctrl(hwnd, IDC_PKR_SOURCE, false);
        show_ctrl(hwnd, IDC_PKR_FILTER, false);
        g_y_trigger_row = 250;
    } else if (is_meta) {
        // 1-row Card 2: Trigger / Duration only
        show_ctrl(hwnd, IDC_TOG_ALL_SCENES, false);
        show_ctrl(hwnd, IDC_PKR_SOURCE, false);
        show_ctrl(hwnd, IDC_PKR_FILTER, false);
        g_y_trigger_row = 204;
    } else if (is_wobble || is_octave || is_lowbr || is_bounce) {
        // 2-row Card 2: Row 1 Source (Audio or Webcam), Row 2 Trigger
        show_ctrl(hwnd, IDC_TOG_ALL_SCENES, false);
        place_ctrl(hwnd, IDC_PKR_SOURCE, 396, 211, 424, 32, true);
        show_ctrl(hwnd, IDC_PKR_FILTER, false);
        g_y_trigger_row = 250;
    } else if (p0) {
        // Laser Eyes, HASAN, Face Punch & Generic: Row 1 Source, Row 2 Filter, Row 3 Trigger
        show_ctrl(hwnd, IDC_TOG_ALL_SCENES, false);
        place_ctrl(hwnd, IDC_PKR_SOURCE, 396, 211, 424, 32, true);
        place_ctrl(hwnd, IDC_PKR_FILTER, 396, 257, 424, 32, true);
        g_y_trigger_row = 296;
    } else {
        show_ctrl(hwnd, IDC_TOG_ALL_SCENES, false);
        show_ctrl(hwnd, IDC_PKR_SOURCE, false);
        show_ctrl(hwnd, IDC_PKR_FILTER, false);
    }

    g_y_queue_row = g_y_trigger_row + 46;
    g_y_card3     = has_queue_row ? (g_y_queue_row + 82) : (g_y_trigger_row + 82);

    place_ctrl(hwnd, IDC_SEG_MODE,         396, g_y_trigger_row + 7,  196, 32, p0 && !is_rain && !is_musor && !is_tomato);
    place_ctrl(hwnd, IDC_EDT_DURATION,     (is_rain || is_musor || is_tomato) ? 406 : 728, g_y_trigger_row + 13, 82, 20, is_timed);
    place_ctrl(hwnd, IDC_EDT_MAX_QUEUE,    406, g_y_queue_row + 13, 82, 20, has_queue_row);
    place_ctrl(hwnd, IDC_EDT_COOLDOWN_SEC, 728, g_y_queue_row + 13, 82, 20, has_queue_row);

    // Card 3: Adaptive Effect Settings (starts at g_y_card3)
    place_ctrl(hwnd, IDC_SEG_LASER_GAIN,   396, g_y_card3 + 7,   260, 32, is_laser);
    place_ctrl(hwnd, IDC_PKR_LASER_AUDIO,  396, g_y_card3 + 53,  424, 32, is_laser);

    place_ctrl(hwnd, IDC_PKR_SOUND_CLIP,   396, g_y_card3 + 7,   424, 32, is_scene_fx || is_hasan || is_punch || is_generic);
    place_ctrl(hwnd, IDC_PKR_TEXT_SRC,     396, g_y_card3 + 53,  424, 32, is_wspeed || is_phonk);
    place_ctrl(hwnd, IDC_EDT_TEXT_TMPL,    406, g_y_card3 + 105, 404, 20, is_wspeed || is_phonk);
    place_ctrl(hwnd, IDC_TOG_MOBILE_BARS,  774, g_y_card3 + 148,  46, 26, is_phonk);

    place_ctrl(hwnd, IDC_SEG_WOBBLE_STYLE, 396, g_y_card3 + 7,   260, 32, is_wobble);
    place_ctrl(hwnd, IDC_EDT_WOBBLE_RATE,  406, g_y_card3 + 59,   82, 20, is_wobble);
    place_ctrl(hwnd, IDC_EDT_WOBBLE_DEPTH, 728, g_y_card3 + 59,   82, 20, is_wobble);

    place_ctrl(hwnd, IDC_SEG_OCTAVE_DIR,      396, g_y_card3 + 7,   260, 32, is_octave);
    place_ctrl(hwnd, IDC_EDT_PITCH_SEMITONES, 406, g_y_card3 + 59,   82, 20, is_octave);
    place_ctrl(hwnd, IDC_EDT_BITRATE_KBPS,    406, g_y_card3 + 13,   82, 20, is_lowbr);

    place_ctrl(hwnd, IDC_SEG_BOUNCE_STYLE, 396, g_y_card3 + 7,   260, 32, is_bounce);
    place_ctrl(hwnd, IDC_EDT_BOUNCE_SPD,   406, g_y_card3 + 59,   82, 20, is_bounce);

    place_ctrl(hwnd, IDC_EDT_RAIN_COUNT,   406, g_y_card3 + 13,   82, 20, is_rain);
    place_ctrl(hwnd, IDC_EDT_RAIN_SIZE,    728, g_y_card3 + 13,   82, 20, is_rain);

    place_ctrl(hwnd, IDC_PKR_BOSS_MIC,     396, g_y_card3 + 53,  424, 32, is_boss);

    show_ctrl(hwnd, IDC_BTN_SAVE_RULE,  p0);
    show_ctrl(hwnd, IDC_BTN_TEST_RULE,  p0);
    show_ctrl(hwnd, IDC_BTN_DUP_RULE,   p0);
    show_ctrl(hwnd, IDC_BTN_GEN_ASSETS, is_scene_fx || is_laser || is_wobble || is_octave || is_lowbr || is_bounce || is_hasan || is_rain || is_musor || is_tomato || is_punch);
    show_ctrl(hwnd, IDC_BTN_DEL_RULE,   p0);

    // Page 1: All Rewards
    show_ctrl(hwnd, IDC_TWITCH_LIST,    p1);
    show_ctrl(hwnd, IDC_BTN_REFRESH_RW, p1);
    show_ctrl(hwnd, IDC_BTN_MAP_REWARD, p1);
    show_ctrl(hwnd, IDC_BTN_CREATE_ALL, p1);

    // Page 2: Setup
    show_ctrl(hwnd, IDC_EDT_CLIENT_ID,  p2);
    show_ctrl(hwnd, IDC_BTN_DEVCONSOLE, p2);
    show_ctrl(hwnd, IDC_BTN_CONNECT,    p2);
    show_ctrl(hwnd, IDC_BTN_RECONNECT,  p2);
    show_ctrl(hwnd, IDC_BTN_DISCONNECT, p2);
    show_ctrl(hwnd, IDC_TOG_AUTOCONN,   p2);
    show_ctrl(hwnd, IDC_LOG_BOX,        p2);

    InvalidateRect(hwnd, nullptr, FALSE);
}

static void refresh_obs_caches() {
    g_cached_sources = ObsExecutor::list_obs_sources();
    if (!g_ed_source.empty()) {
        g_cached_filters = ObsExecutor::list_obs_filters_for_source(g_ed_source);
    } else {
        g_cached_filters.clear();
    }
}

static void refresh_rules_listbox(HWND hwnd) {
    HWND lb = GetDlgItem(hwnd, IDC_RULES_LIST);
    if (!lb) return;
    SendMessageW(lb, LB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < g_local_cfg.rules.size(); ++i) {
        std::wstring w = utf8_to_wide(g_local_cfg.rules[i].reward_title);
        SendMessageW(lb, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(w.c_str()));
    }
    if (g_selected_rule >= 0 && g_selected_rule < static_cast<int>(g_local_cfg.rules.size()) && g_active_page == PAGE_RULE) {
        SendMessageW(lb, LB_SETCURSEL, static_cast<WPARAM>(g_selected_rule), 0);
    } else {
        SendMessageW(lb, LB_SETCURSEL, static_cast<WPARAM>(-1), 0);
    }
    InvalidateRect(lb, nullptr, FALSE);
}

static void refresh_twitch_rewards_listbox(HWND hwnd) {
    HWND lb = GetDlgItem(hwnd, IDC_TWITCH_LIST);
    if (!lb) return;
    int prev = static_cast<int>(SendMessageW(lb, LB_GETCURSEL, 0, 0));
    SendMessageW(lb, LB_RESETCONTENT, 0, 0);

    std::vector<TwitchRewardInfo> rewards;
    {
        std::lock_guard<std::mutex> lk(g_ui_mu);
        rewards = g_rewards_cache;
    }
    if (rewards.empty()) {
        SendMessageW(lb, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"EMPTY"));
    } else {
        for (const auto &rw : rewards) {
            std::wstring w = utf8_to_wide(rw.title);
            SendMessageW(lb, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(w.c_str()));
        }
        if (prev >= 0 && prev < static_cast<int>(rewards.size())) {
            SendMessageW(lb, LB_SETCURSEL, static_cast<WPARAM>(prev), 0);
        }
    }
    InvalidateRect(lb, nullptr, FALSE);
    InvalidateRect(GetDlgItem(hwnd, IDC_NAV_REWARDS), nullptr, FALSE);
}

static void load_rule_into_editor(HWND hwnd, int idx) {
    g_selected_rule = idx;
    if (idx < 0 || idx >= static_cast<int>(g_local_cfg.rules.size())) {
        update_page_visibility(hwnd);
        return;
    }
    const RedeemRule &r = g_local_cfg.rules[static_cast<size_t>(idx)];
    g_ed_enabled         = r.enabled;
    g_ed_req_input       = r.require_viewer_text;
    g_ed_all_scenes      = r.apply_all_scenes;
    g_ed_source          = r.target_source;
    g_ed_filter          = r.filter_name;
    g_ed_mode            = r.mode;
    g_ed_laser_full_gain = r.laser_full_gain;
    g_ed_laser_audio     = r.laser_audio_source;
    g_ed_sound_clip      = r.audio_source;
    g_ed_text_source     = r.text_source;
    g_ed_boss_mic        = r.boss_mic_device;
    g_ed_mobile_bars     = r.phonk_mobile_bars;
    g_ed_wobble_chaotic  = r.wobble_chaotic;
    g_ed_octave_down     = r.octave_down;
    g_ed_bounce_throw    = r.bounce_throw_mode;

    set_ctrl_text(hwnd, IDC_EDT_REWARD, r.reward_title);
    set_ctrl_text(hwnd, IDC_EDT_COST, std::to_string(r.reward_cost > 0 ? r.reward_cost : 500));
    set_ctrl_text(hwnd, IDC_EDT_BITS, std::to_string(r.bits_amount > 0 ? r.bits_amount : 0));
    char dur_buf[32];
    std::snprintf(dur_buf, sizeof(dur_buf), "%.2f", r.duration_sec);
    set_ctrl_text(hwnd, IDC_EDT_DURATION, dur_buf);
    set_ctrl_text(hwnd, IDC_EDT_TEXT_TMPL, r.text_template);

    char rate_buf[32];
    std::snprintf(rate_buf, sizeof(rate_buf), "%.1f", (std::clamp)(r.wobble_rate >= 0.5 ? r.wobble_rate : 3.5, 0.5, 12.0));
    set_ctrl_text(hwnd, IDC_EDT_WOBBLE_RATE, rate_buf);

    char depth_buf[32];
    std::snprintf(depth_buf, sizeof(depth_buf), "%.1f", (std::clamp)(r.wobble_depth >= 0.5 ? r.wobble_depth : 3.5, 0.5, 8.0));
    set_ctrl_text(hwnd, IDC_EDT_WOBBLE_DEPTH, depth_buf);

    char st_buf[32];
    double st_val = (std::clamp)(r.pitch_semitones >= 0.5 ? r.pitch_semitones : 5.0, 0.5, 12.0);
    if (std::fabs(st_val - std::round(st_val)) < 0.05) {
        std::snprintf(st_buf, sizeof(st_buf), "%.0f", std::round(st_val));
    } else {
        std::snprintf(st_buf, sizeof(st_buf), "%.1f", st_val);
    }
    set_ctrl_text(hwnd, IDC_EDT_PITCH_SEMITONES, st_buf);

    char br_buf[32];
    std::snprintf(br_buf, sizeof(br_buf), "%.0f", (std::clamp)(r.bitrate_kbps >= 4.0 ? r.bitrate_kbps : 8.0, 4.0, 32.0));
    set_ctrl_text(hwnd, IDC_EDT_BITRATE_KBPS, br_buf);

    char spd_buf[32];
    std::snprintf(spd_buf, sizeof(spd_buf), "%.0f", (std::clamp)(r.bounce_speed, 1.0, 30.0));
    set_ctrl_text(hwnd, IDC_EDT_BOUNCE_SPD, spd_buf);

    set_ctrl_text(hwnd, IDC_EDT_RAIN_COUNT, std::to_string((std::clamp)(r.emote_rain_count > 0 ? r.emote_rain_count : 65, 10, 180)));
    set_ctrl_text(hwnd, IDC_EDT_RAIN_SIZE,  std::to_string((std::clamp)(r.emote_rain_size > 0 ? r.emote_rain_size : 96, 40, 200)));
    set_ctrl_text(hwnd, IDC_EDT_MAX_QUEUE,    std::to_string((std::clamp)(r.max_queue_size, 0, 50)));
    set_ctrl_text(hwnd, IDC_EDT_COOLDOWN_SEC, std::to_string((std::clamp)(r.cooldown_sec, 0, 3600)));

    refresh_obs_caches();
    g_active_page = PAGE_RULE;
    refresh_rules_listbox(hwnd);
    update_page_visibility(hwnd);
}

static RedeemRule collect_rule_from_editor(HWND hwnd) {
    RedeemRule r;
    r.enabled       = g_ed_enabled;
    r.reward_title  = trim_ascii(get_ctrl_text(hwnd, IDC_EDT_REWARD));
    int cost = std::atoi(get_ctrl_text(hwnd, IDC_EDT_COST).c_str());
    r.reward_cost   = cost >= 1 ? cost : 500;
    int bits = std::atoi(get_ctrl_text(hwnd, IDC_EDT_BITS).c_str());
    r.bits_amount   = bits > 0 ? bits : 0;
    r.target_source = g_ed_source;
    r.filter_name   = g_ed_filter;
    r.mode          = g_ed_mode;
    double dur = std::atof(get_ctrl_text(hwnd, IDC_EDT_DURATION).c_str());
    r.duration_sec  = dur >= 0.2 ? dur : 4.35;
    int max_q = std::atoi(get_ctrl_text(hwnd, IDC_EDT_MAX_QUEUE).c_str());
    r.max_queue_size = (std::clamp)(max_q, 0, 50);
    int cd_sec = std::atoi(get_ctrl_text(hwnd, IDC_EDT_COOLDOWN_SEC).c_str());
    r.cooldown_sec = (std::clamp)(cd_sec, 0, 3600);

    EffectKind kind = detect_effect_kind(r);
    if (kind == EffectKind::LaserEyes) {
        r.require_viewer_text = false;
        r.apply_all_scenes    = false;
        r.laser_audio_source  = g_ed_laser_audio;
        r.laser_full_gain     = g_ed_laser_full_gain;
        r.audio_source.clear();
        r.text_source.clear();
        r.text_template.clear();
    } else if (kind == EffectKind::WSpeed) {
        r.require_viewer_text = g_ed_req_input;
        r.apply_all_scenes    = g_ed_all_scenes;
        if (r.filter_name.empty()) r.filter_name = "[CapCut] W Speed Slow-Mo (Shadertastic)";
        r.audio_source        = g_ed_sound_clip;
        r.text_source         = g_ed_text_source;
        r.text_template       = get_ctrl_text(hwnd, IDC_EDT_TEXT_TMPL);
    } else if (kind == EffectKind::PhonkEdit) {
        r.require_viewer_text = g_ed_req_input;
        r.apply_all_scenes    = g_ed_all_scenes;
        if (r.filter_name.empty()) r.filter_name = "[Phonk] Phonk Edit (Shadertastic)";
        r.audio_source        = g_ed_sound_clip;
        r.text_source         = g_ed_text_source;
        r.text_template       = get_ctrl_text(hwnd, IDC_EDT_TEXT_TMPL);
        r.phonk_mobile_bars   = g_ed_mobile_bars;
    } else if (kind == EffectKind::AudioWobble) {
        r.require_viewer_text = false;
        r.apply_all_scenes    = false;
        r.filter_name         = "[RedeemFX] Audio Wobble (Pitch LFO)";
        double rate  = std::atof(get_ctrl_text(hwnd, IDC_EDT_WOBBLE_RATE).c_str());
        double depth = std::atof(get_ctrl_text(hwnd, IDC_EDT_WOBBLE_DEPTH).c_str());
        r.wobble_rate         = (std::clamp)(rate >= 0.5 ? rate : 3.5, 0.5, 12.0);
        r.wobble_depth        = (std::clamp)(depth >= 0.5 ? depth : 3.5, 0.5, 8.0);
        r.wobble_chaotic      = g_ed_wobble_chaotic;
        r.audio_source.clear();
        r.text_source.clear();
        r.text_template.clear();
    } else if (kind == EffectKind::OctavePitch) {
        r.require_viewer_text = false;
        r.apply_all_scenes    = false;
        r.filter_name         = "[RedeemFX] Octave Pitch Shift";
        r.octave_down         = g_ed_octave_down;
        double st = std::atof(get_ctrl_text(hwnd, IDC_EDT_PITCH_SEMITONES).c_str());
        r.pitch_semitones     = (std::clamp)(st >= 0.5 ? st : 5.0, 0.5, 12.0);
        r.audio_source.clear();
        r.text_source.clear();
        r.text_template.clear();
    } else if (kind == EffectKind::LowBitrate) {
        r.require_viewer_text = false;
        r.apply_all_scenes    = false;
        r.filter_name         = "[RedeemFX] Low Bitrate Mic (8 kbps)";
        double br = std::atof(get_ctrl_text(hwnd, IDC_EDT_BITRATE_KBPS).c_str());
        r.bitrate_kbps        = (std::clamp)(br >= 1.0 ? br : 8.0, 4.0, 32.0);
        r.audio_source.clear();
        r.text_source.clear();
        r.text_template.clear();
    } else if (kind == EffectKind::Bounce) {
        r.require_viewer_text = false;
        r.apply_all_scenes    = false;
        r.filter_name         = "Webcam Bounce";
        r.bounce_throw_mode   = g_ed_bounce_throw;
        double spd = std::atof(get_ctrl_text(hwnd, IDC_EDT_BOUNCE_SPD).c_str());
        r.bounce_speed        = (std::clamp)(spd >= 1.0 ? spd : 6.0, 1.0, 30.0);
        r.audio_source.clear();
        r.text_source.clear();
        r.text_template.clear();
    } else if (kind == EffectKind::Hasan) {
        r.require_viewer_text = false;
        r.apply_all_scenes    = false;
        if (r.filter_name.empty()) r.filter_name = "[Face Tracking] HASAN (Shadertastic)";
        r.audio_source        = g_ed_sound_clip;
        r.text_source.clear();
        r.text_template.clear();
    } else if (kind == EffectKind::EmoteRain) {
        r.require_viewer_text = g_ed_req_input;
        r.apply_all_scenes    = g_ed_all_scenes;
        r.mode                = TriggerMode::TimedBurst;
        r.filter_name         = "Emote Rain Overlay";
        int cnt = std::atoi(get_ctrl_text(hwnd, IDC_EDT_RAIN_COUNT).c_str());
        int sz  = std::atoi(get_ctrl_text(hwnd, IDC_EDT_RAIN_SIZE).c_str());
        r.emote_rain_count    = (std::clamp)(cnt >= 10 ? cnt : 65, 10, 180);
        r.emote_rain_size     = (std::clamp)(sz >= 40 ? sz : 96, 40, 200);
        r.audio_source.clear();
        r.text_source.clear();
        r.text_template.clear();
    } else if (kind == EffectKind::BossEdit) {
        r.require_viewer_text = false;
        r.apply_all_scenes    = g_ed_all_scenes;
        if (r.filter_name.empty()) r.filter_name = "[TikTok] Boss Edit (Shadertastic)";
        r.audio_source        = g_ed_sound_clip;
        r.boss_mic_device     = g_ed_boss_mic;
        r.text_source.clear();
        r.text_template.clear();
    } else if (kind == EffectKind::MusorDrop) {
        r.require_viewer_text = false;
        r.apply_all_scenes    = g_ed_all_scenes;
        r.mode                = TriggerMode::TimedBurst;
        r.filter_name         = "Musor Drop Video";
        r.audio_source.clear();
        r.text_source.clear();
        r.text_template.clear();
    } else if (kind == EffectKind::TomatoSplat) {
        r.require_viewer_text = false;
        r.apply_all_scenes    = g_ed_all_scenes;
        r.mode                = TriggerMode::TimedBurst;
        r.filter_name         = "Tomato Splat Video";
        r.audio_source.clear();
        r.text_source.clear();
        r.text_template.clear();
    } else if (kind == EffectKind::FacePunch) {
        r.require_viewer_text = false;
        r.apply_all_scenes    = false;
        if (r.filter_name.empty()) r.filter_name = "[Face Tracking] Face Punch (Shadertastic)";
        r.audio_source        = g_ed_sound_clip;
        r.text_source.clear();
        r.text_template.clear();
    } else if (kind == EffectKind::ToggleAll) {
        r.require_viewer_text = false;
        r.apply_all_scenes    = false;
        r.target_source.clear();
        r.filter_name         = "All Effects";
        r.audio_source.clear();
        r.text_source.clear();
        r.text_template.clear();
    } else if (kind == EffectKind::RandomEffect) {
        r.require_viewer_text = false;
        r.apply_all_scenes    = false;
        r.target_source.clear();
        r.filter_name         = "Random Effect";
        r.audio_source.clear();
        r.text_source.clear();
        r.text_template.clear();
    } else {
        r.require_viewer_text = g_ed_req_input;
        r.apply_all_scenes    = false;
        r.audio_source        = g_ed_sound_clip;
    }
    return r;
}

static void save_config_now(HWND hwnd) {
    g_local_cfg.client_id    = trim_ascii(get_ctrl_text(hwnd, IDC_EDT_CLIENT_ID));
    g_local_cfg.auto_connect = g_ed_auto_connect;
    if (g_cb.save_config) g_cb.save_config(g_local_cfg);
}

static void sync_log_and_status(HWND hwnd) {
    std::string log_all;
    {
        std::lock_guard<std::mutex> lk(g_ui_mu);
        for (const auto &l : g_log_lines) log_all += l + "\r\n";
    }
    HWND hLog = GetDlgItem(hwnd, IDC_LOG_BOX);
    if (hLog) {
        std::wstring w = utf8_to_wide(log_all);
        SetWindowTextW(hLog, w.c_str());
        int len = GetWindowTextLengthW(hLog);
        SendMessageW(hLog, EM_SETSEL, len, len);
        SendMessageW(hLog, EM_SCROLLCARET, 0, 0);
    }
    refresh_twitch_rewards_listbox(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
}

// -----------------------------------------------------------------------------
// Authentic Apple iOS Controls (GDI+ Antialiased & Double-Buffered)
// -----------------------------------------------------------------------------

static void draw_ios_switch(Gdiplus::Graphics &g, int w, int h, bool on, Color bg) {
    g.Clear(bg);
    float tw = 44.0f, th = 26.0f;
    float x = (static_cast<float>(w) - tw) * 0.5f;
    float y = (static_cast<float>(h) - th) * 0.5f;
    fill_round_rect(g, x, y, tw, th, th * 0.5f, on ? HIG_GREEN : HIG_SWITCH_OFF);

    float pad = 2.0f;
    float d = th - pad * 2.0f;
    float kx = on ? (x + tw - pad - d) : (x + pad);
    Gdiplus::SolidBrush shadow(Color(55, 0, 0, 0));
    g.FillEllipse(&shadow, kx, y + pad + 0.8f, d, d);
    Gdiplus::SolidBrush knob(HIG_LABEL);
    g.FillEllipse(&knob, kx, y + pad, d, d);
}

static void draw_ios_segmented(Gdiplus::Graphics &g, int w, int h, const wchar_t *left_lbl, const wchar_t *right_lbl, int active_idx) {
    g.Clear(HIG_SECONDARY_BG);
    float fw = static_cast<float>(w);
    float fh = static_cast<float>(h);
    // Authentic iOS Dark Mode UISegmentedControl: #2C2C2E track + #636366 elevated thumb
    fill_round_rect(g, 0.0f, 0.0f, fw, fh, 8.5f, HIG_TERTIARY_BG);

    float pad = 2.5f;
    float sw = (fw - pad * 2.0f) * 0.5f;
    float sh = fh - pad * 2.0f;
    float sx = (active_idx == 0) ? pad : (pad + sw);
    fill_round_rect(g, sx, pad, sw, sh, 6.5f, HIG_SEG_THUMB);

    draw_text_gp(g, left_lbl,  pad,      0.0f, sw, fh, 13.0f, active_idx == 0 ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, HIG_LABEL, Gdiplus::StringAlignmentCenter);
    draw_text_gp(g, right_lbl, pad + sw, 0.0f, sw, fh, 13.0f, active_idx == 1 ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, HIG_LABEL, Gdiplus::StringAlignmentCenter);
}

static void draw_ios_picker(Gdiplus::Graphics &g, int w, int h, const std::string &val, const wchar_t *placeholder, bool pressed, bool dimmed = false) {
    g.Clear(HIG_SECONDARY_BG);
    float fw = static_cast<float>(w);
    float fh = static_cast<float>(h);
    fill_round_rect(g, 0.0f, 0.0f, fw, fh, 8.5f, pressed ? HIG_TERTIARY_DN : HIG_TERTIARY_BG);

    bool empty = val.empty();
    std::wstring txt = empty ? std::wstring(placeholder) : utf8_to_wide(val);
    Color tcol = (empty || dimmed) ? HIG_SECONDARY_LBL : HIG_LABEL;
    draw_text_gp(g, txt, 11.0f, 0.0f, fw - 32.0f, fh, 13.5f, Gdiplus::FontStyleRegular, tcol);
    draw_chevron_updown(g, fw - 15.0f, fh * 0.5f, HIG_SECONDARY_LBL);
}

static void draw_ios_sidebar_row(Gdiplus::Graphics &g, int w, int h, const wchar_t *label, bool active, bool pressed, int badge_count = -1) {
    g.Clear(HIG_SECONDARY_BG);
    float fw = static_cast<float>(w);
    float fh = static_cast<float>(h);
    if (active) {
        fill_round_rect(g, 0.0f, 0.0f, fw, fh, 10.0f, HIG_BLUE);
    } else if (pressed) {
        fill_round_rect(g, 0.0f, 0.0f, fw, fh, 10.0f, HIG_TERTIARY_BG);
    }
    draw_text_gp(g, label, 12.0f, 0.0f, fw - 56.0f, fh, 14.0f, active ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, HIG_LABEL);
    if (badge_count >= 0) {
        std::wstring btxt = std::to_wstring(badge_count);
        draw_text_gp(g, btxt, fw - 44.0f, 0.0f, 32.0f, fh, 13.5f, Gdiplus::FontStyleRegular, active ? Color(220, 255, 255, 255) : HIG_SECONDARY_LBL, Gdiplus::StringAlignmentFar);
    }
}

static void draw_ios_button(Gdiplus::Graphics &g, int w, int h, const wchar_t *text, Color parent_bg, Color fill, Color fill_dn, Color text_col, bool pressed, float radius = 10.0f) {
    g.Clear(parent_bg);
    fill_round_rect(g, 0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), radius, pressed ? fill_dn : fill);
    draw_text_gp(g, text, 6.0f, 0.0f, static_cast<float>(w) - 12.0f, static_cast<float>(h), 13.5f, Gdiplus::FontStyleBold, text_col, Gdiplus::StringAlignmentCenter);
}

static void draw_owner_button(const DRAWITEMSTRUCT *dis) {
    int w = dis->rcItem.right - dis->rcItem.left;
    int h = dis->rcItem.bottom - dis->rcItem.top;
    if (w <= 0 || h <= 0) return;

    HDC mem = CreateCompatibleDC(dis->hDC);
    HBITMAP bmp = CreateCompatibleBitmap(dis->hDC, w, h);
    HGDIOBJ oldB = SelectObject(mem, bmp);

    {
        Gdiplus::Graphics g(mem);
        setup_hq(g);
        bool pressed = (dis->itemState & ODS_SELECTED) != 0;
        wchar_t text[128]{};
        GetWindowTextW(dis->hwndItem, text, 128);

        switch (dis->CtlID) {
            case IDC_TOG_ENABLED:
                draw_ios_switch(g, w, h, g_ed_enabled, HIG_BG);
                break;
            case IDC_TOG_REQ_INPUT:
                draw_ios_switch(g, w, h, g_ed_req_input, HIG_SECONDARY_BG);
                break;
            case IDC_TOG_ALL_SCENES:
                draw_ios_switch(g, w, h, g_ed_all_scenes, HIG_SECONDARY_BG);
                break;
            case IDC_TOG_AUTOCONN:
                draw_ios_switch(g, w, h, g_ed_auto_connect, HIG_SECONDARY_BG);
                break;
            case IDC_TOG_MOBILE_BARS:
                draw_ios_switch(g, w, h, g_ed_mobile_bars, HIG_SECONDARY_BG);
                break;
            case IDC_SEG_MODE:
                draw_ios_segmented(g, w, h, L"Timed", L"Toggle", g_ed_mode == TriggerMode::Toggle ? 1 : 0);
                break;
            case IDC_SEG_LASER_GAIN:
                draw_ios_segmented(g, w, h, L"Audio Volume", L"Full Gain", g_ed_laser_full_gain ? 1 : 0);
                break;
            case IDC_SEG_WOBBLE_STYLE:
                draw_ios_segmented(g, w, h, L"Tape LFO", L"Goofy Exciter", g_ed_wobble_chaotic ? 1 : 0);
                break;
            case IDC_SEG_OCTAVE_DIR:
                draw_ios_segmented(g, w, h, L"Pitch Up (+)", L"Pitch Down (-)", g_ed_octave_down ? 1 : 0);
                break;
            case IDC_SEG_BOUNCE_STYLE:
                draw_ios_segmented(g, w, h, L"DVD Bounce", L"Throw & Bounce", g_ed_bounce_throw ? 1 : 0);
                break;
            case IDC_PKR_SOURCE: {
                EffectKind ek = current_editor_effect_kind();
                const wchar_t *ph = (ek == EffectKind::LaserEyes || ek == EffectKind::Bounce || ek == EffectKind::Hasan || ek == EffectKind::FacePunch)
                    ? L"Select webcam..."
                    : (ek == EffectKind::TomatoSplat
                        ? L"Optional webcam (blank = full screen)..."
                        : ((ek == EffectKind::AudioWobble || ek == EffectKind::OctavePitch || ek == EffectKind::LowBitrate) ? L"Select audio source..." : L"Select scene or source..."));
                draw_ios_picker(g, w, h, g_ed_source, ph, pressed);
                break;
            }
            case IDC_PKR_FILTER:
                draw_ios_picker(g, w, h, g_ed_filter, L"Select filter...", pressed);
                break;
            case IDC_PKR_LASER_AUDIO:
                draw_ios_picker(g, w, h, g_ed_laser_audio, L"Select audio input...", pressed, g_ed_laser_full_gain);
                break;
            case IDC_PKR_SOUND_CLIP:
                draw_ios_picker(g, w, h, g_ed_sound_clip, L"None", pressed);
                break;
            case IDC_PKR_BOSS_MIC:
                draw_ios_picker(g, w, h, g_ed_boss_mic, L"Default Windows Mic", pressed);
                break;
            case IDC_PKR_TEXT_SRC:
                draw_ios_picker(g, w, h, g_ed_text_source, L"Select text source...", pressed);
                break;
            case IDC_NAV_REWARDS: {
                int cnt = 0;
                {
                    std::lock_guard<std::mutex> lk(g_ui_mu);
                    cnt = static_cast<int>(g_rewards_cache.size());
                }
                draw_ios_sidebar_row(g, w, h, L"All Rewards", g_active_page == PAGE_REWARDS, pressed, cnt);
                break;
            }
            case IDC_NAV_SETUP:
                draw_ios_sidebar_row(g, w, h, L"Setup", g_active_page == PAGE_SETUP, pressed);
                break;
            case IDC_BTN_ADD_RULE:
                draw_ios_button(g, w, h, text, HIG_SECONDARY_BG, HIG_BLUE_TINT, HIG_BLUE_TINT_DN, HIG_BLUE, pressed, 10.0f);
                break;
            case IDC_BTN_PICK_REWARD:
            case IDC_BTN_DEVCONSOLE:
            case IDC_BTN_RECONNECT:
                draw_ios_button(g, w, h, text, HIG_SECONDARY_BG, HIG_TERTIARY_BG, HIG_TERTIARY_DN, HIG_LABEL, pressed, 8.5f);
                break;
            case IDC_BTN_CREATE_ONE:
                draw_ios_button(g, w, h, text, HIG_SECONDARY_BG, HIG_BLUE_TINT, HIG_BLUE_TINT_DN, HIG_BLUE, pressed, 8.5f);
                break;
            case IDC_BTN_CONNECT:
                draw_ios_button(g, w, h, text, HIG_SECONDARY_BG, HIG_BLUE, HIG_BLUE_DN, HIG_LABEL, pressed, 10.0f);
                break;
            case IDC_BTN_DISCONNECT:
                draw_ios_button(g, w, h, text, HIG_SECONDARY_BG, HIG_RED_TINT, HIG_RED_TINT_DN, HIG_RED, pressed, 10.0f);
                break;
            case IDC_BTN_SAVE_RULE:
            case IDC_BTN_MAP_REWARD:
                draw_ios_button(g, w, h, text, HIG_BG, HIG_BLUE, HIG_BLUE_DN, HIG_LABEL, pressed, 10.0f);
                break;
            case IDC_BTN_TEST_RULE:
            case IDC_BTN_DUP_RULE:
            case IDC_BTN_GEN_ASSETS:
            case IDC_BTN_CREATE_ALL:
                draw_ios_button(g, w, h, text, HIG_BG, HIG_BLUE_TINT, HIG_BLUE_TINT_DN, HIG_BLUE, pressed, 10.0f);
                break;
            case IDC_BTN_DEL_RULE:
                draw_ios_button(g, w, h, text, HIG_BG, HIG_RED_TINT, HIG_RED_TINT_DN, HIG_RED, pressed, 10.0f);
                break;
            case IDC_BTN_REFRESH_RW:
                draw_ios_button(g, w, h, text, HIG_BG, HIG_SECONDARY_BG, HIG_TERTIARY_BG, HIG_BLUE, pressed, 10.0f);
                break;
            default:
                draw_ios_button(g, w, h, text, HIG_BG, HIG_TERTIARY_BG, HIG_TERTIARY_DN, HIG_LABEL, pressed, 10.0f);
                break;
        }
    }

    BitBlt(dis->hDC, dis->rcItem.left, dis->rcItem.top, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldB);
    DeleteObject(bmp);
    DeleteDC(mem);
}

static void draw_owner_listbox_item(const DRAWITEMSTRUCT *dis) {
    if (dis->itemID == static_cast<UINT>(-1)) return;
    int w = dis->rcItem.right - dis->rcItem.left;
    int h = dis->rcItem.bottom - dis->rcItem.top;
    if (w <= 0 || h <= 0) return;

    HDC mem = CreateCompatibleDC(dis->hDC);
    HBITMAP bmp = CreateCompatibleBitmap(dis->hDC, w, h);
    HGDIOBJ oldB = SelectObject(mem, bmp);

    {
        Gdiplus::Graphics g(mem);
        setup_hq(g);
        bool selected = (dis->itemState & ODS_SELECTED) != 0;

        if (dis->CtlID == IDC_RULES_LIST) {
            g.Clear(HIG_SECONDARY_BG);
            if (dis->itemID < g_local_cfg.rules.size()) {
                const RedeemRule &r = g_local_cfg.rules[dis->itemID];
                bool active_row = selected && (g_active_page == PAGE_RULE);
                if (active_row) {
                    fill_round_rect(g, 0.0f, 2.0f, static_cast<float>(w), static_cast<float>(h) - 4.0f, 10.0f, HIG_BLUE);
                }

                Color dot = r.enabled ? (active_row ? HIG_LABEL : HIG_GREEN) : HIG_TERTIARY_LBL;
                Gdiplus::SolidBrush dot_br(dot);
                g.FillEllipse(&dot_br, 10.0f, 15.0f, 7.0f, 7.0f);

                std::wstring title = utf8_to_wide(r.reward_title.empty() ? "Untitled" : r.reward_title);
                draw_text_gp(g, title, 24.0f, 5.0f, static_cast<float>(w) - 32.0f, 21.0f, 14.0f, Gdiplus::FontStyleBold, HIG_LABEL);

                EffectKind k = detect_effect_kind(r);
                std::string sub;
                if ((k == EffectKind::WSpeed || k == EffectKind::PhonkEdit) && r.apply_all_scenes) {
                    sub = "All Scenes";
                } else {
                    sub = r.target_source.empty() ? "Not set" : r.target_source;
                }
                if (k == EffectKind::LaserEyes) {
                    sub += r.laser_full_gain ? " · Full Gain" : " · Audio";
                } else if (k == EffectKind::PhonkEdit) {
                    sub += r.phonk_mobile_bars ? " · Rnd 9:16" : " · 16:9";
                } else if (k == EffectKind::AudioWobble) {
                    char pb[32];
                    std::snprintf(pb, sizeof(pb), " · %.1fHz %s", r.wobble_rate, r.wobble_chaotic ? "Exciter" : "LFO");
                    sub += pb;
                } else if (k == EffectKind::OctavePitch) {
                    double st = (std::clamp)(r.pitch_semitones >= 0.5 ? r.pitch_semitones : 5.0, 0.5, 12.0);
                    double rnd = std::round(st);
                    char pb[32];
                    if (std::fabs(st - rnd) < 0.05) {
                        std::snprintf(pb, sizeof(pb), " · %s%d st", r.octave_down ? "-" : "+", static_cast<int>(rnd));
                    } else {
                        std::snprintf(pb, sizeof(pb), " · %s%.1f st", r.octave_down ? "-" : "+", st);
                    }
                    sub += pb;
                } else if (k == EffectKind::LowBitrate) {
                    char bb[32];
                    double br = (std::clamp)(r.bitrate_kbps >= 4.0 ? r.bitrate_kbps : 8.0, 4.0, 32.0);
                    std::snprintf(bb, sizeof(bb), " · %.0f kbps", br);
                    sub += bb;
                } else if (k == EffectKind::Bounce) {
                    sub += r.bounce_throw_mode ? " · Throw" : " · DVD";
                } else if (k == EffectKind::EmoteRain) {
                    sub = "7TV / BTTV / Twitch · " + std::to_string(r.emote_rain_count) + "x";
                } else if (k == EffectKind::BossEdit) {
                    sub = (r.apply_all_scenes ? "All Scenes" : (r.target_source.empty() ? "Not set" : r.target_source)) + std::string(" · Live Captions");
                } else if (k == EffectKind::MusorDrop) {
                    sub = "Duck Audio · 10% Dim · Green Key";
                } else if (k == EffectKind::TomatoSplat) {
                    sub = (r.target_source.empty() ? std::string("Full Screen") : ("On " + r.target_source)) + " · Splat Video";
                } else if (k == EffectKind::FacePunch) {
                    sub = (r.target_source.empty() ? std::string("Not set") : r.target_source) + " · Punch Gloves";
                } else if (k == EffectKind::ToggleAll) {
                    sub = "All Ready Effects · Simultaneous";
                } else if (k == EffectKind::RandomEffect) {
                    sub = "Roulette · Random Active Effect";
                }
                if (r.bits_amount > 0) {
                    sub = std::to_string(r.bits_amount) + " bits · " + sub;
                }
                draw_text_gp(g, utf8_to_wide(sub), 24.0f, 25.0f, static_cast<float>(w) - 32.0f, 17.0f, 11.5f, Gdiplus::FontStyleRegular, active_row ? Color(220, 255, 255, 255) : HIG_SECONDARY_LBL);
            }
        } else if (dis->CtlID == IDC_TWITCH_LIST) {
            g.Clear(HIG_SECONDARY_BG);
            std::vector<TwitchRewardInfo> rewards;
            {
                std::lock_guard<std::mutex> lk(g_ui_mu);
                rewards = g_rewards_cache;
            }
            if (rewards.empty()) {
                draw_text_gp(g, L"Connect Twitch in Setup to load your channel rewards.", 16.0f, 0.0f, static_cast<float>(w) - 32.0f, static_cast<float>(h), 13.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
            } else if (dis->itemID < rewards.size()) {
                const auto &rw = rewards[dis->itemID];
                if (selected) {
                    fill_round_rect(g, 6.0f, 3.0f, static_cast<float>(w) - 12.0f, static_cast<float>(h) - 6.0f, 9.0f, HIG_TERTIARY_BG);
                } else {
                    Gdiplus::Pen sep(HIG_SEPARATOR, 1.0f);
                    g.DrawLine(&sep, 16.0f, static_cast<float>(h) - 0.5f, static_cast<float>(w), static_cast<float>(h) - 0.5f);
                }

                draw_text_gp(g, utf8_to_wide(rw.title), 16.0f, 7.0f, static_cast<float>(w) - 110.0f, 22.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);

                std::string meta = std::to_string(rw.cost) + " pts";
                if (!rw.is_enabled) meta += " · Disabled";
                else if (rw.is_paused) meta += " · Paused";
                if (rw.is_user_input_required) meta += " · Text";
                draw_text_gp(g, utf8_to_wide(meta), 16.0f, 28.0f, static_cast<float>(w) - 110.0f, 17.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);

                bool mapped = is_reward_mapped_in_rules(rw.title);
                if (mapped) {
                    draw_text_gp(g, L"Mapped", static_cast<float>(w) - 96.0f, 0.0f, 80.0f, static_cast<float>(h), 13.0f, Gdiplus::FontStyleRegular, HIG_BLUE, Gdiplus::StringAlignmentFar);
                }
            }
        }
    }

    BitBlt(dis->hDC, dis->rcItem.left, dis->rcItem.top, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldB);
    DeleteObject(bmp);
    DeleteDC(mem);
}

// -----------------------------------------------------------------------------
// Main Window Paint (Authentic iOS Grouped Inset Tables)
// -----------------------------------------------------------------------------

static void paint_input_capsule(Gdiplus::Graphics &g, HWND parent, int ctrl_id, int x, int y, int w, int h) {
    HWND hEdit = GetDlgItem(parent, ctrl_id);
    if (!hEdit || !IsWindowVisible(hEdit)) return;
    bool focused = (GetFocus() == hEdit);
    fill_round_rect(
        g,
        static_cast<float>(x), static_cast<float>(y),
        static_cast<float>(w), static_cast<float>(h),
        8.5f,
        HIG_TERTIARY_BG,
        focused ? HIG_BLUE : Color(0, 0, 0, 0),
        focused ? 1.6f : 0.0f
    );
}

static void paint_main_window(HWND hwnd, HDC hdc) {
    RECT cr{};
    GetClientRect(hwnd, &cr);
    int w = cr.right - cr.left;
    int h = cr.bottom - cr.top;

    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldB = SelectObject(mem, bmp);

    {
        Gdiplus::Graphics g(mem);
        setup_hq(g);

        // True Apple #000000 grouped canvas + #1C1C1E sidebar
        g.Clear(HIG_BG);
        Gdiplus::SolidBrush sb_br(HIG_SECONDARY_BG);
        g.FillRectangle(&sb_br, 0, 0, SIDEBAR_W, h);
        Gdiplus::Pen sb_sep(HIG_SEPARATOR, 1.0f);
        g.DrawLine(&sb_sep, static_cast<float>(SIDEBAR_W) - 0.5f, 0.0f, static_cast<float>(SIDEBAR_W) - 0.5f, static_cast<float>(h));

        // Sidebar Header
        draw_text_gp(g, L"RedeemFX", 16.0f, 18.0f, 200.0f, 28.0f, 20.0f, Gdiplus::FontStyleBold, HIG_LABEL);

        std::string st_txt;
        bool conn = false;
        {
            std::lock_guard<std::mutex> lk(g_ui_mu);
            st_txt = g_status_text;
            conn = g_connected;
        }
        bool pending = (!conn && (st_txt.find("Authorize") != std::string::npos || st_txt.find("Connecting") != std::string::npos));
        Color dot_col = conn ? HIG_GREEN : (pending ? HIG_ORANGE : HIG_TERTIARY_LBL);
        Gdiplus::SolidBrush dbr(dot_col);
        g.FillEllipse(&dbr, 18.0f, 54.0f, 7.0f, 7.0f);
        draw_text_gp(g, utf8_to_wide(st_txt), 31.0f, 47.0f, 185.0f, 20.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);

        draw_text_gp(g, L"EFFECTS", 16.0f, 84.0f, 200.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
        draw_text_gp(g, L"CHANNEL", 16.0f, 524.0f, 200.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);

        Gdiplus::Pen sep(HIG_SEPARATOR, 1.0f);

        if (g_active_page == PAGE_RULE) {
            if (g_selected_rule < 0 || g_selected_rule >= static_cast<int>(g_local_cfg.rules.size())) {
                draw_text_gp(g, L"Select an effect or tap + New Effect", 256.0f, 290.0f, 580.0f, 28.0f, 15.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL, Gdiplus::StringAlignmentCenter);
            } else {
                EffectKind kind = current_editor_effect_kind();
                std::string title_s = get_ctrl_text(hwnd, IDC_EDT_REWARD);
                if (title_s.empty()) title_s = "Untitled";

                // iOS Large Title header
                draw_text_gp(g, utf8_to_wide(title_s), 260.0f, 18.0f, 440.0f, 32.0f, 24.0f, Gdiplus::FontStyleBold, HIG_LABEL);
                draw_text_gp(g, L"Enabled", 714.0f, 24.0f, 68.0f, 26.0f, 13.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL, Gdiplus::StringAlignmentFar);

                // Section 1: TWITCH
                draw_text_gp(g, L"TWITCH", 274.0f, 62.0f, 200.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                fill_round_rect(g, 260.0f, 82.0f, 576.0f, 92.0f, 12.0f, HIG_SECONDARY_BG);

                draw_text_gp(g, L"Reward", 276.0f, 82.0f, 108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                paint_input_capsule(g, hwnd, IDC_EDT_REWARD, 396, 89, 250, 32);
                g.DrawLine(&sep, 276.0f, 128.0f, 836.0f, 128.0f);

                draw_text_gp(g, L"Cost (pts)", 276.0f, 128.0f, 80.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                paint_input_capsule(g, hwnd, IDC_EDT_COST, 362, 135, 84, 32);
                draw_text_gp(g, L"Bits", 460.0f, 128.0f, 36.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                paint_input_capsule(g, hwnd, IDC_EDT_BITS, 500, 135, 84, 32);
                if (kind == EffectKind::WSpeed || kind == EffectKind::PhonkEdit || kind == EffectKind::EmoteRain || kind == EffectKind::Generic) {
                    draw_text_gp(g, L"Viewer Text", 644.0f, 128.0f, 120.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL, Gdiplus::StringAlignmentFar);
                } else {
                    draw_text_gp(g, L"0 = off · exact Bits cheer", 596.0f, 128.0f, 224.0f, 46.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                }

                // Section 2: Adaptive Target & Timing
                bool is_scene_fx   = (kind == EffectKind::WSpeed || kind == EffectKind::PhonkEdit || kind == EffectKind::BossEdit);
                bool is_meta       = (kind == EffectKind::ToggleAll || kind == EffectKind::RandomEffect);
                bool is_timed_row  = (g_ed_mode == TriggerMode::TimedBurst || kind == EffectKind::EmoteRain || kind == EffectKind::MusorDrop || kind == EffectKind::TomatoSplat);
                bool has_queue_row = is_timed_row && kind != EffectKind::EmoteRain && kind != EffectKind::TomatoSplat && !is_meta;
                const wchar_t *sec2 =
                    (kind == EffectKind::LaserEyes || kind == EffectKind::Bounce || kind == EffectKind::Hasan || kind == EffectKind::FacePunch) ? L"WEBCAM & TIMING" :
                    ((kind == EffectKind::AudioWobble || kind == EffectKind::OctavePitch || kind == EffectKind::LowBitrate) ? L"AUDIO & TIMING" :
                    ((kind == EffectKind::EmoteRain || kind == EffectKind::MusorDrop || kind == EffectKind::TomatoSplat) ? L"OVERLAY & TIMING" :
                    (is_meta ? L"TIMING" : (is_scene_fx ? L"SCENE & TIMING" : L"TARGET & TIMING"))));
                draw_text_gp(g, sec2, 274.0f, 184.0f, 260.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);

                int card2_bottom = has_queue_row ? (g_y_queue_row + 46) : (g_y_trigger_row + 46);
                int card2_h = card2_bottom - 204;
                fill_round_rect(g, 260.0f, 204.0f, 576.0f, static_cast<float>(card2_h), 12.0f, HIG_SECONDARY_BG);

                if (is_scene_fx) {
                    draw_text_gp(g, L"Apply to All Scenes", 276.0f, 204.0f, 260.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    g.DrawLine(&sep, 276.0f, 250.0f, 836.0f, 250.0f);
                    if (!g_ed_all_scenes) {
                        draw_text_gp(g, L"Scene / Source", 276.0f, 250.0f, 112.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                        g.DrawLine(&sep, 276.0f, 296.0f, 836.0f, 296.0f);
                    }
                } else if (kind == EffectKind::TomatoSplat) {
                    draw_text_gp(g, L"Add Overlay to All Scenes", 276.0f, 204.0f, 260.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    g.DrawLine(&sep, 276.0f, 250.0f, 836.0f, 250.0f);
                    draw_text_gp(g, L"Target Webcam", 276.0f, 250.0f, 112.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    g.DrawLine(&sep, 276.0f, 296.0f, 836.0f, 296.0f);
                } else if (kind == EffectKind::EmoteRain || kind == EffectKind::MusorDrop) {
                    draw_text_gp(g, L"Add Overlay to All Scenes", 276.0f, 204.0f, 260.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    g.DrawLine(&sep, 276.0f, 250.0f, 836.0f, 250.0f);
                } else if (is_meta) {
                    // Single trigger row in Card 2
                } else if (kind == EffectKind::AudioWobble || kind == EffectKind::OctavePitch || kind == EffectKind::LowBitrate || kind == EffectKind::Bounce) {
                    const wchar_t *src_lbl = (kind == EffectKind::Bounce) ? L"Webcam" : L"Audio Source";
                    draw_text_gp(g, src_lbl, 276.0f, 204.0f, 112.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    g.DrawLine(&sep, 276.0f, 250.0f, 836.0f, 250.0f);
                } else {
                    draw_text_gp(g, (kind == EffectKind::LaserEyes || kind == EffectKind::Hasan || kind == EffectKind::FacePunch) ? L"Webcam" : L"OBS Source", 276.0f, 204.0f, 108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    g.DrawLine(&sep, 276.0f, 250.0f, 836.0f, 250.0f);
                    draw_text_gp(g, L"OBS Filter", 276.0f, 250.0f, 108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    g.DrawLine(&sep, 276.0f, 296.0f, 836.0f, 296.0f);
                }

                if (kind == EffectKind::EmoteRain || kind == EffectKind::MusorDrop || kind == EffectKind::TomatoSplat) {
                    draw_text_gp(g, L"Duration (s)", 276.0f, static_cast<float>(g_y_trigger_row), 108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    paint_input_capsule(g, hwnd, IDC_EDT_DURATION, 396, g_y_trigger_row + 7, 102, 32);
                    const wchar_t *hint = (kind == EffectKind::MusorDrop)
                        ? L"Matches 6.1s green-screen Musor Drop clip."
                        : (kind == EffectKind::TomatoSplat
                            ? L"Matches 7.8s blue-screen tomato throw + splat."
                            : L"1920x1080 Browser Source at 127.0.0.1:47891");
                    draw_text_gp(g, hint, 512.0f, static_cast<float>(g_y_trigger_row), 312.0f, 46.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                } else {
                    draw_text_gp(g, L"Trigger", 276.0f, static_cast<float>(g_y_trigger_row), 108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    if (g_ed_mode == TriggerMode::TimedBurst) {
                        draw_text_gp(g, L"Duration (s)", 616.0f, static_cast<float>(g_y_trigger_row), 94.0f, 46.0f, 13.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL, Gdiplus::StringAlignmentFar);
                        paint_input_capsule(g, hwnd, IDC_EDT_DURATION, 718, g_y_trigger_row + 7, 102, 32);
                    }
                }
                if (has_queue_row) {
                    g.DrawLine(&sep, 276.0f, static_cast<float>(g_y_queue_row), 836.0f, static_cast<float>(g_y_queue_row));
                    draw_text_gp(g, L"Max Stack (0=∞)", 276.0f, static_cast<float>(g_y_queue_row), 116.0f, 46.0f, 13.5f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    paint_input_capsule(g, hwnd, IDC_EDT_MAX_QUEUE, 396, g_y_queue_row + 7, 102, 32);
                    draw_text_gp(g, L"Cooldown (s)", 616.0f, static_cast<float>(g_y_queue_row), 94.0f, 46.0f, 13.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL, Gdiplus::StringAlignmentFar);
                    paint_input_capsule(g, hwnd, IDC_EDT_COOLDOWN_SEC, 718, g_y_queue_row + 7, 102, 32);
                }

                // Section 3: Adaptive Effect Settings
                if (kind == EffectKind::LaserEyes) {
                    draw_text_gp(g, L"LASER EYES", 274.0f, static_cast<float>(g_y_card3 - 20), 200.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                    fill_round_rect(g, 260.0f, static_cast<float>(g_y_card3), 576.0f, 92.0f, 12.0f, HIG_SECONDARY_BG);
                    draw_text_gp(g, L"Gain Mode",    276.0f, static_cast<float>(g_y_card3),      108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    g.DrawLine(&sep, 276.0f, static_cast<float>(g_y_card3 + 46), 836.0f, static_cast<float>(g_y_card3 + 46));
                    draw_text_gp(g, L"Audio Source", 276.0f, static_cast<float>(g_y_card3 + 46), 108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    const wchar_t *footer = g_ed_laser_full_gain
                        ? L"Full Gain locks lasers to max. Color randomizes (Blue, Red, Yellow) on each trigger."
                        : L"Lasers react to audio volume. Color randomizes (Blue, Red, Yellow) on each trigger.";
                    draw_text_gp(g, footer, 274.0f, static_cast<float>(g_y_card3 + 98), 560.0f, 18.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                } else if (kind == EffectKind::WSpeed) {
                    draw_text_gp(g, L"W SPEED", 274.0f, static_cast<float>(g_y_card3 - 20), 200.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                    fill_round_rect(g, 260.0f, static_cast<float>(g_y_card3), 576.0f, 138.0f, 12.0f, HIG_SECONDARY_BG);
                    draw_text_gp(g, L"Sound Clip",    276.0f, static_cast<float>(g_y_card3),      108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    g.DrawLine(&sep, 276.0f, static_cast<float>(g_y_card3 + 46), 836.0f, static_cast<float>(g_y_card3 + 46));
                    draw_text_gp(g, L"Text Source",   276.0f, static_cast<float>(g_y_card3 + 46), 108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    g.DrawLine(&sep, 276.0f, static_cast<float>(g_y_card3 + 92), 836.0f, static_cast<float>(g_y_card3 + 92));
                    draw_text_gp(g, L"Text Template", 276.0f, static_cast<float>(g_y_card3 + 92), 108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    paint_input_capsule(g, hwnd, IDC_EDT_TEXT_TMPL, 396, g_y_card3 + 99, 424, 32);
                    draw_text_gp(g, L"Supports {input} and {user}. Applies across the entire scene.", 274.0f, static_cast<float>(g_y_card3 + 144), 550.0f, 18.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                } else if (kind == EffectKind::PhonkEdit) {
                    draw_text_gp(g, L"PHONK EDIT", 274.0f, static_cast<float>(g_y_card3 - 20), 200.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                    fill_round_rect(g, 260.0f, static_cast<float>(g_y_card3), 576.0f, 184.0f, 12.0f, HIG_SECONDARY_BG);
                    draw_text_gp(g, L"Sound Clip",       276.0f, static_cast<float>(g_y_card3),       108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    g.DrawLine(&sep, 276.0f, static_cast<float>(g_y_card3 + 46),  836.0f, static_cast<float>(g_y_card3 + 46));
                    draw_text_gp(g, L"Text Source",      276.0f, static_cast<float>(g_y_card3 + 46),  108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    g.DrawLine(&sep, 276.0f, static_cast<float>(g_y_card3 + 92),  836.0f, static_cast<float>(g_y_card3 + 92));
                    draw_text_gp(g, L"Text Template",    276.0f, static_cast<float>(g_y_card3 + 92),  108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    paint_input_capsule(g, hwnd, IDC_EDT_TEXT_TMPL, 396, g_y_card3 + 99, 424, 32);
                    g.DrawLine(&sep, 276.0f, static_cast<float>(g_y_card3 + 138), 836.0f, static_cast<float>(g_y_card3 + 138));
                    draw_text_gp(g, L"Random 9:16 Bars", 276.0f, static_cast<float>(g_y_card3 + 138), 200.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    draw_text_gp(g, L"Shuffles 9 tracks, 10 skulls & random 16:9→9:16 transition. Use {random}, {input}, {user}.", 274.0f, static_cast<float>(g_y_card3 + 188), 556.0f, 18.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                } else if (kind == EffectKind::AudioWobble) {
                    draw_text_gp(g, L"AUDIO WOBBLE (PITCH LFO)", 274.0f, static_cast<float>(g_y_card3 - 20), 260.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                    fill_round_rect(g, 260.0f, static_cast<float>(g_y_card3), 576.0f, 92.0f, 12.0f, HIG_SECONDARY_BG);
                    draw_text_gp(g, L"Style",      276.0f, static_cast<float>(g_y_card3),      108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    g.DrawLine(&sep, 276.0f, static_cast<float>(g_y_card3 + 46), 836.0f, static_cast<float>(g_y_card3 + 46));
                    draw_text_gp(g, L"Speed (Hz)", 276.0f, static_cast<float>(g_y_card3 + 46), 108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    paint_input_capsule(g, hwnd, IDC_EDT_WOBBLE_RATE,  396, g_y_card3 + 53, 102, 32);
                    draw_text_gp(g, L"Depth (±st)", 612.0f, static_cast<float>(g_y_card3 + 46), 98.0f, 46.0f, 13.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL, Gdiplus::StringAlignmentFar);
                    paint_input_capsule(g, hwnd, IDC_EDT_WOBBLE_DEPTH, 718, g_y_card3 + 53, 102, 32);
                    draw_text_gp(g, L"Waves pitch up & down with a vintage LFO/exciter to make tracks or voices sound silly.", 274.0f, static_cast<float>(g_y_card3 + 98), 556.0f, 18.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                } else if (kind == EffectKind::OctavePitch) {
                    draw_text_gp(g, L"PITCH SHIFT", 274.0f, static_cast<float>(g_y_card3 - 20), 220.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                    fill_round_rect(g, 260.0f, static_cast<float>(g_y_card3), 576.0f, 92.0f, 12.0f, HIG_SECONDARY_BG);
                    draw_text_gp(g, L"Direction", 276.0f, static_cast<float>(g_y_card3),      108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    g.DrawLine(&sep, 276.0f, static_cast<float>(g_y_card3 + 46), 836.0f, static_cast<float>(g_y_card3 + 46));
                    draw_text_gp(g, L"Semitones", 276.0f, static_cast<float>(g_y_card3 + 46), 108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    paint_input_capsule(g, hwnd, IDC_EDT_PITCH_SEMITONES, 396, g_y_card3 + 53, 102, 32);
                    draw_text_gp(g, L"0.5–12.0 st (5 = ±5 semitones, 12 = ±1 octave).", 512.0f, static_cast<float>(g_y_card3 + 46), 310.0f, 46.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                    draw_text_gp(g, L"Real-time pitch shift (+ or - configurable semitones) for the redeem duration.", 274.0f, static_cast<float>(g_y_card3 + 98), 560.0f, 18.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                } else if (kind == EffectKind::LowBitrate) {
                    draw_text_gp(g, L"LOW BITRATE MIC (CODEC)", 274.0f, static_cast<float>(g_y_card3 - 20), 260.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                    fill_round_rect(g, 260.0f, static_cast<float>(g_y_card3), 576.0f, 46.0f, 12.0f, HIG_SECONDARY_BG);
                    draw_text_gp(g, L"Bitrate (kbps)", 276.0f, static_cast<float>(g_y_card3), 112.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    paint_input_capsule(g, hwnd, IDC_EDT_BITRATE_KBPS, 396, g_y_card3 + 7, 102, 32);
                    draw_text_gp(g, L"4–32 kbps (8 = crunchy compressed potato mic).", 512.0f, static_cast<float>(g_y_card3), 310.0f, 46.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                    draw_text_gp(g, L"Simulates ultra-low-bitrate mic compression & aliasing. Click Generate Assets to attach.", 274.0f, static_cast<float>(g_y_card3 + 52), 560.0f, 18.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                } else if (kind == EffectKind::Bounce) {
                    draw_text_gp(g, L"WEBCAM BOUNCE", 274.0f, static_cast<float>(g_y_card3 - 20), 200.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                    fill_round_rect(g, 260.0f, static_cast<float>(g_y_card3), 576.0f, 92.0f, 12.0f, HIG_SECONDARY_BG);
                    draw_text_gp(g, L"Style", 276.0f, static_cast<float>(g_y_card3),      108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    g.DrawLine(&sep, 276.0f, static_cast<float>(g_y_card3 + 46), 836.0f, static_cast<float>(g_y_card3 + 46));
                    draw_text_gp(g, L"Speed", 276.0f, static_cast<float>(g_y_card3 + 46), 108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    paint_input_capsule(g, hwnd, IDC_EDT_BOUNCE_SPD, 396, g_y_card3 + 53, 102, 32);
                    draw_text_gp(g, L"1–30 (DVD bounce speed in 1920x1080 space).", 512.0f, static_cast<float>(g_y_card3 + 46), 310.0f, 46.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                    draw_text_gp(g, L"Random DVD launch angle; corner hit = 2x duration + Nice Shot WAV. Click Generate Assets for audio.", 274.0f, static_cast<float>(g_y_card3 + 98), 558.0f, 18.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                } else if (kind == EffectKind::Hasan) {
                    draw_text_gp(g, L"HASAN", 274.0f, static_cast<float>(g_y_card3 - 20), 200.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                    fill_round_rect(g, 260.0f, static_cast<float>(g_y_card3), 576.0f, 46.0f, 12.0f, HIG_SECONDARY_BG);
                    draw_text_gp(g, L"Sound Clip", 276.0f, static_cast<float>(g_y_card3), 108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    draw_text_gp(g, L"High-contrast storm sky + laser eyes + chaotic zoom slams. Audio defaults to -12 dB.", 274.0f, static_cast<float>(g_y_card3 + 52), 560.0f, 18.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                } else if (kind == EffectKind::FacePunch) {
                    draw_text_gp(g, L"FACE PUNCH", 274.0f, static_cast<float>(g_y_card3 - 20), 200.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                    fill_round_rect(g, 260.0f, static_cast<float>(g_y_card3), 576.0f, 46.0f, 12.0f, HIG_SECONDARY_BG);
                    draw_text_gp(g, L"Sound Clip", 276.0f, static_cast<float>(g_y_card3), 108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    draw_text_gp(g, L"Punch gloves video plays automatically; Sound Clip is optional. Click Generate Assets first.", 274.0f, static_cast<float>(g_y_card3 + 52), 560.0f, 18.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                } else if (kind == EffectKind::TomatoSplat) {
                    draw_text_gp(g, L"Throws 2–4 stacking blue-screen tomatoes per redeem with varied & extra-large splats.", 274.0f, static_cast<float>(g_y_card3 - 14), 560.0f, 18.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                    draw_text_gp(g, L"Pick your Webcam above to aim at it, or leave blank for full-screen. Click Generate Assets first.", 274.0f, static_cast<float>(g_y_card3 + 6), 560.0f, 18.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                } else if (kind == EffectKind::ToggleAll || kind == EffectKind::RandomEffect) {
                    int ready_cnt = 0;
                    for (const auto &rc : g_local_cfg.rules) {
                        if (!rc.enabled) continue;
                        EffectKind rk = detect_effect_kind(rc);
                        if (rk == EffectKind::ToggleAll || rk == EffectKind::RandomEffect) continue;
                        if (rk == EffectKind::WSpeed || rk == EffectKind::PhonkEdit || rk == EffectKind::BossEdit ||
                            rk == EffectKind::EmoteRain || rk == EffectKind::MusorDrop || rk == EffectKind::TomatoSplat) {
                            if (rc.apply_all_scenes || !rc.target_source.empty()) ++ready_cnt;
                        } else if (!rc.target_source.empty()) {
                            ++ready_cnt;
                        }
                    }
                    std::wstring cnt_msg = L"Configured effect pool: " + std::to_wstring(ready_cnt) + L" ready effect(s). Skips unconfigured rules & meta-effects.";
                    const wchar_t *desc = (kind == EffectKind::ToggleAll)
                        ? L"Triggers every enabled effect at once (or toggles all ON/OFF together in Toggle mode)."
                        : L"Randomly rolls one enabled & configured effect on each redeem/cheer (avoids repeats).";
                    draw_text_gp(g, desc, 274.0f, static_cast<float>(g_y_card3 - 12), 560.0f, 18.0f, 12.5f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    draw_text_gp(g, cnt_msg, 274.0f, static_cast<float>(g_y_card3 + 12), 560.0f, 18.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                } else if (kind == EffectKind::EmoteRain) {
                    draw_text_gp(g, L"EMOTE RAIN (TWITCH / BTTV / 7TV)", 274.0f, static_cast<float>(g_y_card3 - 20), 280.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                    fill_round_rect(g, 260.0f, static_cast<float>(g_y_card3), 576.0f, 46.0f, 12.0f, HIG_SECONDARY_BG);
                    draw_text_gp(g, L"Emote Count", 276.0f, static_cast<float>(g_y_card3), 108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    paint_input_capsule(g, hwnd, IDC_EDT_RAIN_COUNT, 396, g_y_card3 + 7, 102, 32);
                    draw_text_gp(g, L"Size (px)", 616.0f, static_cast<float>(g_y_card3), 94.0f, 46.0f, 13.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL, Gdiplus::StringAlignmentFar);
                    paint_input_capsule(g, hwnd, IDC_EDT_RAIN_SIZE, 718, g_y_card3 + 7, 102, 32);
                    draw_text_gp(g, L"Randomizes Rain / Burst / Fountain / Cannon / Bounce styles instantly. Click Generate Assets first.", 274.0f, static_cast<float>(g_y_card3 + 52), 560.0f, 18.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                } else if (kind == EffectKind::BossEdit) {
                    draw_text_gp(g, L"BOSS TIKTOK EDIT + LIVE CAPTIONS", 274.0f, static_cast<float>(g_y_card3 - 20), 290.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                    fill_round_rect(g, 260.0f, static_cast<float>(g_y_card3), 576.0f, 92.0f, 12.0f, HIG_SECONDARY_BG);
                    draw_text_gp(g, L"Sound Clip",  276.0f, static_cast<float>(g_y_card3),      108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    g.DrawLine(&sep, 276.0f, static_cast<float>(g_y_card3 + 46), 836.0f, static_cast<float>(g_y_card3 + 46));
                    draw_text_gp(g, L"Caption Mic", 276.0f, static_cast<float>(g_y_card3 + 46), 108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                    draw_text_gp(g, L"Pick your Windows mic for live CapCut captions (overlay at 127.0.0.1:47891/boss-edit).", 274.0f, static_cast<float>(g_y_card3 + 98), 560.0f, 18.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                } else if (kind == EffectKind::MusorDrop) {
                    draw_text_gp(g, L"Gently dips other OBS audio (-5 dB), adds 10% solid black dim, plays chroma-keyed Musor Drop,", 274.0f, static_cast<float>(g_y_card3 - 14), 560.0f, 18.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                    draw_text_gp(g, L"then automatically restores every audio source back to its exact original volume.", 274.0f, static_cast<float>(g_y_card3 + 6), 560.0f, 18.0f, 12.0f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                } else {
                    draw_text_gp(g, L"MEDIA", 274.0f, static_cast<float>(g_y_card3 - 20), 200.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
                    fill_round_rect(g, 260.0f, static_cast<float>(g_y_card3), 576.0f, 46.0f, 12.0f, HIG_SECONDARY_BG);
                    draw_text_gp(g, L"Sound Clip", 276.0f, static_cast<float>(g_y_card3), 108.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
                }
            }
        } else if (g_active_page == PAGE_REWARDS) {
            draw_text_gp(g, L"All Rewards", 260.0f, 18.0f, 400.0f, 32.0f, 24.0f, Gdiplus::FontStyleBold, HIG_LABEL);
            draw_text_gp(g, L"TWITCH CHANNEL POINTS", 274.0f, 62.0f, 300.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
            fill_round_rect(g, 260.0f, 82.0f, 576.0f, 536.0f, 12.0f, HIG_SECONDARY_BG);
        } else if (g_active_page == PAGE_SETUP) {
            draw_text_gp(g, L"Setup", 260.0f, 18.0f, 400.0f, 32.0f, 24.0f, Gdiplus::FontStyleBold, HIG_LABEL);

            // Card 1: Twitch Account
            draw_text_gp(g, L"TWITCH ACCOUNT", 274.0f, 60.0f, 220.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
            fill_round_rect(g, 260.0f, 80.0f, 576.0f, 140.0f, 12.0f, HIG_SECONDARY_BG);
            draw_text_gp(g, L"Client ID", 276.0f, 80.0f, 86.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);
            paint_input_capsule(g, hwnd, IDC_EDT_CLIENT_ID, 368, 87, 368, 32);
            g.DrawLine(&sep, 276.0f, 174.0f, 836.0f, 174.0f);
            draw_text_gp(g, L"Auto-connect on launch", 276.0f, 174.0f, 260.0f, 46.0f, 14.0f, Gdiplus::FontStyleRegular, HIG_LABEL);

            // Card 2: Activity
            draw_text_gp(g, L"ACTIVITY", 274.0f, 238.0f, 200.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, HIG_SECONDARY_LBL);
            fill_round_rect(g, 260.0f, 258.0f, 576.0f, 416.0f, 12.0f, HIG_SECONDARY_BG);
        }
    }

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldB);
    DeleteObject(bmp);
    DeleteDC(mem);
}

// -----------------------------------------------------------------------------
// Window Procedure
// -----------------------------------------------------------------------------

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            BOOL dark = TRUE;
            DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));

            g_font_edit = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
            g_font_mono = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");

            g_br_bg    = CreateSolidBrush(CREF_BG);
            g_br_card  = CreateSolidBrush(CREF_CARD);
            g_br_field = CreateSolidBrush(CREF_FIELD);

            HINSTANCE hInst = GetModuleHandleW(nullptr);
            auto mk = [&](const wchar_t *cls, const wchar_t *txt, DWORD style, int x, int y, int w, int h, int id, HFONT f = nullptr, bool dark_scroll = false) {
                HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style, x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
                if (c) {
                    if (f) SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);
                    if (dark_scroll) SetWindowTheme(c, L"DarkMode_Explorer", nullptr);
                }
                return c;
            };

            // Sidebar
            HWND rules_lb = mk(L"LISTBOX", L"", LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_TABSTOP, 12, 106, 208, 350, IDC_RULES_LIST, g_font_edit, true);
            SendMessageW(rules_lb, LB_SETITEMHEIGHT, 0, 48);
            mk(L"BUTTON", L"+ New Effect", BS_OWNERDRAW | WS_TABSTOP, 12, 466, 208, 36, IDC_BTN_ADD_RULE);
            mk(L"BUTTON", L"All Rewards",  BS_OWNERDRAW | WS_TABSTOP, 12, 548, 208, 40, IDC_NAV_REWARDS);
            mk(L"BUTTON", L"Setup",        BS_OWNERDRAW | WS_TABSTOP, 12, 594, 208, 40, IDC_NAV_SETUP);

            // Page 0: Rule Editor
            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 790, 24, 46, 26, IDC_TOG_ENABLED);
            mk(L"EDIT",   L"", ES_AUTOHSCROLL | WS_TABSTOP, 406, 95, 230, 20, IDC_EDT_REWARD, g_font_edit);
            mk(L"BUTTON", L"Pick",   BS_OWNERDRAW | WS_TABSTOP, 654, 89, 64, 32, IDC_BTN_PICK_REWARD);
            mk(L"BUTTON", L"Create", BS_OWNERDRAW | WS_TABSTOP, 726, 89, 94, 32, IDC_BTN_CREATE_ONE);
            mk(L"EDIT",   L"", ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP, 372, 141, 64, 20, IDC_EDT_COST, g_font_edit);
            mk(L"EDIT",   L"", ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP, 510, 141, 64, 20, IDC_EDT_BITS, g_font_edit);
            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 774, 138, 46, 26, IDC_TOG_REQ_INPUT);

            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 774, 214, 46, 26, IDC_TOG_ALL_SCENES);
            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 396, 211, 424, 32, IDC_PKR_SOURCE);
            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 396, 257, 424, 32, IDC_PKR_FILTER);
            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 396, 303, 196, 32, IDC_SEG_MODE);
            mk(L"EDIT",   L"", ES_AUTOHSCROLL | WS_TABSTOP, 728, 309, 82, 20, IDC_EDT_DURATION, g_font_edit);
            mk(L"EDIT",   L"", ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP, 406, 355, 82, 20, IDC_EDT_MAX_QUEUE, g_font_edit);
            mk(L"EDIT",   L"", ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP, 728, 355, 82, 20, IDC_EDT_COOLDOWN_SEC, g_font_edit);

            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 396, 385, 260, 32, IDC_SEG_LASER_GAIN);
            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 396, 431, 424, 32, IDC_PKR_LASER_AUDIO);

            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 396, 385, 424, 32, IDC_PKR_SOUND_CLIP);
            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 396, 431, 424, 32, IDC_PKR_TEXT_SRC);
            mk(L"EDIT",   L"", ES_AUTOHSCROLL | WS_TABSTOP, 406, 483, 404, 20, IDC_EDT_TEXT_TMPL, g_font_edit);
            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 774, 526,  46, 26, IDC_TOG_MOBILE_BARS);

            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 396, 339, 260, 32, IDC_SEG_WOBBLE_STYLE);
            mk(L"EDIT",   L"", ES_AUTOHSCROLL | WS_TABSTOP, 406, 391,  82, 20, IDC_EDT_WOBBLE_RATE,  g_font_edit);
            mk(L"EDIT",   L"", ES_AUTOHSCROLL | WS_TABSTOP, 728, 391,  82, 20, IDC_EDT_WOBBLE_DEPTH, g_font_edit);

            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 396, 339, 260, 32, IDC_SEG_OCTAVE_DIR);
            mk(L"EDIT",   L"", ES_AUTOHSCROLL | WS_TABSTOP, 406, 391,  82, 20, IDC_EDT_PITCH_SEMITONES, g_font_edit);
            mk(L"EDIT",   L"", ES_AUTOHSCROLL | WS_TABSTOP, 406, 345,  82, 20, IDC_EDT_BITRATE_KBPS,    g_font_edit);

            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 396, 339, 260, 32, IDC_SEG_BOUNCE_STYLE);
            mk(L"EDIT",   L"", ES_AUTOHSCROLL | WS_TABSTOP, 406, 391,  82, 20, IDC_EDT_BOUNCE_SPD, g_font_edit);

            mk(L"EDIT",   L"", ES_AUTOHSCROLL | WS_TABSTOP, 406, 345,  82, 20, IDC_EDT_RAIN_COUNT, g_font_edit);
            mk(L"EDIT",   L"", ES_AUTOHSCROLL | WS_TABSTOP, 728, 345,  82, 20, IDC_EDT_RAIN_SIZE,  g_font_edit);
            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP,   396, 385, 424, 32, IDC_PKR_BOSS_MIC);

            mk(L"BUTTON", L"Save",            BS_OWNERDRAW | WS_TABSTOP, 260, 636,  82, 38, IDC_BTN_SAVE_RULE);
            mk(L"BUTTON", L"Test",            BS_OWNERDRAW | WS_TABSTOP, 350, 636,  76, 38, IDC_BTN_TEST_RULE);
            mk(L"BUTTON", L"Duplicate",       BS_OWNERDRAW | WS_TABSTOP, 434, 636,  98, 38, IDC_BTN_DUP_RULE);
            mk(L"BUTTON", L"Generate Assets", BS_OWNERDRAW | WS_TABSTOP, 540, 636, 140, 38, IDC_BTN_GEN_ASSETS);
            mk(L"BUTTON", L"Delete",          BS_OWNERDRAW | WS_TABSTOP, 748, 636,  88, 38, IDC_BTN_DEL_RULE);

            // Page 1: All Rewards
            mk(L"BUTTON", L"Refresh", BS_OWNERDRAW | WS_TABSTOP, 750, 20, 86, 32, IDC_BTN_REFRESH_RW);
            HWND rw_lb = mk(L"LISTBOX", L"", LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_TABSTOP, 268, 90, 560, 520, IDC_TWITCH_LIST, g_font_edit, true);
            SendMessageW(rw_lb, LB_SETITEMHEIGHT, 0, 52);
            mk(L"BUTTON", L"Map Selected",        BS_OWNERDRAW | WS_TABSTOP, 260, 636, 156, 38, IDC_BTN_MAP_REWARD);
            mk(L"BUTTON", L"Auto-Create Missing", BS_OWNERDRAW | WS_TABSTOP, 428, 636, 186, 38, IDC_BTN_CREATE_ALL);

            // Page 2: Setup
            mk(L"EDIT",   L"", ES_AUTOHSCROLL | WS_TABSTOP, 378, 93, 348, 20, IDC_EDT_CLIENT_ID, g_font_edit);
            mk(L"BUTTON", L"Get ID",         BS_OWNERDRAW | WS_TABSTOP, 744, 87, 76, 32, IDC_BTN_DEVCONSOLE);
            mk(L"BUTTON", L"Connect Twitch", BS_OWNERDRAW | WS_TABSTOP, 276, 130, 156, 34, IDC_BTN_CONNECT);
            mk(L"BUTTON", L"Reconnect",      BS_OWNERDRAW | WS_TABSTOP, 442, 130, 110, 34, IDC_BTN_RECONNECT);
            mk(L"BUTTON", L"Disconnect",     BS_OWNERDRAW | WS_TABSTOP, 562, 130, 112, 34, IDC_BTN_DISCONNECT);
            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 774, 184, 46, 26, IDC_TOG_AUTOCONN);

            mk(L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | WS_VSCROLL, 272, 268, 552, 396, IDC_LOG_BOX, g_font_mono, true);

            // Load config
            if (g_cb.get_config) g_local_cfg = g_cb.get_config();
            else g_local_cfg = make_default_config();

            set_ctrl_text(hwnd, IDC_EDT_CLIENT_ID, g_local_cfg.client_id);
            g_ed_auto_connect = g_local_cfg.auto_connect;

            refresh_obs_caches();

            if (!g_local_cfg.rules.empty()) {
                load_rule_into_editor(hwnd, 0);
            } else {
                g_active_page = PAGE_SETUP;
                update_page_visibility(hwnd);
            }
            sync_log_and_status(hwnd);
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            paint_main_window(hwnd, hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, CREF_LABEL);
            SetBkColor(hdc, CREF_FIELD);
            return reinterpret_cast<LRESULT>(g_br_field);
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            HWND ctrl = reinterpret_cast<HWND>(lp);
            if (GetDlgCtrlID(ctrl) == IDC_LOG_BOX) {
                SetTextColor(hdc, CREF_LOG_TXT);
                SetBkColor(hdc, CREF_CARD);
                return reinterpret_cast<LRESULT>(g_br_card);
            }
            SetTextColor(hdc, CREF_LABEL);
            SetBkColor(hdc, CREF_BG);
            return reinterpret_cast<LRESULT>(g_br_bg);
        }
        case WM_CTLCOLORLISTBOX: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetBkColor(hdc, CREF_CARD);
            return reinterpret_cast<LRESULT>(g_br_card);
        }
        case WM_DRAWITEM: {
            const auto *dis = reinterpret_cast<const DRAWITEMSTRUCT *>(lp);
            if (!dis) return DefWindowProcW(hwnd, msg, wp, lp);
            if (dis->CtlType == ODT_BUTTON) {
                draw_owner_button(dis);
                return TRUE;
            }
            if (dis->CtlType == ODT_LISTBOX) {
                draw_owner_listbox_item(dis);
                return TRUE;
            }
            return DefWindowProcW(hwnd, msg, wp, lp);
        }
        case WM_TRFX_SYNC:
            sync_log_and_status(hwnd);
            return 0;
        case WM_COMMAND: {
            int id = LOWORD(wp);
            int code = HIWORD(wp);

            if (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (id == IDC_EDT_REWARD && code == EN_CHANGE) {
                update_page_visibility(hwnd);
                return 0;
            }

            if (id == IDC_RULES_LIST && code == LBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(GetDlgItem(hwnd, IDC_RULES_LIST), LB_GETCURSEL, 0, 0));
                if (sel >= 0 && sel < static_cast<int>(g_local_cfg.rules.size())) {
                    load_rule_into_editor(hwnd, sel);
                }
                return 0;
            }

            if (id == IDC_NAV_REWARDS) {
                g_active_page = PAGE_REWARDS;
                refresh_rules_listbox(hwnd);
                refresh_twitch_rewards_listbox(hwnd);
                update_page_visibility(hwnd);
                return 0;
            }
            if (id == IDC_NAV_SETUP) {
                refresh_obs_caches();
                g_active_page = PAGE_SETUP;
                refresh_rules_listbox(hwnd);
                update_page_visibility(hwnd);
                return 0;
            }

            if (id == IDC_BTN_ADD_RULE) {
                std::vector<std::string> presets = {
                    "Tomato Splat",
                    "Face Punch",
                    "All Effects",
                    "Random Effect",
                    "Boss Edit",
                    "Musor Drop",
                    "Emote Rain",
                    "HASAN",
                    "8kbps Mic (Low Bitrate)",
                    "Pitch Up",
                    "Pitch Down",
                    "Audio Wobble",
                    "Phonk Edit",
                    "Webcam Bounce",
                    "W Speed",
                    "Laser Eyes",
                    "Custom Effect"
                };
                show_ios_picker_popup(hwnd, GetDlgItem(hwnd, id), presets, "", false, [hwnd](const std::string &picked) {
                    RedeemRule r;
                    r.enabled     = true;
                    r.reward_cost = 500;
                    r.mode        = TriggerMode::TimedBurst;
                    if (picked == "Tomato Splat") {
                        r.reward_title        = "Tomato Splat";
                        r.reward_cost         = 400;
                        r.apply_all_scenes    = true;
                        r.filter_name         = "Tomato Splat Video";
                        r.duration_sec        = 7.8;
                    } else if (picked == "Face Punch") {
                        r.reward_title        = "Face Punch";
                        r.filter_name         = "[Face Tracking] Face Punch (Shadertastic)";
                        r.duration_sec        = 5.4;
                        r.audio_source        = "";
                    } else if (picked == "All Effects") {
                        r.reward_title        = "All Effects";
                        r.reward_cost         = 2500;
                        r.filter_name         = "All Effects";
                        r.duration_sec        = 10.0;
                    } else if (picked == "Random Effect") {
                        r.reward_title        = "Random Effect";
                        r.filter_name         = "Random Effect";
                        r.duration_sec        = 10.0;
                    } else if (picked == "Boss Edit") {
                        r.reward_title        = "Boss Edit";
                        r.apply_all_scenes    = true;
                        r.filter_name         = "[TikTok] Boss Edit (Shadertastic)";
                        r.duration_sec        = 15.0;
                        r.audio_source        = "Boss Edit Audio";
                    } else if (picked == "Musor Drop") {
                        r.reward_title        = "Musor Drop";
                        r.apply_all_scenes    = true;
                        r.filter_name         = "Musor Drop Video";
                        r.duration_sec        = 6.1;
                    } else if (picked == "Emote Rain") {
                        r.reward_title        = "Emote Rain";
                        r.reward_cost         = 300;
                        r.require_viewer_text = true;
                        r.apply_all_scenes    = true;
                        r.filter_name         = "Emote Rain Overlay";
                        r.duration_sec        = 6.0;
                        r.emote_rain_count    = 65;
                        r.emote_rain_size     = 96;
                    } else if (picked == "HASAN") {
                        r.reward_title      = "HASAN";
                        r.filter_name       = "[Face Tracking] HASAN (Shadertastic)";
                        r.duration_sec      = 10.0;
                        r.audio_source      = "HASAN Audio";
                    } else if (picked == "8kbps Mic (Low Bitrate)") {
                        r.reward_title      = "8kbps Mic";
                        r.reward_cost       = 400;
                        r.filter_name       = "[RedeemFX] Low Bitrate Mic (8 kbps)";
                        r.duration_sec      = 15.0;
                        r.bitrate_kbps      = 8.0;
                    } else if (picked == "Pitch Up") {
                        r.reward_title      = "Pitch Up";
                        r.filter_name       = "[RedeemFX] Octave Pitch Shift";
                        r.duration_sec      = 15.0;
                        r.octave_down       = false;
                        r.pitch_semitones   = 5.0;
                    } else if (picked == "Pitch Down") {
                        r.reward_title      = "Pitch Down";
                        r.filter_name       = "[RedeemFX] Octave Pitch Shift";
                        r.duration_sec      = 15.0;
                        r.octave_down       = true;
                        r.pitch_semitones   = 5.0;
                    } else if (picked == "Audio Wobble") {
                        r.reward_title      = "Audio Wobble";
                        r.filter_name       = "[RedeemFX] Audio Wobble (Pitch LFO)";
                        r.duration_sec      = 15.0;
                        r.wobble_rate       = 3.5;
                        r.wobble_depth      = 3.5;
                        r.wobble_chaotic    = false;
                    } else if (picked == "Phonk Edit") {
                        r.reward_title      = "Phonk Edit";
                        r.filter_name       = "[Phonk] Phonk Edit (Shadertastic)";
                        r.apply_all_scenes  = true;
                        r.duration_sec      = 3.0;
                        r.audio_source      = "Phonk Audio";
                        r.text_source       = "Phonk Text";
                        r.text_template     = "{random}";
                        r.phonk_mobile_bars = true;
                    } else if (picked == "Webcam Bounce") {
                        r.reward_title      = "Webcam Bounce";
                        r.filter_name       = "Webcam Bounce";
                        r.duration_sec      = 10.0;
                        r.bounce_throw_mode = false;
                        r.bounce_speed      = 6.0;
                    } else if (picked == "W Speed") {
                        r.reward_title      = "W Speed";
                        r.filter_name       = "[CapCut] W Speed Slow-Mo (Shadertastic)";
                        r.apply_all_scenes  = true;
                        r.duration_sec      = 4.35;
                        r.audio_source      = "W Speed Audio";
                        r.text_source       = "W Speed Text";
                        r.text_template     = "*W SPEED*";
                    } else if (picked == "Laser Eyes") {
                        r.reward_title      = "Laser Eyes";
                        r.filter_name       = "[Face Tracking] Overdrive Laser Eyes (Shadertastic)";
                        r.duration_sec      = 15.0;
                        r.laser_full_gain   = false;
                    } else {
                        r.reward_title      = "New Effect";
                        r.filter_name       = "";
                        r.duration_sec      = 5.0;
                    }
                    r.max_queue_size = default_max_queue_for_rule(r);
                    r.cooldown_sec   = 210;
                    g_local_cfg.rules.push_back(r);
                    load_rule_into_editor(hwnd, static_cast<int>(g_local_cfg.rules.size()) - 1);
                    save_config_now(hwnd);
                });
                return 0;
            }

            // Switches
            if (id == IDC_TOG_ENABLED) {
                g_ed_enabled = !g_ed_enabled;
                InvalidateRect(GetDlgItem(hwnd, id), nullptr, FALSE);
                return 0;
            }
            if (id == IDC_TOG_REQ_INPUT) {
                g_ed_req_input = !g_ed_req_input;
                InvalidateRect(GetDlgItem(hwnd, id), nullptr, FALSE);
                return 0;
            }
            if (id == IDC_TOG_ALL_SCENES) {
                g_ed_all_scenes = !g_ed_all_scenes;
                update_page_visibility(hwnd);
                InvalidateRect(GetDlgItem(hwnd, id), nullptr, FALSE);
                return 0;
            }
            if (id == IDC_TOG_AUTOCONN) {
                g_ed_auto_connect = !g_ed_auto_connect;
                save_config_now(hwnd);
                InvalidateRect(GetDlgItem(hwnd, id), nullptr, FALSE);
                return 0;
            }
            if (id == IDC_TOG_MOBILE_BARS) {
                g_ed_mobile_bars = !g_ed_mobile_bars;
                InvalidateRect(GetDlgItem(hwnd, id), nullptr, FALSE);
                return 0;
            }

            // Segmented controls
            if (id == IDC_SEG_MODE) {
                HWND hSeg = GetDlgItem(hwnd, id);
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hSeg, &pt);
                RECT rc{};
                GetClientRect(hSeg, &rc);
                g_ed_mode = (pt.x >= (rc.right / 2)) ? TriggerMode::Toggle : TriggerMode::TimedBurst;
                update_page_visibility(hwnd);
                InvalidateRect(hSeg, nullptr, FALSE);
                return 0;
            }
            if (id == IDC_SEG_LASER_GAIN) {
                HWND hSeg = GetDlgItem(hwnd, id);
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hSeg, &pt);
                RECT rc{};
                GetClientRect(hSeg, &rc);
                g_ed_laser_full_gain = (pt.x >= (rc.right / 2));
                InvalidateRect(hSeg, nullptr, FALSE);
                InvalidateRect(GetDlgItem(hwnd, IDC_PKR_LASER_AUDIO), nullptr, FALSE);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (id == IDC_SEG_WOBBLE_STYLE) {
                HWND hSeg = GetDlgItem(hwnd, id);
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hSeg, &pt);
                RECT rc{};
                GetClientRect(hSeg, &rc);
                g_ed_wobble_chaotic = (pt.x >= (rc.right / 2));
                InvalidateRect(hSeg, nullptr, FALSE);
                return 0;
            }
            if (id == IDC_SEG_OCTAVE_DIR) {
                HWND hSeg = GetDlgItem(hwnd, id);
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hSeg, &pt);
                RECT rc{};
                GetClientRect(hSeg, &rc);
                g_ed_octave_down = (pt.x >= (rc.right / 2));
                InvalidateRect(hSeg, nullptr, FALSE);
                return 0;
            }
            if (id == IDC_SEG_BOUNCE_STYLE) {
                HWND hSeg = GetDlgItem(hwnd, id);
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hSeg, &pt);
                RECT rc{};
                GetClientRect(hSeg, &rc);
                g_ed_bounce_throw = (pt.x >= (rc.right / 2));
                InvalidateRect(hSeg, nullptr, FALSE);
                return 0;
            }

            // Popover pickers
            if (id == IDC_BTN_PICK_REWARD) {
                std::vector<std::string> titles;
                {
                    std::lock_guard<std::mutex> lk(g_ui_mu);
                    for (const auto &rw : g_rewards_cache) titles.push_back(rw.title);
                }
                if (titles.empty()) {
                    MessageBoxW(hwnd, L"No Twitch rewards loaded yet.\nConnect Twitch in Setup first.", L"RedeemFX", MB_OK | MB_ICONINFORMATION);
                    return 0;
                }
                show_ios_picker_popup(hwnd, GetDlgItem(hwnd, id), titles, get_ctrl_text(hwnd, IDC_EDT_REWARD), false, [hwnd](const std::string &picked) {
                    set_ctrl_text(hwnd, IDC_EDT_REWARD, picked);
                    std::lock_guard<std::mutex> lk(g_ui_mu);
                    for (const auto &rw : g_rewards_cache) {
                        if (rw.title == picked) {
                            set_ctrl_text(hwnd, IDC_EDT_COST, std::to_string(rw.cost));
                            g_ed_req_input = rw.is_user_input_required;
                            break;
                        }
                    }
                    update_page_visibility(hwnd);
                });
                return 0;
            }
            if (id == IDC_PKR_SOURCE) {
                refresh_obs_caches();
                EffectKind ek = current_editor_effect_kind();
                bool pick_audio = (ek == EffectKind::AudioWobble || ek == EffectKind::OctavePitch || ek == EffectKind::LowBitrate);
                const auto &list = pick_audio ? g_cached_sources.audio_inputs : g_cached_sources.all_sources;
                show_ios_picker_popup(hwnd, GetDlgItem(hwnd, id), list, g_ed_source, true, [hwnd](const std::string &picked) {
                    g_ed_source = picked;
                    g_cached_filters = ObsExecutor::list_obs_filters_for_source(g_ed_source);
                    InvalidateRect(GetDlgItem(hwnd, IDC_PKR_SOURCE), nullptr, FALSE);
                });
                return 0;
            }
            if (id == IDC_PKR_FILTER) {
                g_cached_filters = ObsExecutor::list_obs_filters_for_source(g_ed_source);
                show_ios_picker_popup(hwnd, GetDlgItem(hwnd, id), g_cached_filters, g_ed_filter, true, [hwnd](const std::string &picked) {
                    g_ed_filter = picked;
                    update_page_visibility(hwnd);
                });
                return 0;
            }
            if (id == IDC_PKR_LASER_AUDIO) {
                refresh_obs_caches();
                show_ios_picker_popup(hwnd, GetDlgItem(hwnd, id), g_cached_sources.audio_inputs, g_ed_laser_audio, true, [hwnd](const std::string &picked) {
                    g_ed_laser_audio = picked;
                    InvalidateRect(GetDlgItem(hwnd, IDC_PKR_LASER_AUDIO), nullptr, FALSE);
                });
                return 0;
            }
            if (id == IDC_PKR_SOUND_CLIP) {
                refresh_obs_caches();
                show_ios_picker_popup(hwnd, GetDlgItem(hwnd, id), g_cached_sources.media_sources, g_ed_sound_clip, true, [hwnd](const std::string &picked) {
                    g_ed_sound_clip = picked;
                    InvalidateRect(GetDlgItem(hwnd, IDC_PKR_SOUND_CLIP), nullptr, FALSE);
                });
                return 0;
            }
            if (id == IDC_PKR_BOSS_MIC) {
                std::vector<std::string> mics = LiveCaptioner::list_mic_devices();
                show_ios_picker_popup(hwnd, GetDlgItem(hwnd, id), mics, g_ed_boss_mic, true, [hwnd](const std::string &picked) {
                    g_ed_boss_mic = picked;
                    InvalidateRect(GetDlgItem(hwnd, IDC_PKR_BOSS_MIC), nullptr, FALSE);
                });
                return 0;
            }
            if (id == IDC_PKR_TEXT_SRC) {
                refresh_obs_caches();
                show_ios_picker_popup(hwnd, GetDlgItem(hwnd, id), g_cached_sources.text_sources, g_ed_text_source, true, [hwnd](const std::string &picked) {
                    g_ed_text_source = picked;
                    InvalidateRect(GetDlgItem(hwnd, IDC_PKR_TEXT_SRC), nullptr, FALSE);
                });
                return 0;
            }

            // Actions
            if (id == IDC_BTN_SAVE_RULE) {
                if (g_selected_rule >= 0 && g_selected_rule < static_cast<int>(g_local_cfg.rules.size())) {
                    RedeemRule updated = collect_rule_from_editor(hwnd);
                    g_local_cfg.rules[static_cast<size_t>(g_selected_rule)] = updated;
                    save_config_now(hwnd);
                    EffectKind k = detect_effect_kind(updated);
                    if (k == EffectKind::LaserEyes) {
                        ObsExecutor::apply_laser_eyes_settings(updated);
                    } else if (k == EffectKind::AudioWobble) {
                        ObsExecutor::apply_wobble_settings(updated);
                    } else if (k == EffectKind::OctavePitch) {
                        ObsExecutor::apply_octave_settings(updated);
                    } else if (k == EffectKind::LowBitrate) {
                        ObsExecutor::apply_low_bitrate_settings(updated);
                    } else if (k == EffectKind::WSpeed && updated.apply_all_scenes) {
                        int added = ObsExecutor::ensure_wspeed_on_all_scenes(updated.filter_name, updated.text_source);
                        if (added > 0) {
                            ui_post_log("Attached W Speed filter to " + std::to_string(added) + " additional scene(s).");
                        }
                    } else if (k == EffectKind::PhonkEdit && updated.apply_all_scenes) {
                        int added = ObsExecutor::ensure_phonk_on_all_scenes(updated.filter_name, updated.text_source, updated.phonk_mobile_bars, updated.duration_sec);
                        if (added > 0) {
                            ui_post_log("Attached Phonk Edit filter to " + std::to_string(added) + " additional scene(s).");
                        }
                    }
                    refresh_rules_listbox(hwnd);
                    refresh_twitch_rewards_listbox(hwnd);
                    ui_post_log("Saved '" + updated.reward_title + "'.");
                }
                return 0;
            }
            if (id == IDC_BTN_TEST_RULE) {
                RedeemRule r = collect_rule_from_editor(hwnd);
                if (g_selected_rule >= 0 && g_selected_rule < static_cast<int>(g_local_cfg.rules.size())) {
                    g_local_cfg.rules[static_cast<size_t>(g_selected_rule)] = r;
                    save_config_now(hwnd);
                }
                if (g_cb.test_rule) g_cb.test_rule(r);
                return 0;
            }
            if (id == IDC_BTN_DUP_RULE) {
                if (g_selected_rule >= 0 && g_selected_rule < static_cast<int>(g_local_cfg.rules.size())) {
                    RedeemRule cur = collect_rule_from_editor(hwnd);
                    g_local_cfg.rules[static_cast<size_t>(g_selected_rule)] = cur;

                    // Strip any existing " (N)" suffix to generate a clean next copy title
                    std::string base = cur.reward_title.empty() ? "Effect" : cur.reward_title;
                    if (base.size() >= 4 && base.back() == ')') {
                        size_t open = base.rfind(" (");
                        if (open != std::string::npos) {
                            bool all_digits = (open + 2 < base.size() - 1);
                            for (size_t i = open + 2; i < base.size() - 1; ++i) {
                                if (base[i] < '0' || base[i] > '9') { all_digits = false; break; }
                            }
                            if (all_digits) base = base.substr(0, open);
                        }
                    }

                    std::string candidate;
                    for (int n = 2; n < 1000; ++n) {
                        candidate = base + " (" + std::to_string(n) + ")";
                        bool taken = false;
                        std::string lo_cand = to_lower_ascii(candidate);
                        for (const auto &existing : g_local_cfg.rules) {
                            if (to_lower_ascii(trim_ascii(existing.reward_title)) == lo_cand) {
                                taken = true;
                                break;
                            }
                        }
                        if (!taken) break;
                    }

                    RedeemRule copy = cur;
                    copy.reward_title = candidate;
                    copy.bits_amount  = 0;
                    int insert_idx = g_selected_rule + 1;
                    g_local_cfg.rules.insert(g_local_cfg.rules.begin() + insert_idx, copy);
                    save_config_now(hwnd);
                    load_rule_into_editor(hwnd, insert_idx);
                    refresh_twitch_rewards_listbox(hwnd);
                    ui_post_log("Duplicated '" + cur.reward_title + "' as '" + copy.reward_title + "'.");
                }
                return 0;
            }
            if (id == IDC_BTN_GEN_ASSETS) {
                RedeemRule r = collect_rule_from_editor(hwnd);
                EffectKind k = detect_effect_kind(r);
                AutoSetupResult res;
                if (k == EffectKind::WSpeed) {
                    res = ObsExecutor::generate_wspeed_assets(r.target_source, r.apply_all_scenes);
                    if (res.ok) {
                        if (!r.apply_all_scenes && r.target_source.empty() && !res.current_scene_name.empty()) {
                            r.target_source = res.current_scene_name;
                        }
                        r.filter_name  = res.wspeed_filter_name;
                        r.audio_source = res.audio_source_name;
                        r.text_source  = res.text_source_name;
                        if (r.text_template.empty()) r.text_template = "*W SPEED*";
                    }
                } else if (k == EffectKind::LaserEyes) {
                    res = ObsExecutor::generate_laser_assets(r.target_source, r.laser_audio_source, r.laser_full_gain);
                    if (res.ok) {
                        r.filter_name = res.laser_filter_name;
                        if (r.laser_audio_source.empty() && !res.detected_mic_name.empty()) {
                            r.laser_audio_source = res.detected_mic_name;
                        }
                    }
                } else if (k == EffectKind::PhonkEdit) {
                    res = ObsExecutor::generate_phonk_assets(r.target_source, r.apply_all_scenes, r.phonk_mobile_bars, r.duration_sec);
                    if (res.ok) {
                        if (!r.apply_all_scenes && r.target_source.empty() && !res.current_scene_name.empty()) {
                            r.target_source = res.current_scene_name;
                        }
                        r.filter_name  = res.phonk_filter_name;
                        r.audio_source = res.audio_source_name;
                        r.text_source  = res.text_source_name;
                        if (r.text_template.empty()) r.text_template = "{random}";
                    }
                } else if (k == EffectKind::AudioWobble) {
                    res = ObsExecutor::generate_wobble_assets(r.target_source, r.wobble_rate, r.wobble_depth, r.wobble_chaotic);
                    if (res.ok) {
                        if (r.target_source.empty() && !res.detected_mic_name.empty()) {
                            r.target_source = res.detected_mic_name;
                        }
                        r.filter_name = res.wobble_filter_name;
                    }
                } else if (k == EffectKind::OctavePitch) {
                    res = ObsExecutor::generate_octave_assets(r.target_source, r.octave_down, r.pitch_semitones);
                    if (res.ok) {
                        if (r.target_source.empty() && !res.detected_mic_name.empty()) {
                            r.target_source = res.detected_mic_name;
                        }
                        r.filter_name = res.octave_filter_name;
                    }
                } else if (k == EffectKind::LowBitrate) {
                    res = ObsExecutor::generate_low_bitrate_assets(r.target_source, r.bitrate_kbps);
                    if (res.ok) {
                        if (r.target_source.empty() && !res.detected_mic_name.empty()) {
                            r.target_source = res.detected_mic_name;
                        }
                        r.filter_name = res.lowbitrate_filter_name;
                    }
                } else if (k == EffectKind::Hasan) {
                    res = ObsExecutor::generate_hasan_assets(r.target_source);
                    if (res.ok) {
                        r.filter_name  = res.hasan_filter_name;
                        r.audio_source = res.audio_source_name;
                    }
                } else if (k == EffectKind::EmoteRain) {
                    res = ObsExecutor::generate_emote_rain_assets(r.apply_all_scenes);
                    if (res.ok) {
                        r.filter_name = "Emote Rain Overlay";
                    }
                } else if (k == EffectKind::BossEdit) {
                    res = ObsExecutor::generate_boss_edit_assets(r.target_source, r.apply_all_scenes);
                    if (res.ok) {
                        r.filter_name  = res.boss_filter_name;
                        r.audio_source = res.audio_source_name;
                    }
                } else if (k == EffectKind::MusorDrop) {
                    res = ObsExecutor::generate_musor_drop_assets(r.apply_all_scenes);
                    if (res.ok) {
                        r.filter_name = "Musor Drop Video";
                    }
                } else if (k == EffectKind::TomatoSplat) {
                    res = ObsExecutor::generate_tomato_assets(r.apply_all_scenes);
                    if (res.ok) {
                        r.filter_name = "Tomato Splat Video";
                    }
                } else if (k == EffectKind::FacePunch) {
                    res = ObsExecutor::generate_face_punch_assets(r.target_source);
                    if (res.ok) {
                        r.filter_name  = res.punch_filter_name;
                        r.audio_source = res.audio_source_name;
                    }
                } else if (k == EffectKind::Bounce) {
                    res = ObsExecutor::generate_bounce_assets(r.target_source);
                }
                if (res.ok && g_selected_rule >= 0 && g_selected_rule < static_cast<int>(g_local_cfg.rules.size())) {
                    g_local_cfg.rules[static_cast<size_t>(g_selected_rule)] = r;
                    save_config_now(hwnd);
                    load_rule_into_editor(hwnd, g_selected_rule);
                    ui_post_log("Generated missing OBS assets for '" + r.reward_title + "'.");
                }
                std::wstring wmsg = utf8_to_wide((res.ok ? "OBS Assets Ready\n\n" : "") + res.summary);
                MessageBoxW(hwnd, wmsg.c_str(), L"RedeemFX", MB_OK | (res.ok ? MB_ICONINFORMATION : MB_ICONWARNING));
                return 0;
            }
            if (id == IDC_BTN_DEL_RULE) {
                if (g_selected_rule >= 0 && g_selected_rule < static_cast<int>(g_local_cfg.rules.size())) {
                    g_local_cfg.rules.erase(g_local_cfg.rules.begin() + g_selected_rule);
                    save_config_now(hwnd);
                    if (!g_local_cfg.rules.empty()) {
                        int next = (std::min)(g_selected_rule, static_cast<int>(g_local_cfg.rules.size()) - 1);
                        load_rule_into_editor(hwnd, next);
                    } else {
                        g_selected_rule = -1;
                        refresh_rules_listbox(hwnd);
                        update_page_visibility(hwnd);
                    }
                    refresh_twitch_rewards_listbox(hwnd);
                }
                return 0;
            }
            if (id == IDC_BTN_CREATE_ONE) {
                RedeemRule r = collect_rule_from_editor(hwnd);
                if (r.reward_title.empty()) {
                    MessageBoxW(hwnd, L"Enter a Reward Name first.", L"RedeemFX", MB_OK | MB_ICONWARNING);
                    return 0;
                }
                if (g_selected_rule >= 0 && g_selected_rule < static_cast<int>(g_local_cfg.rules.size())) {
                    g_local_cfg.rules[static_cast<size_t>(g_selected_rule)] = r;
                    save_config_now(hwnd);
                    refresh_rules_listbox(hwnd);
                }
                if (g_cb.create_twitch_reward) g_cb.create_twitch_reward(r);
                return 0;
            }

            if (id == IDC_BTN_REFRESH_RW) {
                if (g_cb.refresh_twitch_rewards) g_cb.refresh_twitch_rewards();
                return 0;
            }
            if (id == IDC_BTN_CREATE_ALL) {
                save_config_now(hwnd);
                if (g_cb.auto_create_missing_rewards) g_cb.auto_create_missing_rewards();
                return 0;
            }
            if (id == IDC_BTN_MAP_REWARD) {
                int sel = static_cast<int>(SendMessageW(GetDlgItem(hwnd, IDC_TWITCH_LIST), LB_GETCURSEL, 0, 0));
                TwitchRewardInfo picked{};
                bool found = false;
                {
                    std::lock_guard<std::mutex> lk(g_ui_mu);
                    if (sel >= 0 && sel < static_cast<int>(g_rewards_cache.size())) {
                        picked = g_rewards_cache[static_cast<size_t>(sel)];
                        found = true;
                    }
                }
                if (!found) {
                    MessageBoxW(hwnd, L"Select a reward from the list first.", L"RedeemFX", MB_OK | MB_ICONINFORMATION);
                    return 0;
                }
                for (size_t i = 0; i < g_local_cfg.rules.size(); ++i) {
                    if (reward_matches(g_local_cfg.rules[i], picked.title)) {
                        load_rule_into_editor(hwnd, static_cast<int>(i));
                        return 0;
                    }
                }
                RedeemRule r;
                r.enabled             = true;
                r.reward_title        = picked.title;
                r.reward_cost         = picked.cost > 0 ? picked.cost : 500;
                r.require_viewer_text = picked.is_user_input_required;
                r.target_source       = "";
                r.mode                = TriggerMode::TimedBurst;
                r.duration_sec        = 5.0;
                r.filter_name         = "";
                g_local_cfg.rules.push_back(r);
                save_config_now(hwnd);
                load_rule_into_editor(hwnd, static_cast<int>(g_local_cfg.rules.size()) - 1);
                refresh_twitch_rewards_listbox(hwnd);
                return 0;
            }

            if (id == IDC_BTN_DEVCONSOLE) {
                ShellExecuteW(hwnd, L"open", L"https://dev.twitch.tv/console/apps", nullptr, nullptr, SW_SHOWNORMAL);
                return 0;
            }
            if (id == IDC_BTN_CONNECT) {
                std::string cid = trim_ascii(get_ctrl_text(hwnd, IDC_EDT_CLIENT_ID));
                if (cid.empty()) {
                    MessageBoxW(hwnd, L"Enter your Twitch Public Client ID first.\nClick 'Get ID' to create a free Public app at dev.twitch.tv/console/apps.", L"RedeemFX", MB_OK | MB_ICONINFORMATION);
                    return 0;
                }
                save_config_now(hwnd);
                if (g_cb.start_device_auth) g_cb.start_device_auth(cid);
                return 0;
            }
            if (id == IDC_BTN_RECONNECT) {
                save_config_now(hwnd);
                if (g_cb.reconnect_twitch) g_cb.reconnect_twitch();
                return 0;
            }
            if (id == IDC_BTN_DISCONNECT) {
                if (g_cb.disconnect_twitch) g_cb.disconnect_twitch();
                return 0;
            }
            return 0;
        }
        case WM_CLOSE:
            if (g_popup_hwnd) DestroyWindow(g_popup_hwnd);
            save_config_now(hwnd);
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        case WM_DESTROY:
            if (g_popup_hwnd) DestroyWindow(g_popup_hwnd);
            if (g_font_edit) { DeleteObject(g_font_edit); g_font_edit = nullptr; }
            if (g_font_mono) { DeleteObject(g_font_mono); g_font_mono = nullptr; }
            if (g_br_bg)     { DeleteObject(g_br_bg);     g_br_bg     = nullptr; }
            if (g_br_card)   { DeleteObject(g_br_card);   g_br_card   = nullptr; }
            if (g_br_field)  { DeleteObject(g_br_field);  g_br_field  = nullptr; }
            g_hwnd = nullptr;
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

} // namespace

void ui_init(UiCallbacks cb) {
    std::lock_guard<std::mutex> lk(g_ui_mu);
    g_cb = std::move(cb);
    if (!g_gdiplus_token) {
        Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&g_gdiplus_token, &input, nullptr);
    }
}

void ui_show_window() {
    if (g_hwnd && IsWindow(g_hwnd)) {
        if (g_cb.get_config) {
            g_local_cfg = g_cb.get_config();
            set_ctrl_text(g_hwnd, IDC_EDT_CLIENT_ID, g_local_cfg.client_id);
            g_ed_auto_connect = g_local_cfg.auto_connect;
        }
        refresh_obs_caches();
        refresh_rules_listbox(g_hwnd);
        sync_log_and_status(g_hwnd);
        ShowWindow(g_hwnd, SW_SHOW);
        SetForegroundWindow(g_hwnd);
        return;
    }

    if (!g_gdiplus_token) {
        Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&g_gdiplus_token, &input, nullptr);
    }

    HINSTANCE hInst = get_core_hinstance();
    if (!g_class_registered) {
        WNDCLASSEXW wc{};
        wc.cbSize        = sizeof(wc);
        wc.lpfnWndProc   = wnd_proc;
        wc.hInstance     = hInst;
        wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = L"RedeemFXWindow";
        RegisterClassExW(&wc);
        g_class_registered = true;
    }

    HWND obs_parent = static_cast<HWND>(obs_frontend_get_main_window_handle());
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rc{0, 0, WIN_W, WIN_H};
    AdjustWindowRectEx(&rc, style, FALSE, 0);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;

    int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
    if (obs_parent && IsWindow(obs_parent)) {
        RECT pr{};
        GetWindowRect(obs_parent, &pr);
        x = pr.left + (pr.right - pr.left - w) / 2;
        y = pr.top + (pr.bottom - pr.top - h) / 2;
    }

    g_hwnd = CreateWindowExW(
        0,
        L"RedeemFXWindow",
        L"RedeemFX",
        style,
        x, y, w, h,
        obs_parent, nullptr, hInst, nullptr
    );
    if (g_hwnd) {
        ShowWindow(g_hwnd, SW_SHOW);
        UpdateWindow(g_hwnd);
    }
}

bool ui_is_window_visible() {
    return (g_hwnd && IsWindow(g_hwnd) && IsWindowVisible(g_hwnd));
}

void ui_destroy_window() {
    if (g_popup_hwnd && IsWindow(g_popup_hwnd)) {
        DestroyWindow(g_popup_hwnd);
        g_popup_hwnd = nullptr;
    }
    if (g_hwnd && IsWindow(g_hwnd)) {
        DestroyWindow(g_hwnd);
        g_hwnd = nullptr;
    }
    HINSTANCE hInst = get_core_hinstance();
    if (g_popup_registered) {
        UnregisterClassW(L"RedeemFXIosPopover", hInst);
        g_popup_registered = false;
    }
    if (g_class_registered) {
        UnregisterClassW(L"RedeemFXWindow", hInst);
        g_class_registered = false;
    }
    if (g_gdiplus_token) {
        Gdiplus::GdiplusShutdown(g_gdiplus_token);
        g_gdiplus_token = 0;
    }
}

void ui_post_status(const std::string &status_text, bool connected) {
    {
        std::lock_guard<std::mutex> lk(g_ui_mu);
        g_status_text = status_text;
        g_connected   = connected;
    }
    if (g_hwnd && IsWindow(g_hwnd)) {
        PostMessageW(g_hwnd, WM_TRFX_SYNC, 0, 0);
    }
}

void ui_post_log(const std::string &line) {
    std::time_t now = std::time(nullptr);
    std::tm tm_now{};
    localtime_s(&tm_now, &now);
    char ts[16];
    std::snprintf(ts, sizeof(ts), "[%02d:%02d:%02d] ", tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec);
    {
        std::lock_guard<std::mutex> lk(g_ui_mu);
        g_log_lines.push_back(std::string(ts) + line);
        while (g_log_lines.size() > 250) {
            g_log_lines.pop_front();
        }
    }
    if (g_hwnd && IsWindow(g_hwnd)) {
        PostMessageW(g_hwnd, WM_TRFX_SYNC, 0, 0);
    }
}

void ui_post_rewards_list(const std::vector<TwitchRewardInfo> &rewards) {
    {
        std::lock_guard<std::mutex> lk(g_ui_mu);
        g_rewards_cache = rewards;
    }
    if (g_hwnd && IsWindow(g_hwnd)) {
        PostMessageW(g_hwnd, WM_TRFX_SYNC, 0, 0);
    }
}

} // namespace trfx

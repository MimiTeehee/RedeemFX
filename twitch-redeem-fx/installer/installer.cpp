// RedeemFX-Setup.exe — All-in-One iOS Dark Mode Installer

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <objidl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <uxtheme.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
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

#define IDR_PLUGIN_DLL       101
#define IDR_SHADERTASTIC_ZIP 102
#define IDR_SHADER_WSPEED    103
#define IDR_SHADER_LASER     104
#define IDR_AUDIO_WSPEED     105
#define IDR_FONT_REGULAR     106
#define IDR_FONT_BOLD        107
#define IDR_FONT_BOLDITALIC  108
#define IDR_GUIDE_TXT        109
#define IDR_SHADER_PHONK     110
#define IDR_PHONK_TRACKS     111
#define IDR_CORE_DLL         112
#define IDR_SHADER_THUNDER   113
#define IDR_AUDIO_THUNDER    114
#define IDR_SHADER_BOSS      115
#define IDR_AUDIO_BOSS       116
#define IDR_VIDEO_MUSOR      117
#define IDR_WHISPER_RUNTIME  118
#define IDR_WHISPER_MODEL    119
#define IDR_AUDIO_NICESHOT   120
#define IDR_VIDEO_TOMATO     121
#define IDR_SHADER_PUNCH     122
#define IDR_VIDEO_PUNCH      123
#define IDR_AUDIO_PUNCH1     124
#define IDR_AUDIO_PUNCH2     125

namespace fs = std::filesystem;

namespace {

using Gdiplus::Color;

const Color IOS_BG          (255, 0x00, 0x00, 0x00); // systemGroupedBackground
const Color IOS_CARD        (255, 0x1C, 0x1C, 0x1E); // secondarySystemGroupedBackground
const Color IOS_FIELD       (255, 0x2C, 0x2C, 0x2E); // tertiarySystemGroupedBackground
const Color IOS_LOG_BG      (255, 0x1C, 0x1C, 0x1E);
const Color IOS_SEP         (255, 0x38, 0x38, 0x3A); // opaque separator
const Color IOS_TEXT        (255, 0xFF, 0xFF, 0xFF); // label
const Color IOS_MUTED       (255, 0x98, 0x98, 0x9F); // secondaryLabel
const Color IOS_BLUE        (255, 0x0A, 0x84, 0xFF); // systemBlue
const Color IOS_BLUE_DN     (255, 0x00, 0x66, 0xD6);
const Color IOS_GREEN       (255, 0x30, 0xD1, 0x58); // systemGreen
const Color IOS_RED         (255, 0xFF, 0x45, 0x3A); // systemRed
const Color IOS_TOGGLE_OFF  (255, 0x39, 0x39, 0x3D);

constexpr COLORREF CREF_FIELD   = RGB(0x2C, 0x2C, 0x2E);
constexpr COLORREF CREF_LOG_BG  = RGB(0x1C, 0x1C, 0x1E);
constexpr COLORREF CREF_TEXT    = RGB(0xFF, 0xFF, 0xFF);
constexpr COLORREF CREF_LOG_TXT = RGB(0xD1, 0xD1, 0xD6);

constexpr int WIN_W = 600;
constexpr int WIN_H = 548;

enum CtrlId : int {
    IDC_EDT_OBS_DIR      = 101,
    IDC_ROW_SHADERTASTIC = 102,
    IDC_ROW_SHADERS      = 103,
    IDC_ROW_PLUGIN       = 104,
    IDC_ROW_FONTS        = 105,
    IDC_LOG_BOX          = 106,
    IDC_BTN_INSTALL      = 107,
    IDC_BTN_UNINST       = 108,
    IDC_BTN_CLOSE        = 109
};

bool g_opt_shadertastic = true;
bool g_opt_shaders      = true;
bool g_opt_plugin       = true;
bool g_opt_fonts        = true;

bool g_det_shadertastic = false;
bool g_det_shaders      = false;
bool g_det_fonts        = false;
bool g_det_hot_reload   = false;

HFONT g_font_edit  = nullptr;
HFONT g_font_mono  = nullptr;
HBRUSH g_br_field  = nullptr;
HBRUSH g_br_log    = nullptr;
ULONG_PTR g_gdiplus_token = 0;

// -----------------------------------------------------------------------------
// GDI+ Helpers
// -----------------------------------------------------------------------------

static void add_round_rect(Gdiplus::GraphicsPath &path, float x, float y, float w, float h, float r) {
    float rr = (std::min)(r, (std::min)(w, h) * 0.5f);
    float d = rr * 2.0f;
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
    const wchar_t *txt,
    float x, float y, float w, float h,
    float px,
    Gdiplus::FontStyle style,
    Color col,
    Gdiplus::StringAlignment h_align = Gdiplus::StringAlignmentNear
) {
    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font font(&ff, px, style, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush br(col);
    Gdiplus::StringFormat fmt;
    fmt.SetAlignment(h_align);
    fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    g.DrawString(txt, -1, &font, Gdiplus::RectF(x, y, w, h), &fmt, &br);
}

static std::wstring utf8_to_wide(const std::string &s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

static std::wstring strip_trailing_slashes(std::wstring s) {
    while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/')) {
        s.pop_back();
    }
    return s;
}

// -----------------------------------------------------------------------------
// Paths & Extraction
// -----------------------------------------------------------------------------

static fs::path detect_obs_install_dir() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\OBS Studio", 0, KEY_READ | KEY_WOW64_64KEY, &hKey) == ERROR_SUCCESS ||
        RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\OBS Studio", 0, KEY_READ | KEY_WOW64_32KEY, &hKey) == ERROR_SUCCESS) {
        wchar_t buf[MAX_PATH]{};
        DWORD sz = sizeof(buf);
        if (RegQueryValueExW(hKey, nullptr, nullptr, nullptr, reinterpret_cast<LPBYTE>(buf), &sz) == ERROR_SUCCESS && buf[0]) {
            RegCloseKey(hKey);
            return fs::path(strip_trailing_slashes(buf));
        }
        RegCloseKey(hKey);
    }
    return fs::path(L"C:\\Program Files\\obs-studio");
}

static fs::path get_programdata_plugin_root() {
    PWSTR p = nullptr;
    fs::path base = L"C:\\ProgramData";
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramData, 0, nullptr, &p)) && p) {
        base = p;
        CoTaskMemFree(p);
    }
    return base / L"obs-studio" / L"plugins" / L"twitch-redeem-fx";
}

static fs::path get_old_appdata_plugin_root() {
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p)) && p) {
        fs::path res = fs::path(p) / L"obs-studio" / L"plugins" / L"twitch-redeem-fx";
        CoTaskMemFree(p);
        return res;
    }
    return {};
}

static fs::path get_windows_fonts_dir() {
    PWSTR p = nullptr;
    fs::path base = L"C:\\Windows\\Fonts";
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Fonts, 0, nullptr, &p)) && p) {
        base = p;
        CoTaskMemFree(p);
    }
    return base;
}

static fs::path get_system_tar_exe() {
    wchar_t sysdir[MAX_PATH]{};
    if (GetSystemDirectoryW(sysdir, MAX_PATH) > 0) {
        return fs::path(sysdir) / L"tar.exe";
    }
    return fs::path(L"C:\\Windows\\System32\\tar.exe");
}

static bool is_obs_running() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"obs64.exe") == 0 || _wcsicmp(pe.szExeFile, L"obs32.exe") == 0) {
                found = true;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

static bool resource_matches_file(int res_id, const fs::path &dest) {
    HRSRC hRes = FindResourceW(nullptr, MAKEINTRESOURCEW(res_id), RT_RCDATA);
    if (!hRes) return false;
    DWORD sz = SizeofResource(nullptr, hRes);
    HGLOBAL hMem = LoadResource(nullptr, hRes);
    if (!hMem || sz == 0) return false;
    const void *data = LockResource(hMem);
    if (!data) return false;

    std::error_code ec;
    if (!fs::exists(dest, ec) || fs::file_size(dest, ec) != sz || ec) return false;
    std::ifstream in(dest, std::ios::binary);
    if (!in.is_open()) return false;
    std::vector<char> disk(sz);
    in.read(disk.data(), static_cast<std::streamsize>(sz));
    if (!in) return false;
    return std::memcmp(disk.data(), data, sz) == 0;
}

static bool bytes_contain_ascii(const std::string &haystack, const char *needle) {
    return haystack.find(needle) != std::string::npos;
}

// Checks whether the installed twitch-redeem-fx.dll is already a compatible ABI-v3
// hot-reload proxy loader (with Audio Wobble LFO + Octave Pitch Shift DSPs).
static bool is_compatible_hot_reload_loader(const fs::path &loader_dst) {
    std::error_code ec;
    if (!fs::exists(loader_dst, ec) || ec) return false;
    auto sz = fs::file_size(loader_dst, ec);
    if (ec || sz == 0 || sz > 2 * 1024 * 1024) return false;
    std::ifstream in(loader_dst, std::ios::binary);
    if (!in.is_open()) return false;
    std::string data(static_cast<size_t>(sz), '\0');
    in.read(data.data(), static_cast<std::streamsize>(sz));
    if (!in) return false;
    return bytes_contain_ascii(data, "REDEEMFX_LOADER_ABI_V3");
}

static bool extract_resource_to_file(int res_id, const fs::path &dest, std::wstring &err) {
    if (resource_matches_file(res_id, dest)) {
        return true; // Identical file already on disk (never fails even if locked by running OBS!)
    }
    HRSRC hRes = FindResourceW(nullptr, MAKEINTRESOURCEW(res_id), RT_RCDATA);
    if (!hRes) { err = L"Missing embedded resource #" + std::to_wstring(res_id); return false; }
    DWORD sz = SizeofResource(nullptr, hRes);
    HGLOBAL hMem = LoadResource(nullptr, hRes);
    if (!hMem || sz == 0) { err = L"Failed loading resource #" + std::to_wstring(res_id); return false; }
    const void *data = LockResource(hMem);
    if (!data) { err = L"Failed locking resource #" + std::to_wstring(res_id); return false; }

    std::error_code ec;
    if (dest.has_parent_path()) fs::create_directories(dest.parent_path(), ec);
    std::ofstream out(dest, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        err = L"Could not write " + dest.filename().wstring() + L" — close OBS Studio and try again.";
        return false;
    }
    out.write(static_cast<const char *>(data), static_cast<std::streamsize>(sz));
    out.close();
    if (!out.good()) {
        err = L"Disk write error on " + dest.filename().wstring();
        return false;
    }
    return true;
}

static bool extract_resource_to_file_retry(int res_id, const fs::path &dest, std::wstring &err, int retries = 25, DWORD delay_ms = 200) {
    for (int attempt = 0; attempt <= retries; ++attempt) {
        if (extract_resource_to_file(res_id, dest, err)) {
            return true;
        }
        if (attempt < retries) {
            Sleep(delay_ms);
        }
    }
    return false;
}

static bool run_system_tar_extract(const fs::path &zip_path, const fs::path &dest_dir, std::wstring &err) {
    std::error_code ec;
    fs::create_directories(dest_dir, ec);

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hRead = nullptr, hWrite = nullptr;
    CreatePipe(&hRead, &hWrite, &sa, 0);
    if (hRead) SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWrite;
    si.hStdError  = hWrite;
    si.hStdInput  = nullptr;

    PROCESS_INFORMATION pi{};
    fs::path tar_exe = get_system_tar_exe();
    std::wstring cmd = L"\"" + tar_exe.wstring() + L"\" -xf \"" + zip_path.wstring() + L"\" -C \"" + strip_trailing_slashes(dest_dir.wstring()) + L"\"";

    BOOL ok = CreateProcessW(tar_exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    if (hWrite) CloseHandle(hWrite);

    if (!ok) {
        if (hRead) CloseHandle(hRead);
        err = L"Could not start Windows tar.exe (" + std::to_wstring(GetLastError()) + L")";
        return false;
    }

    std::string output;
    if (hRead) {
        char buf[512];
        DWORD avail = 0;
        while (ReadFile(hRead, buf, sizeof(buf), &avail, nullptr) && avail > 0) {
            output.append(buf, avail);
        }
        CloseHandle(hRead);
    }

    WaitForSingleObject(pi.hProcess, 60000);
    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (exit_code != 0) {
        err = L"tar.exe exited with code " + std::to_wstring(exit_code);
        if (!output.empty()) {
            err += L": " + utf8_to_wide(output);
        }
        return false;
    }
    return true;
}

static bool is_shadertastic_installed(const fs::path &obs_dir) {
    std::error_code ec;
    return fs::exists(obs_dir / L"obs-plugins" / L"64bit" / L"shadertastic.dll", ec) &&
           fs::exists(obs_dir / L"data" / L"obs-plugins" / L"shadertastic", ec);
}

static bool are_all_shaders_installed(const fs::path &obs_dir) {
    std::error_code ec;
    fs::path f = obs_dir / L"data" / L"obs-plugins" / L"shadertastic" / L"effects" / L"filters";
    return fs::exists(f / L"w_speed_slowmo" / L"main.hlsl", ec) &&
           fs::exists(f / L"face_detection_overdrive_laser_eyes" / L"main.hlsl", ec) &&
           fs::exists(f / L"phonk_edit" / L"main.hlsl", ec) &&
           fs::exists(f / L"face_detection_thunder_aura" / L"main.hlsl", ec) &&
           fs::exists(f / L"boss_tiktok_edit" / L"main.hlsl", ec) &&
           fs::exists(f / L"face_detection_face_punch_v3" / L"main.hlsl", ec);
}

static bool are_fonts_installed() {
    std::error_code ec;
    fs::path fdir = get_windows_fonts_dir();
    return fs::exists(fdir / L"GoogleSans-Regular.ttf", ec) &&
           fs::exists(fdir / L"GoogleSans-Bold.ttf", ec) &&
           fs::exists(fdir / L"GoogleSans-BoldItalic.ttf", ec);
}

static bool files_are_identical(const fs::path &a, const fs::path &b) {
    std::error_code ec1, ec2;
    if (!fs::exists(a, ec1) || !fs::exists(b, ec2)) return false;
    auto sa = fs::file_size(a, ec1);
    auto sb = fs::file_size(b, ec2);
    if (ec1 || ec2 || sa != sb) return false;
    if (sa == 0) return true;
    std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
    if (!fa.is_open() || !fb.is_open()) return false;
    char ba[8192], bb[8192];
    while (fa && fb) {
        fa.read(ba, sizeof(ba));
        fb.read(bb, sizeof(bb));
        std::streamsize ra = fa.gcount();
        std::streamsize rb = fb.gcount();
        if (ra != rb || std::memcmp(ba, bb, static_cast<size_t>(ra)) != 0) return false;
    }
    return fa.eof() && fb.eof();
}

static bool copy_tree_safely(const fs::path &src_root, const fs::path &dst_root, std::vector<std::wstring> &skipped_locked, std::wstring &err) {
    std::error_code ec;
    for (const auto &entry : fs::recursive_directory_iterator(src_root, ec)) {
        if (ec) {
            err = L"Directory walk error: " + utf8_to_wide(ec.message());
            return false;
        }
        fs::path rel = fs::relative(entry.path(), src_root, ec);
        fs::path dst = dst_root / rel;
        if (entry.is_directory()) {
            fs::create_directories(dst, ec);
        } else if (entry.is_regular_file()) {
            // Never touch or overwrite files on disk that are already byte-for-byte identical
            if (files_are_identical(entry.path(), dst)) {
                continue;
            }
            fs::create_directories(dst.parent_path(), ec);
            ec.clear();
            fs::copy_file(entry.path(), dst, fs::copy_options::overwrite_existing, ec);
            if (ec) {
                // If locked because OBS is open AND the exact same version is already on disk, skip cleanly
                std::error_code sz_ec1, sz_ec2;
                if (fs::exists(dst, sz_ec1) &&
                    fs::file_size(entry.path(), sz_ec1) == fs::file_size(dst, sz_ec2) &&
                    !sz_ec1 && !sz_ec2) {
                    skipped_locked.push_back(dst.filename().wstring());
                    continue;
                }
                err = L"Could not update " + dst.filename().wstring() + L" because it is in use. Close OBS Studio and try again.";
                return false;
            }
        }
    }
    return true;
}

static bool extract_zip_resource_into(int res_id, const fs::path &dest_dir, std::vector<std::wstring> &skipped_locked, std::wstring &err) {
    fs::path tmp_base = fs::temp_directory_path() / (L"redeemfx_tmp_" + std::to_wstring(res_id));
    fs::path tmp_zip  = fs::temp_directory_path() / (L"redeemfx_zip_" + std::to_wstring(res_id) + L".zip");

    std::error_code ec;
    fs::remove_all(tmp_base, ec);
    fs::remove(tmp_zip, ec);

    if (!extract_resource_to_file(res_id, tmp_zip, err)) {
        return false;
    }
    if (!run_system_tar_extract(tmp_zip, tmp_base, err)) {
        fs::remove(tmp_zip, ec);
        fs::remove_all(tmp_base, ec);
        return false;
    }
    bool copied = copy_tree_safely(tmp_base, dest_dir, skipped_locked, err);
    fs::remove(tmp_zip, ec);
    fs::remove_all(tmp_base, ec);
    return copied;
}

static bool install_font_resource(int res_id, const wchar_t *file_name, const wchar_t *reg_display_name, std::wstring &err) {
    fs::path dest = get_windows_fonts_dir() / file_name;
    std::error_code ec;
    if (!fs::exists(dest, ec)) {
        if (!extract_resource_to_file(res_id, dest, err)) {
            return false;
        }
    }
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts", 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS) {
        std::wstring fname(file_name);
        RegSetValueExW(hKey, reg_display_name, 0, REG_SZ, reinterpret_cast<const BYTE *>(fname.c_str()), static_cast<DWORD>((fname.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(hKey);
    }
    AddFontResourceW(dest.c_str());
    return true;
}

static void append_log(HWND hwnd, const std::wstring &line) {
    if (!hwnd) return;
    HWND hLog = GetDlgItem(hwnd, IDC_LOG_BOX);
    if (!hLog) return;
    int len = GetWindowTextLengthW(hLog);
    SendMessageW(hLog, EM_SETSEL, len, len);
    std::wstring s = line + L"\r\n";
    SendMessageW(hLog, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(s.c_str()));
    UpdateWindow(hwnd);
}

static std::wstring get_obs_dir_from_ui(HWND hwnd) {
    HWND h = GetDlgItem(hwnd, IDC_EDT_OBS_DIR);
    if (!h) return detect_obs_install_dir().wstring();
    int len = GetWindowTextLengthW(h);
    std::wstring buf(static_cast<size_t>(len + 1), L'\0');
    GetWindowTextW(h, buf.data(), len + 1);
    buf.resize(static_cast<size_t>(len));
    return strip_trailing_slashes(buf);
}

static void enable_shadertastic_dev_mode() {
    PWSTR p = nullptr;
    if (!SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p)) || !p) return;
    fs::path cfg_dir = fs::path(p) / L"obs-studio" / L"plugin_config" / L"shadertastic";
    CoTaskMemFree(p);
    fs::path cfg_file = cfg_dir / L"settings.json";

    std::error_code ec;
    fs::create_directories(cfg_dir, ec);
    std::string content;
    {
        std::ifstream in(cfg_file, std::ios::binary);
        if (in.is_open()) {
            content.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        }
    }
    auto trim_ws = [](std::string s) {
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
        size_t i = 0;
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
        return s.substr(i);
    };
    content = trim_ws(std::move(content));
    if (content.find("\"dev_mode_enabled\":true") != std::string::npos ||
        content.find("\"dev_mode_enabled\": true") != std::string::npos) {
        return;
    }
    auto pos_key = content.find("\"dev_mode_enabled\"");
    if (pos_key != std::string::npos) {
        auto pos_false = content.find("false", pos_key);
        if (pos_false != std::string::npos) {
            content.replace(pos_false, 5, "true");
        }
    } else if (!content.empty() && content.front() == '{' && content.back() == '}') {
        bool has_entries = false;
        for (size_t i = 1; i + 1 < content.size(); ++i) {
            char c = content[i];
            if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
                has_entries = true;
                break;
            }
        }
        std::string inject = std::string(has_entries ? "," : "") + "\"dev_mode_enabled\":true}";
        content.replace(content.size() - 1, 1, inject);
    } else {
        content = "{\"dev_mode_enabled\":true}";
    }

    std::ofstream out(cfg_file, std::ios::binary | std::ios::trunc);
    if (out.is_open()) {
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
    }
}

static bool run_full_install(
    HWND hwnd,
    const fs::path &obs_dir,
    bool do_shadertastic,
    bool do_shaders,
    bool do_plugin,
    bool do_fonts,
    fs::path &out_guide_path,
    std::wstring &final_msg
) {
    std::wstring err;

    if (do_shadertastic) {
        if (is_obs_running() && is_shadertastic_installed(obs_dir)) {
            append_log(hwnd, L"[1/4] Shaderstatic 1.3.1 is already installed — skipped while OBS is running.");
        } else {
            append_log(hwnd, L"[1/4] Installing Shaderstatic 1.3.1 into " + obs_dir.wstring() + L"...");
            std::vector<std::wstring> skipped;
            if (!extract_zip_resource_into(IDR_SHADERTASTIC_ZIP, obs_dir, skipped, err)) {
                final_msg = L"Failed installing Shaderstatic 1.3.1: " + err;
                return false;
            }
            if (!skipped.empty()) {
                append_log(hwnd, L"      Shaderstatic 1.3.1 already up to date (skipped locked identical file).");
            } else {
                append_log(hwnd, L"      Done: Shaderstatic 1.3.1 installed.");
            }
        }
    } else {
        append_log(hwnd, L"[1/4] Shaderstatic 1.3.1 — skipped (already installed).");
    }

    if (do_shaders) {
        fs::path filters_dir = obs_dir / L"data" / L"obs-plugins" / L"shadertastic" / L"effects" / L"filters";
        append_log(hwnd, L"[2/4] Installing Shaders into " + filters_dir.wstring() + L"...");
        std::vector<std::wstring> skipped;
        if (!extract_zip_resource_into(IDR_SHADER_WSPEED, filters_dir / L"w_speed_slowmo", skipped, err) ||
            !extract_zip_resource_into(IDR_SHADER_LASER, filters_dir / L"face_detection_overdrive_laser_eyes", skipped, err) ||
            !extract_zip_resource_into(IDR_SHADER_PHONK, filters_dir / L"phonk_edit", skipped, err) ||
            !extract_zip_resource_into(IDR_SHADER_THUNDER, filters_dir / L"face_detection_thunder_aura", skipped, err) ||
            !extract_zip_resource_into(IDR_SHADER_BOSS, filters_dir / L"boss_tiktok_edit", skipped, err) ||
            !extract_zip_resource_into(IDR_SHADER_PUNCH, filters_dir / L"face_detection_face_punch_v3", skipped, err)) {
            final_msg = L"Failed installing shaders: " + err;
            return false;
        }
        // Remove obsolete v1/v2 folders & any stray zip copies left in effects/ root
        std::error_code ec;
        fs::remove_all(filters_dir / L"face_detection_face_punch", ec);
        fs::remove_all(filters_dir / L"face_detection_face_punch_v2", ec);
        fs::path effects_root = obs_dir / L"data" / L"obs-plugins" / L"shadertastic" / L"effects";
        fs::remove(effects_root / L"w_speed_slowmo.filter.shadertastic", ec);
        fs::remove(effects_root / L"face_detection_overdrive_laser_eyes.filter.shadertastic", ec);
        fs::remove(effects_root / L"phonk_edit.filter.shadertastic", ec);
        fs::remove(effects_root / L"face_detection_thunder_aura.filter.shadertastic", ec);
        fs::remove(effects_root / L"boss_tiktok_edit.filter.shadertastic", ec);
        fs::remove(effects_root / L"face_detection_face_punch.filter.shadertastic", ec);
        fs::remove(effects_root / L"face_detection_face_punch_v2.filter.shadertastic", ec);
        fs::remove(effects_root / L"face_detection_face_punch_v3.filter.shadertastic", ec);
        enable_shadertastic_dev_mode();
        append_log(hwnd, L"      Done: Shaders installed.");
    }

    fs::path root = get_programdata_plugin_root();
    bool hot_reloaded_live = false;
    if (do_plugin) {
        fs::path loader_dst = root / L"bin" / L"64bit" / L"twitch-redeem-fx.dll";
        fs::path core_dst   = root / L"bin" / L"64bit" / L"redeemfx-core.dll";
        bool obs_open = is_obs_running();
        bool loader_compatible = is_compatible_hot_reload_loader(loader_dst);

        append_log(hwnd, L"[3/4] Installing RedeemFX + Audio Packs...");
        std::vector<std::wstring> skipped_audio;
        // Only overwrite the proxy loader when OBS is closed or an upgrade from the legacy DLL is needed.
        if (!(obs_open && loader_compatible)) {
            if (!extract_resource_to_file(IDR_PLUGIN_DLL, loader_dst, err)) {
                final_msg = L"One-time upgrade to live hot-reloadable RedeemFX requires closing OBS Studio once.\nAfter this install, future updates apply live without restarting OBS.\n\nDetails: " + err;
                return false;
            }
        }
        bool core_already_same = resource_matches_file(IDR_CORE_DLL, core_dst);
        if (!extract_resource_to_file(IDR_CORE_DLL, core_dst, err)) {
            final_msg = err;
            return false;
        }
        std::error_code ec;
        if (do_shaders && obs_open && loader_compatible && core_already_same) {
            // Bump core DLL timestamp immediately so OBS hot-reloads & releases any locked media handles
            fs::last_write_time(core_dst, fs::file_time_type::clock::now(), ec);
        }
        if (!extract_resource_to_file_retry(IDR_AUDIO_WSPEED, root / L"data" / L"w_speed_meme_audio.mp3", err) ||
            !extract_resource_to_file_retry(IDR_AUDIO_THUNDER, root / L"data" / L"thunder_aura_audio.mp3", err) ||
            !extract_resource_to_file_retry(IDR_AUDIO_BOSS, root / L"data" / L"boss_edit_audio.mp3", err) ||
            !extract_resource_to_file_retry(IDR_AUDIO_NICESHOT, root / L"data" / L"niceshot.wav", err) ||
            !extract_resource_to_file_retry(IDR_AUDIO_PUNCH1, root / L"data" / L"punch_sfx_1.wav", err) ||
            !extract_resource_to_file_retry(IDR_AUDIO_PUNCH2, root / L"data" / L"punch_sfx_2.wav", err) ||
            !extract_resource_to_file_retry(IDR_VIDEO_PUNCH, root / L"data" / L"face_punch.mp4", err) ||
            !extract_resource_to_file_retry(IDR_VIDEO_MUSOR, root / L"data" / L"musor_drop.mp4", err) ||
            !extract_resource_to_file_retry(IDR_VIDEO_TOMATO, root / L"data" / L"tomato_splat.mp4", err) ||
            !extract_zip_resource_into(IDR_WHISPER_RUNTIME, root / L"data" / L"whisper", skipped_audio, err) ||
            !extract_resource_to_file_retry(IDR_WHISPER_MODEL, root / L"data" / L"whisper" / L"ggml-base.en-q5_1.bin", err) ||
            !extract_zip_resource_into(IDR_PHONK_TRACKS, root / L"data" / L"phonk", skipped_audio, err)) {
            final_msg = err;
            return false;
        }
        fs::remove(root / L"data" / L"tomato_splat.webm", ec);
        fs::remove(root / L"data" / L"face_punch_audio.mp3", ec);
        fs::path old_appdata = get_old_appdata_plugin_root();
        if (!old_appdata.empty() && fs::exists(old_appdata, ec)) {
            fs::remove_all(old_appdata, ec);
        }
        if (obs_open && loader_compatible) {
            hot_reloaded_live = true;
            append_log(hwnd, L"      Done: Live update applied — OBS will hot-reload RedeemFX automatically!");
        } else {
            append_log(hwnd, L"      Done: RedeemFX + Audio Packs installed.");
        }
    }

    if (do_fonts) {
        append_log(hwnd, L"[4/4] Installing Fonts...");
        if (!install_font_resource(IDR_FONT_REGULAR, L"GoogleSans-Regular.ttf", L"Google Sans (TrueType)", err) ||
            !install_font_resource(IDR_FONT_BOLD, L"GoogleSans-Bold.ttf", L"Google Sans Bold (TrueType)", err) ||
            !install_font_resource(IDR_FONT_BOLDITALIC, L"GoogleSans-BoldItalic.ttf", L"Google Sans Bold Italic (TrueType)", err)) {
            final_msg = err;
            return false;
        }
        SendMessageTimeoutW(HWND_BROADCAST, WM_FONTCHANGE, 0, 0, SMTO_ABORTIFHUNG, 1500, nullptr);
        append_log(hwnd, L"      Done: Fonts installed.");
    }

    out_guide_path = root / L"RedeemFX-Guide.txt";
    std::wstring guide_err;
    if (extract_resource_to_file(IDR_GUIDE_TXT, out_guide_path, guide_err)) {
        append_log(hwnd, L"Saved guide: " + out_guide_path.wstring());
    }

    append_log(hwnd, L"Done.");
    if (hot_reloaded_live) {
        final_msg =
            L"RedeemFX updated LIVE without restarting OBS!\n\n"
            L"OBS will hot-reload RedeemFX automatically within 1 second.";
    } else {
        final_msg =
            L"RedeemFX installation complete!\n\n"
            L"Launch OBS Studio and open Tools -> RedeemFX.\n"
            L"(Future RedeemFX updates will apply live without restarting OBS!)";
    }
    return true;
}

static bool run_uninstall(HWND hwnd, const fs::path &obs_dir, std::wstring &final_msg) {
    std::error_code ec;
    fs::path root = get_programdata_plugin_root();
    if (fs::exists(root, ec)) {
        fs::remove_all(root, ec);
        if (ec) {
            final_msg = L"Could not remove plugin folder. Close OBS Studio first and try again.";
            return false;
        }
    }
    fs::path effects_dir = obs_dir / L"data" / L"obs-plugins" / L"shadertastic" / L"effects";
    fs::remove_all(effects_dir / L"filters" / L"w_speed_slowmo", ec);
    fs::remove_all(effects_dir / L"filters" / L"face_detection_overdrive_laser_eyes", ec);
    fs::remove_all(effects_dir / L"filters" / L"phonk_edit", ec);
    fs::remove_all(effects_dir / L"filters" / L"face_detection_thunder_aura", ec);
    fs::remove_all(effects_dir / L"filters" / L"boss_tiktok_edit", ec);
    fs::remove_all(effects_dir / L"filters" / L"face_detection_face_punch", ec);
    fs::remove_all(effects_dir / L"filters" / L"face_detection_face_punch_v2", ec);
    fs::remove_all(effects_dir / L"filters" / L"face_detection_face_punch_v3", ec);
    fs::remove(effects_dir / L"w_speed_slowmo.filter.shadertastic", ec);
    fs::remove(effects_dir / L"face_detection_overdrive_laser_eyes.filter.shadertastic", ec);
    fs::remove(effects_dir / L"phonk_edit.filter.shadertastic", ec);
    fs::remove(effects_dir / L"face_detection_thunder_aura.filter.shadertastic", ec);
    fs::remove(effects_dir / L"boss_tiktok_edit.filter.shadertastic", ec);
    fs::remove(effects_dir / L"face_detection_face_punch.filter.shadertastic", ec);
    fs::remove(effects_dir / L"face_detection_face_punch_v2.filter.shadertastic", ec);
    fs::remove(effects_dir / L"face_detection_face_punch_v3.filter.shadertastic", ec);

    fs::path old_appdata = get_old_appdata_plugin_root();
    if (!old_appdata.empty() && fs::exists(old_appdata, ec)) {
        fs::remove_all(old_appdata, ec);
    }

    append_log(hwnd, L"Uninstalled RedeemFX plugin and custom shaders.");
    final_msg = L"RedeemFX has been uninstalled.";
    return true;
}

// -----------------------------------------------------------------------------
// Owner-Drawn iOS Toggle Rows & Buttons
// -----------------------------------------------------------------------------

static void draw_ios_toggle_row(const DRAWITEMSTRUCT *dis, const wchar_t *title, const wchar_t *subtitle, bool on, bool show_sep) {
    int w = dis->rcItem.right - dis->rcItem.left;
    int h = dis->rcItem.bottom - dis->rcItem.top;
    if (w <= 0 || h <= 0) return;

    HDC mem = CreateCompatibleDC(dis->hDC);
    HBITMAP bmp = CreateCompatibleBitmap(dis->hDC, w, h);
    HGDIOBJ oldB = SelectObject(mem, bmp);

    {
        Gdiplus::Graphics g(mem);
        setup_hq(g);
        g.Clear(IOS_CARD);

        bool pressed = (dis->itemState & ODS_SELECTED) != 0;
        if (pressed) {
            fill_round_rect(g, 0.0f, 1.0f, static_cast<float>(w), static_cast<float>(h) - 2.0f, 8.0f, Color(255, 0x26, 0x26, 0x2B));
        }

        draw_text_gp(g, title,    6.0f, 4.0f,  static_cast<float>(w) - 66.0f, 20.0f, 13.5f, Gdiplus::FontStyleBold, IOS_TEXT);
        draw_text_gp(g, subtitle, 6.0f, 23.0f, static_cast<float>(w) - 66.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, IOS_MUTED);

        float tw = 44.0f, th = 26.0f;
        float tx = static_cast<float>(w) - tw - 4.0f;
        float ty = (static_cast<float>(h) - th) * 0.5f;
        fill_round_rect(g, tx, ty, tw, th, th * 0.5f, on ? IOS_GREEN : IOS_TOGGLE_OFF);
        float pad = 2.5f, d = th - pad * 2.0f;
        float kx = on ? (tx + tw - pad - d) : (tx + pad);
        Gdiplus::SolidBrush knob(Color(255, 255, 255, 255));
        g.FillEllipse(&knob, kx, ty + pad, d, d);

        if (show_sep) {
            Gdiplus::Pen sep(IOS_SEP, 1.0f);
            g.DrawLine(&sep, 6.0f, static_cast<float>(h) - 0.5f, static_cast<float>(w) - 4.0f, static_cast<float>(h) - 0.5f);
        }
    }

    BitBlt(dis->hDC, dis->rcItem.left, dis->rcItem.top, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldB);
    DeleteObject(bmp);
    DeleteDC(mem);
}

static void draw_ios_action_btn(const DRAWITEMSTRUCT *dis) {
    int w = dis->rcItem.right - dis->rcItem.left;
    int h = dis->rcItem.bottom - dis->rcItem.top;
    if (w <= 0 || h <= 0) return;

    HDC mem = CreateCompatibleDC(dis->hDC);
    HBITMAP bmp = CreateCompatibleBitmap(dis->hDC, w, h);
    HGDIOBJ oldB = SelectObject(mem, bmp);

    {
        Gdiplus::Graphics g(mem);
        setup_hq(g);
        g.Clear(IOS_BG);

        bool pressed = (dis->itemState & ODS_SELECTED) != 0;
        Color fill = IOS_FIELD, fill_dn = Color(255, 0x38, 0x38, 0x3E), txt = IOS_TEXT;
        if (dis->CtlID == IDC_BTN_INSTALL) {
            fill = IOS_BLUE; fill_dn = IOS_BLUE_DN; txt = IOS_TEXT;
        } else if (dis->CtlID == IDC_BTN_UNINST) {
            fill = Color(255, 0x2E, 0x1A, 0x1C); fill_dn = Color(255, 0x42, 0x22, 0x24); txt = IOS_RED;
        }

        fill_round_rect(g, 0.5f, 0.5f, static_cast<float>(w) - 1.0f, static_cast<float>(h) - 1.0f, 10.0f, pressed ? fill_dn : fill);
        wchar_t label[128]{};
        GetWindowTextW(dis->hwndItem, label, 128);
        draw_text_gp(g, label, 6.0f, 0.0f, static_cast<float>(w) - 12.0f, static_cast<float>(h), 14.0f, Gdiplus::FontStyleBold, txt, Gdiplus::StringAlignmentCenter);
    }

    BitBlt(dis->hDC, dis->rcItem.left, dis->rcItem.top, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldB);
    DeleteObject(bmp);
    DeleteDC(mem);
}

static void paint_installer(HWND hwnd, HDC hdc) {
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
        g.Clear(IOS_BG);

        draw_text_gp(g, L"RedeemFX", 24.0f, 18.0f, 552.0f, 30.0f, 24.0f, Gdiplus::FontStyleBold, IOS_TEXT);
        draw_text_gp(g, L"Shadertastic, W Speed, Laser Eyes, Phonk, HASAN, Emote Rain, Audio FX & Fonts.", 24.0f, 50.0f, 552.0f, 20.0f, 13.0f, Gdiplus::FontStyleRegular, IOS_MUTED);

        fill_round_rect(g, 24.0f, 84.0f, 552.0f, 250.0f, 12.0f, IOS_CARD);
        draw_text_gp(g, L"OBS Folder", 40.0f, 98.0f, 92.0f, 34.0f, 14.0f, Gdiplus::FontStyleRegular, IOS_TEXT);

        HWND hEdt = GetDlgItem(hwnd, IDC_EDT_OBS_DIR);
        bool edt_focus = (hEdt && GetFocus() == hEdt);
        fill_round_rect(g, 134.0f, 98.0f, 426.0f, 34.0f, 8.5f, IOS_FIELD, edt_focus ? IOS_BLUE : Color(0, 0, 0, 0), edt_focus ? 1.6f : 0.0f);

        Gdiplus::Pen sep(IOS_SEP, 1.0f);
        g.DrawLine(&sep, 40.0f, 142.0f, 576.0f, 142.0f);

        draw_text_gp(g, L"LOG", 40.0f, 346.0f, 200.0f, 16.0f, 11.5f, Gdiplus::FontStyleRegular, IOS_MUTED);
        fill_round_rect(g, 24.0f, 366.0f, 552.0f, 114.0f, 12.0f, IOS_CARD);
    }

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldB);
    DeleteObject(bmp);
    DeleteDC(mem);
}

static LRESULT CALLBACK setup_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            BOOL dark = TRUE;
            DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));

            g_font_edit = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
            g_font_mono = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
            g_br_field  = CreateSolidBrush(CREF_FIELD);
            g_br_log    = CreateSolidBrush(CREF_LOG_BG);

            HINSTANCE hInst = GetModuleHandleW(nullptr);
            auto mk = [&](const wchar_t *cls, const wchar_t *txt, DWORD style, int x, int y, int w, int h, int id, HFONT f = nullptr, bool dark_scroll = false) {
                HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style, x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
                if (c) {
                    if (f) SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);
                    if (dark_scroll) SetWindowTheme(c, L"DarkMode_Explorer", nullptr);
                }
                return c;
            };

            std::wstring obs_dir = detect_obs_install_dir().wstring();
            mk(L"EDIT", obs_dir.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, 144, 105, 406, 20, IDC_EDT_OBS_DIR, g_font_edit);

            // Auto-detect already-installed components so we don't reinstall Shadertastic or fonts unnecessarily
            fs::path obs_path(obs_dir);
            g_det_shadertastic = is_shadertastic_installed(obs_path);
            g_det_shaders      = are_all_shaders_installed(obs_path);
            g_det_fonts        = are_fonts_installed();
            g_det_hot_reload   = is_compatible_hot_reload_loader(get_programdata_plugin_root() / L"bin" / L"64bit" / L"twitch-redeem-fx.dll");

            g_opt_shadertastic = !g_det_shadertastic;
            g_opt_shaders      = true;
            g_opt_plugin       = true;
            g_opt_fonts        = !g_det_fonts;

            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 36, 148, 528, 44, IDC_ROW_SHADERTASTIC);
            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 36, 192, 528, 44, IDC_ROW_SHADERS);
            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 36, 236, 528, 44, IDC_ROW_PLUGIN);
            mk(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 36, 280, 528, 44, IDC_ROW_FONTS);

            mk(L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | WS_VSCROLL, 36, 376, 528, 94, IDC_LOG_BOX, g_font_mono, true);

            mk(L"BUTTON", g_det_hot_reload ? L"Update" : L"Install", BS_OWNERDRAW | WS_TABSTOP, 24, 496, 180, 38, IDC_BTN_INSTALL);
            mk(L"BUTTON", L"Uninstall", BS_OWNERDRAW | WS_TABSTOP, 216, 496, 128, 38, IDC_BTN_UNINST);
            mk(L"BUTTON", L"Close",     BS_OWNERDRAW | WS_TABSTOP, 464, 496, 112, 38, IDC_BTN_CLOSE);

            append_log(hwnd, L"Ready. Detected OBS Studio at: " + obs_dir);
            if (g_det_shadertastic) {
                append_log(hwnd, L"Detected Shadertastic already installed — unchecked automatically.");
            }
            if (g_det_fonts) {
                append_log(hwnd, L"Detected Google Sans fonts already installed — unchecked automatically.");
            }
            if (is_obs_running()) {
                if (g_det_hot_reload) {
                    append_log(hwnd, L"OBS is running — live hot-update is ready (no OBS restart required!).");
                } else {
                    append_log(hwnd, L"OBS is running — close OBS once to upgrade to the live hot-reload loader.");
                }
            }
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            paint_installer(hwnd, hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, CREF_TEXT);
            SetBkColor(hdc, CREF_FIELD);
            return reinterpret_cast<LRESULT>(g_br_field);
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, CREF_LOG_TXT);
            SetBkColor(hdc, CREF_LOG_BG);
            return reinterpret_cast<LRESULT>(g_br_log);
        }
        case WM_DRAWITEM: {
            const auto *dis = reinterpret_cast<const DRAWITEMSTRUCT *>(lp);
            if (!dis || dis->CtlType != ODT_BUTTON) return DefWindowProcW(hwnd, msg, wp, lp);
            switch (dis->CtlID) {
                case IDC_ROW_SHADERTASTIC:
                    draw_ios_toggle_row(
                        dis,
                        L"Shaderstatic 1.3.1",
                        g_det_shadertastic ? L"Already installed (skipped automatically)" : L"OBS shader plugin required for W Speed, Laser Eyes, Phonk, HASAN & Face Punch",
                        g_opt_shadertastic,
                        true
                    );
                    return TRUE;
                case IDC_ROW_SHADERS:
                    draw_ios_toggle_row(
                        dis,
                        L"Shaders",
                        g_det_shaders ? L"Already installed — only changed/new shader files will be written" : L"W Speed, Laser Eyes, Phonk, HASAN, Boss Edit & Face Punch filters",
                        g_opt_shaders,
                        true
                    );
                    return TRUE;
                case IDC_ROW_PLUGIN:
                    draw_ios_toggle_row(
                        dis,
                        L"RedeemFX + Audio Packs",
                        g_det_hot_reload ? L"Live hot-update ready (applies without restarting OBS)" : L"Twitch FX suite, Tomato Splat, Face Punch, Nice Shot, HASAN & Phonk audio",
                        g_opt_plugin,
                        true
                    );
                    return TRUE;
                case IDC_ROW_FONTS:
                    draw_ios_toggle_row(
                        dis,
                        L"Fonts",
                        g_det_fonts ? L"Already installed (skipped automatically)" : L"Google Sans Regular, Bold & Bold Italic for overlays",
                        g_opt_fonts,
                        false
                    );
                    return TRUE;
                default:
                    draw_ios_action_btn(dis);
                    return TRUE;
            }
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            int code = HIWORD(wp);
            if (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (id == IDC_EDT_OBS_DIR && code == EN_CHANGE) {
                fs::path p(get_obs_dir_from_ui(hwnd));
                g_det_shadertastic = is_shadertastic_installed(p);
                g_det_shaders      = are_all_shaders_installed(p);
                g_opt_shadertastic = !g_det_shadertastic;
                InvalidateRect(GetDlgItem(hwnd, IDC_ROW_SHADERTASTIC), nullptr, FALSE);
                InvalidateRect(GetDlgItem(hwnd, IDC_ROW_SHADERS), nullptr, FALSE);
                return 0;
            }
            if (id == IDC_ROW_SHADERTASTIC) { g_opt_shadertastic = !g_opt_shadertastic; InvalidateRect(GetDlgItem(hwnd, id), nullptr, FALSE); return 0; }
            if (id == IDC_ROW_SHADERS)      { g_opt_shaders      = !g_opt_shaders;      InvalidateRect(GetDlgItem(hwnd, id), nullptr, FALSE); return 0; }
            if (id == IDC_ROW_PLUGIN)       { g_opt_plugin       = !g_opt_plugin;       InvalidateRect(GetDlgItem(hwnd, id), nullptr, FALSE); return 0; }
            if (id == IDC_ROW_FONTS)        { g_opt_fonts        = !g_opt_fonts;        InvalidateRect(GetDlgItem(hwnd, id), nullptr, FALSE); return 0; }

            if (id == IDC_BTN_INSTALL) {
                fs::path loader_dst = get_programdata_plugin_root() / L"bin" / L"64bit" / L"twitch-redeem-fx.dll";
                bool can_hot_update = is_compatible_hot_reload_loader(loader_dst);
                if (is_obs_running() && !can_hot_update) {
                    int ans = MessageBoxW(hwnd, L"OBS Studio is currently running.\nClose OBS once to install/upgrade the live hot-reload loader (all future updates will apply without restarting OBS).\n\nTry installing anyway?", L"RedeemFX Setup", MB_YESNO | MB_ICONWARNING);
                    if (ans != IDYES) return 0;
                }
                fs::path obs_dir(get_obs_dir_from_ui(hwnd));
                fs::path guide_path;
                std::wstring result_msg;
                bool ok = run_full_install(hwnd, obs_dir, g_opt_shadertastic, g_opt_shaders, g_opt_plugin, g_opt_fonts, guide_path, result_msg);
                MessageBoxW(hwnd, result_msg.c_str(), L"RedeemFX Setup", MB_OK | (ok ? MB_ICONINFORMATION : MB_ICONERROR));
            } else if (id == IDC_BTN_UNINST) {
                fs::path obs_dir(get_obs_dir_from_ui(hwnd));
                std::wstring result_msg;
                bool ok = run_uninstall(hwnd, obs_dir, result_msg);
                MessageBoxW(hwnd, result_msg.c_str(), L"RedeemFX Setup", MB_OK | (ok ? MB_ICONINFORMATION : MB_ICONERROR));
            } else if (id == IDC_BTN_CLOSE) {
                DestroyWindow(hwnd);
            }
            return 0;
        }
        case WM_DESTROY:
            if (g_font_edit) DeleteObject(g_font_edit);
            if (g_font_mono) DeleteObject(g_font_mono);
            if (g_br_field)  DeleteObject(g_br_field);
            if (g_br_log)    DeleteObject(g_br_log);
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR cmdLine, int nShow) {
    std::wstring args = cmdLine ? cmdLine : L"";
    if (args.find(L"--silent") != std::wstring::npos) {
        fs::path obs_dir = detect_obs_install_dir();
        fs::path guide_path;
        std::wstring result_msg;
        bool need_st    = !is_shadertastic_installed(obs_dir);
        bool need_fonts = !are_fonts_installed();
        return run_full_install(nullptr, obs_dir, need_st, true, true, need_fonts, guide_path, result_msg) ? 0 : 1;
    }

    Gdiplus::GdiplusStartupInput gdip_in;
    Gdiplus::GdiplusStartup(&g_gdiplus_token, &gdip_in, nullptr);

    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = setup_wnd_proc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"RedeemFXSetupWindow";
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rc{0, 0, WIN_W, WIN_H};
    AdjustWindowRectEx(&rc, style, FALSE, 0);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"RedeemFX Setup", style, sx, sy, w, h, nullptr, nullptr, hInst, nullptr);
    ShowWindow(hwnd, nShow);
    UpdateWindow(hwnd);

    MSG m{};
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }

    if (g_gdiplus_token) {
        Gdiplus::GdiplusShutdown(g_gdiplus_token);
    }
    return 0;
}

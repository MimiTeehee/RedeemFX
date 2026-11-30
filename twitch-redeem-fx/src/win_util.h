#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <filesystem>
#include <string>

namespace trfx {

inline std::wstring utf8_to_wide(const std::string &s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

inline std::string wide_to_utf8(const std::wstring &w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

inline std::string wide_cstr_to_utf8(const wchar_t *ws) {
    if (!ws || !ws[0]) return "";
    return wide_to_utf8(std::wstring(ws));
}

inline std::filesystem::path get_plugin_data_dir() {
    namespace fs = std::filesystem;
    std::error_code ec;

    // 1. Resolve relative to this DLL (<plugin_root>/bin/64bit/*.dll -> <plugin_root>/data)
    HMODULE hm = nullptr;
    if (GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&get_plugin_data_dir),
            &hm) && hm) {
        wchar_t mod_path[MAX_PATH]{};
        DWORD len = GetModuleFileNameW(hm, mod_path, MAX_PATH);
        if (len > 0 && len < MAX_PATH) {
            fs::path p(mod_path);
            fs::path cand = p.parent_path().parent_path().parent_path() / L"data";
            if (fs::exists(cand, ec)) {
                return cand;
            }
        }
    }

    // 2. Fallback to standard %ProgramData%\obs-studio\plugins\twitch-redeem-fx\data
    wchar_t pd[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"ProgramData", pd, MAX_PATH);
    fs::path base = (n > 0 && n < MAX_PATH) ? fs::path(pd) : fs::path(L"C:\\ProgramData");
    return base / L"obs-studio" / L"plugins" / L"twitch-redeem-fx" / L"data";
}

} // namespace trfx

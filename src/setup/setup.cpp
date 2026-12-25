// LightMonitor Setup - self-contained installer and uninstaller.
//
// Modes:
//   (no args)                     Installer UI (asInvoker; elevates on Install)
//   --uninstall                   Uninstaller UI
//   --unattended [--dir <path>] [--no-system] [--no-shortcuts]
//                                 Silent install for QA/automation
//   --uninstall-continue <dir> <0|1>
//                                 Internal: cleanup step run from a temp copy
//   --elevated                    Internal: marks the elevated relaunch
//
// Payload: LightMonitor.exe embedded as RCDATA resource 501.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <initguid.h>
#include <knownfolders.h>
#include <tlhelp32.h>

#include "app_version.h"
#include "gfx.h"
#include "text.h"
#include "theme.h"
#include "ui_style.h"
#include "widgets.h"

namespace {

constexpr UINT kPayloadResource = 501;
constexpr wchar_t kAppName[] = L"LightMonitor";
constexpr wchar_t kPublisher[] = L"Daniel Khadour";
constexpr wchar_t kRepoUrl[] = L"https://github.com/LightSuite/LightMonitor";
constexpr wchar_t kUninstallKey[] =
    L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\LightMonitor";
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kAppKey[] = L"Software\\LightMonitor";

struct Options {
    bool uninstall_mode = false;
    bool elevated = false;
    bool unattended = false;
    bool no_system = false;
    bool no_shortcuts = false;
    bool no_desktop = false;
    bool no_startmenu = false;
    bool no_launch = false;
    std::wstring dir_override;
    std::wstring uninstall_dir;
    bool uninstall_remove_data = false;
    bool uninstall_continue = false;
    bool auto_go = false;
};

Options g_opt;

struct SetupState {
    enum class Mode { Install, Uninstall };
    enum class Stage { Idle, Busy, Done };
    Mode mode = Mode::Install;
    Stage stage = Stage::Idle;
    bool opt_desktop = true;
    bool opt_start_menu = true;
    bool opt_launch = true;
    bool opt_remove_data = false;
    bool installed_before = false;
    bool install_ok = false;
    std::wstring install_dir;
    std::wstring status;
    bool status_error = false;
    std::wstring video_driver;
    bool video_ok = false;
    std::wstring monitor_name;
    bool monitor_found = false;
    bool monitor_ddc = false;
    HWND hwnd = nullptr;
    Theme theme;
    UiFonts fonts;
    int dpi = 96;
    HICON icon = nullptr;
    RECT rc_opt1{}, rc_opt2{}, rc_opt3{}, rc_primary{}, rc_secondary{};
    bool hover_primary = false, hover_secondary = false;
    int s(int v) const { return MulDiv(v, dpi, 96); }
};

std::wstring known_folder(REFKNOWNFOLDERID id)
{
    PWSTR raw = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &raw)) && raw) {
        out = raw;
        CoTaskMemFree(raw);
    }
    return out;
}

std::wstring join_ws(const std::wstring& a, const std::wstring& b)
{
    if (a.empty())
        return b;
    if (a.back() == L'\\')
        return a + b;
    return a + L"\\" + b;
}

std::wstring lower_ws(const std::wstring& s)
{
    std::wstring out = s;
    for (wchar_t& c : out) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return out;
}

bool file_exists(const std::wstring& path)
{
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring module_path()
{
    wchar_t buf[MAX_PATH * 4] = L"";
    DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return std::wstring(buf, n);
}

std::wstring default_install_dir()
{
    std::wstring pf = known_folder(FOLDERID_ProgramFiles);
    if (pf.empty()) {
        wchar_t buf[MAX_PATH] = L"";
        if (GetEnvironmentVariableW(L"ProgramFiles", buf, MAX_PATH))
            pf = buf;
    }
    return join_ws(pf.empty() ? L"C:\\Program Files" : pf, L"LightMonitor");
}

std::wstring desktop_lnk()
{
    std::wstring dir = known_folder(FOLDERID_Desktop);
    return join_ws(dir, L"LightMonitor.lnk");
}

std::wstring startmenu_lnk()
{
    std::wstring dir = known_folder(FOLDERID_Programs);
    return join_ws(dir, L"LightMonitor.lnk");
}

bool is_elevated()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    TOKEN_ELEVATION elev{};
    DWORD size = 0;
    const bool ok = GetTokenInformation(token, TokenElevation, &elev, sizeof(elev), &size) && elev.TokenIsElevated;
    CloseHandle(token);
    return ok;
}

bool create_link(const std::wstring& lnk, const std::wstring& target, const std::wstring& workdir,
                 const std::wstring& desc, const std::wstring& icon)
{
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                reinterpret_cast<void**>(&link))) ||
        !link)
        return false;
    link->SetPath(target.c_str());
    link->SetArguments(L"--window");
    if (!workdir.empty())
        link->SetWorkingDirectory(workdir.c_str());
    if (!desc.empty())
        link->SetDescription(desc.c_str());
    if (!icon.empty())
        link->SetIconLocation(icon.c_str(), 0);
    IPersistFile* file = nullptr;
    bool ok = false;
    if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file))) && file) {
        ok = SUCCEEDED(file->Save(lnk.c_str(), TRUE));
        file->Release();
    }
    link->Release();
    return ok;
}

bool delete_file_if_exists(const std::wstring& path)
{
    if (DeleteFileW(path.c_str()))
        return true;
    const DWORD e = GetLastError();
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
}

bool write_payload(const std::wstring& target, std::wstring& error)
{
    HINSTANCE inst = GetModuleHandleW(nullptr);
    HRSRC res = FindResourceW(inst, MAKEINTRESOURCEW(kPayloadResource), RT_RCDATA);
    if (!res) {
        error = L"The installer payload is missing.";
        return false;
    }
    DWORD size = SizeofResource(inst, res);
    const void* data = LockResource(LoadResource(inst, res));
    if (!data || size == 0) {
        error = L"Could not read the installer payload.";
        return false;
    }
    HANDLE f = CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        error = L"Could not write " + target +
                L". If LightMonitor is running, close it and try again.";
        return false;
    }
    const BYTE* p = static_cast<const BYTE*>(data);
    DWORD left = size;
    bool ok = true;
    while (left > 0) {
        DWORD wrote = 0;
        const DWORD chunk = std::min<DWORD>(left, 1u << 20);
        if (!WriteFile(f, p, chunk, &wrote, nullptr) || wrote != chunk) {
            ok = false;
            break;
        }
        p += chunk;
        left -= chunk;
    }
    CloseHandle(f);
    if (!ok) {
        DeleteFileW(target.c_str());
        error = L"Could not write " + target + L".";
        return false;
    }
    return true;
}

bool reg_set_string(HKEY root, const wchar_t* subkey, const wchar_t* name, const std::wstring& value)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &key, nullptr) !=
        ERROR_SUCCESS)
        return false;
    const DWORD bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    const LONG r = RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), bytes);
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

bool reg_set_dword(HKEY root, const wchar_t* subkey, const wchar_t* name, DWORD value)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &key, nullptr) !=
        ERROR_SUCCESS)
        return false;
    const LONG r = RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

void reg_delete_tree(HKEY root, const wchar_t* subkey)
{
    RegDeleteTreeW(root, subkey);
}

void reg_delete_value(HKEY root, const wchar_t* subkey, const wchar_t* name)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &key) == ERROR_SUCCESS) {
        RegDeleteValueW(key, name);
        RegCloseKey(key);
    }
}

bool dir_exists(const std::wstring& p)
{
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

// Recursive delete without following reparse points; best effort with retries.
bool remove_dir_recursive(const std::wstring& dir, int depth = 0)
{
    if (depth > 32)
        return false;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(join_ws(dir, L"*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
                continue;
            const std::wstring child = join_ws(dir, fd.cFileName);
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
                    RemoveDirectoryW(child.c_str());
                else
                    remove_dir_recursive(child, depth + 1);
            } else {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0)
                    SetFileAttributesW(child.c_str(), fd.dwFileAttributes & ~FILE_ATTRIBUTE_READONLY);
                DeleteFileW(child.c_str());
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (RemoveDirectoryW(dir.c_str()))
            return true;
        if (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND)
            return true;
        Sleep(120);
    }
    return !dir_exists(dir);
}

void close_running_app()
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                if (_wcsicmp(pe.szExeFile, L"LightMonitor.exe") == 0) {
                    HANDLE p = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
                    if (p) {
                        TerminateProcess(p, 0);
                        WaitForSingleObject(p, 1000);
                        CloseHandle(p);
                    }
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }
    Sleep(150);
}

bool install_product(const std::wstring& dir, bool create_desktop, bool create_startmenu,
                     bool elevated_allowed_system, std::wstring& status, bool& error)
{
    error = false;
    auto fail = [&](const std::wstring& msg) {
        status = msg;
        error = true;
        return false;
    };
    const int mk = SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    if (mk != ERROR_SUCCESS && mk != ERROR_ALREADY_EXISTS && mk != ERROR_FILE_EXISTS)
        return fail(L"Could not create " + dir);
    const std::wstring exe = join_ws(dir, L"LightMonitor.exe");
    const std::wstring uninst = join_ws(dir, L"Uninstall.exe");
    close_running_app();
    std::wstring werr;
    if (!write_payload(exe, werr))
        return fail(werr);
    const std::wstring self = module_path();
    if (lower_ws(self) != lower_ws(uninst)) {
        if (!CopyFileW(self.c_str(), uninst.c_str(), FALSE))
            return fail(L"Could not install the uninstaller to " + uninst);
    }
    if (create_desktop)
        create_link(desktop_lnk(), exe, dir, L"LightMonitor - monitor control over DDC/CI", exe);
    if (create_startmenu)
        create_link(startmenu_lnk(), exe, dir, L"LightMonitor - monitor control over DDC/CI", exe);
    if (elevated_allowed_system) {
        wchar_t date[16] = L"";
        SYSTEMTIME st{};
        GetLocalTime(&st);
        swprintf(date, 16, L"%04d%02d%02d", st.wYear, st.wMonth, st.wDay);
        unsigned long long size_bytes = 0;
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(exe.c_str(), GetFileExInfoStandard, &fad))
            size_bytes += (static_cast<unsigned long long>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
        if (GetFileAttributesExW(uninst.c_str(), GetFileExInfoStandard, &fad))
            size_bytes += (static_cast<unsigned long long>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"DisplayName", kAppName);
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"DisplayVersion", LIGHTMONITOR_VERSION_WIDE);
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"Publisher", kPublisher);
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"DisplayIcon", exe + L",0");
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"InstallLocation", dir);
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"UninstallString", L"\"" + uninst + L"\" --uninstall");
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"QuietUninstallString",
                       L"\"" + uninst + L"\" --uninstall --unattended");
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"InstallDate", date);
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"URLInfoAbout", kRepoUrl);
        reg_set_dword(HKEY_LOCAL_MACHINE, kUninstallKey, L"EstimatedSize",
                      static_cast<DWORD>((size_bytes + 1023) / 1024));
        reg_set_dword(HKEY_LOCAL_MACHINE, kUninstallKey, L"NoModify", 1);
        reg_set_dword(HKEY_LOCAL_MACHINE, kUninstallKey, L"NoRepair", 1);
    }
    status = L"LightMonitor " LIGHTMONITOR_VERSION_WIDE L" installed to " + dir;
    return true;
}

bool uninstall_cleanup(const std::wstring& dir, bool remove_data, bool remove_system, std::wstring& status)
{
    close_running_app();
    bool ok = true;
    if (!delete_file_if_exists(desktop_lnk()) || !delete_file_if_exists(startmenu_lnk()))
        ok = false;
    reg_delete_value(HKEY_CURRENT_USER, kRunKey, L"LightMonitor");
    if (remove_system)
        reg_delete_tree(HKEY_LOCAL_MACHINE, kUninstallKey);
    if (remove_data)
        reg_delete_tree(HKEY_CURRENT_USER, kAppKey);
    if (!dir.empty() && !remove_dir_recursive(dir))
        ok = false;
    status = ok ? L"LightMonitor was uninstalled." : L"Some files could not be removed; close LightMonitor and try again.";
    return ok;
}

std::vector<std::wstring> split_args(const std::wstring& cmd)
{
    std::vector<std::wstring> out;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(cmd.c_str(), &argc);
    if (!argv)
        return out;
    for (int i = 1; i < argc; ++i)
        out.emplace_back(argv[i]);
    LocalFree(argv);
    return out;
}

// Starts the cleanup step from a temp copy of this exe (so the install
// directory, including the running Uninstall.exe, can be fully deleted).
bool spawn_temp_uninstaller(const std::wstring& dir, bool remove_data, bool no_system)
{
    wchar_t tmp[MAX_PATH] = L"";
    GetTempPathW(MAX_PATH, tmp);
    const std::wstring temp_exe = join_ws(tmp, L"LightMonitorUninstall.exe");
    const std::wstring self = module_path();
    if (lower_ws(self) != lower_ws(temp_exe)) {
        if (!CopyFileW(self.c_str(), temp_exe.c_str(), FALSE))
            return false;
    }
    std::wstring args = L"--uninstall-continue \"" + dir + L"\" " + (remove_data ? L"1" : L"0");
    if (no_system)
        args += L" --no-system";
    std::wstring cmd = L"\"" + temp_exe + L"\" " + args;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');
    if (!CreateProcessW(temp_exe.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si,
                        &pi))
        return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool elevate_and_relaunch(const std::wstring& extra_args)
{
    const std::wstring self = module_path();
    std::wstring args = extra_args;
    if (!args.empty())
        args.push_back(L' ');
    args += L"--elevated";
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = self.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei))
        return false;
    if (sei.hProcess)
        CloseHandle(sei.hProcess);
    return true;
}

std::wstring parent_dir(const std::wstring& path)
{
    const size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? std::wstring() : path.substr(0, pos);
}

void allow_child_foreground(DWORD pid)
{
    if (pid != 0)
        AllowSetForegroundWindow(pid);
}

std::wstring launch_cmdline(const std::wstring& exe, const std::wstring& args)
{
    std::wstring cmd = L"\"" + exe + L"\"";
    if (!args.empty())
        cmd += L" " + args;
    return cmd;
}

bool spawn_direct(const std::wstring& exe, const std::wstring& args, DWORD& pid)
{
    const std::wstring cmd = launch_cmdline(exe, args);
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');
    const std::wstring workdir = parent_dir(exe);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        workdir.empty() ? nullptr : workdir.c_str(), &si, &pi))
        return false;
    pid = pi.dwProcessId;
    allow_child_foreground(pid);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool spawn_with_shell_token(const std::wstring& exe, const std::wstring& args, DWORD& pid)
{
    HWND shell = GetShellWindow();
    if (!shell)
        return false;
    DWORD shell_pid = 0;
    GetWindowThreadProcessId(shell, &shell_pid);
    if (!shell_pid)
        return false;
    HANDLE shell_proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, shell_pid);
    if (!shell_proc)
        return false;
    HANDLE token = nullptr;
    const bool opened = OpenProcessToken(shell_proc, TOKEN_DUPLICATE | TOKEN_QUERY, &token) != FALSE;
    CloseHandle(shell_proc);
    if (!opened || !token)
        return false;
    HANDLE primary = nullptr;
    const bool duplicated =
        DuplicateTokenEx(token, MAXIMUM_ALLOWED, nullptr, SecurityImpersonation, TokenPrimary,
                         &primary) != FALSE;
    CloseHandle(token);
    if (!duplicated || !primary)
        return false;
    const std::wstring cmd = launch_cmdline(exe, args);
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');
    const std::wstring workdir = parent_dir(exe);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    const bool created =
        CreateProcessWithTokenW(primary, LOGON_WITH_PROFILE, exe.c_str(), mutable_cmd.data(), 0,
                                nullptr, workdir.empty() ? nullptr : workdir.c_str(), &si, &pi) !=
        FALSE;
    CloseHandle(primary);
    if (!created)
        return false;
    pid = pi.dwProcessId;
    allow_child_foreground(pid);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

void launch_app_unelevated(const std::wstring& exe, const std::wstring& args = L"")
{
    DWORD pid = 0;
    if (spawn_with_shell_token(exe, args, pid))
        return;
    if (!is_elevated() && spawn_direct(exe, args, pid))
        return;
    wchar_t win[MAX_PATH] = L"";
    const UINT n = GetWindowsDirectoryW(win, static_cast<UINT>(std::size(win)));
    if (n == 0 || n >= std::size(win))
        return;
    const std::wstring explorer = join_ws(win, L"explorer.exe");
    const std::wstring cmd = L"\"" + explorer + L"\" " + launch_cmdline(exe, args);
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(explorer.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                       nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

// ------------------------------------------------------------ detection ----

struct DetectedMonitor {
    std::wstring name;
    int count = 0;
    bool ddc_ok = false;
};

typedef BOOL (WINAPI* PFN_EnumMonitors)(HDC, LPCRECT, MONITORENUMPROC, LPARAM);
typedef BOOL (WINAPI* PFN_GetCount)(HMONITOR, LPDWORD);
typedef struct {
    HANDLE handle;
    WCHAR desc[128];
} PHYS_MON;
typedef BOOL (WINAPI* PFN_GetPhys)(HMONITOR, DWORD, PHYS_MON*);
typedef BOOL (WINAPI* PFN_Destroy)(DWORD, PHYS_MON*);
typedef BOOL (WINAPI* PFN_GetVcp)(HANDLE, BYTE, LPVOID, LPDWORD, LPDWORD);
typedef BOOL (WINAPI* PFN_CapsLen)(HANDLE, LPDWORD);
typedef BOOL (WINAPI* PFN_CapsReply)(HANDLE, LPSTR, DWORD);

struct MonitorEnumCtx {
    PFN_GetCount get_count = nullptr;
    PFN_GetPhys get_phys = nullptr;
    PFN_Destroy destroy = nullptr;
    PFN_GetVcp get_vcp = nullptr;
    PFN_CapsLen caps_len = nullptr;
    PFN_CapsReply caps_reply = nullptr;
    DetectedMonitor* out = nullptr;
};

BOOL CALLBACK detect_monitor_cb(HMONITOR hmon, HDC, LPRECT, LPARAM lp)
{
    auto* ctx = reinterpret_cast<MonitorEnumCtx*>(lp);
    if (!ctx || !ctx->out || !ctx->get_count || !ctx->get_phys)
        return TRUE;
    DWORD count = 0;
    if (!ctx->get_count(hmon, &count) || count == 0)
        return TRUE;
    if (count > 16)
        count = 16;
    PHYS_MON* arr = static_cast<PHYS_MON*>(calloc(count, sizeof(PHYS_MON)));
    if (!arr)
        return TRUE;
    if (ctx->get_phys(hmon, count, arr)) {
        for (DWORD i = 0; i < count; ++i) {
            if (ctx->out->name.empty() && arr[i].desc[0])
                ctx->out->name = arr[i].desc;
            // Some AMD drivers return a zero physical-monitor handle and still
            // answer DDC/CI through it (same handling as lightmonitor.c).
            if (!ctx->out->ddc_ok) {
                DWORD cur = 0, max = 0;
                for (int attempt = 0; attempt < 5 && !ctx->out->ddc_ok; ++attempt) {
                    if (ctx->get_vcp &&
                        (ctx->get_vcp(arr[i].handle, 0x10, nullptr, &cur, &max) ||
                         ctx->get_vcp(arr[i].handle, 0x12, nullptr, &cur, &max))) {
                        ctx->out->ddc_ok = true;
                        break;
                    }
                    Sleep(80);
                }
                if (!ctx->out->ddc_ok && ctx->caps_len && ctx->caps_reply) {
                    DWORD len = 0;
                    if (ctx->caps_len(arr[i].handle, &len) && len > 0 && len <= 8192) {
                        std::vector<char> caps(len + 1, 0);
                        if (ctx->caps_reply(arr[i].handle, caps.data(), len))
                            ctx->out->ddc_ok = true;
                    }
                }
            }
            ctx->out->count++;
        }
    }
    if (ctx->destroy)
        ctx->destroy(count, arr);
    free(arr);
    return TRUE;
}

void detect_hardware(SetupState& st)
{
    std::wstring primary, first;
    for (DWORD i = 0;; ++i) {
        DISPLAY_DEVICEW dd{};
        dd.cb = sizeof(dd);
        if (!EnumDisplayDevicesW(nullptr, i, &dd, 0))
            break;
        if ((dd.StateFlags & DISPLAY_DEVICE_ACTIVE) &&
            !(dd.StateFlags & DISPLAY_DEVICE_MIRRORING_DRIVER) && dd.DeviceString[0]) {
            if (dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) {
                primary = dd.DeviceString;
                break;
            }
            if (first.empty())
                first = dd.DeviceString;
        }
    }
    st.video_driver = !primary.empty() ? primary : first;
    st.video_ok = !st.video_driver.empty();
    if (!st.video_ok)
        st.video_driver = L"Not detected";

    HMODULE user = GetModuleHandleW(L"user32.dll");
    HMODULE dxva = LoadLibraryW(L"dxva2.dll");
    auto enum_monitors = user ? reinterpret_cast<PFN_EnumMonitors>(
                                    reinterpret_cast<void*>(GetProcAddress(user, "EnumDisplayMonitors")))
                              : nullptr;
    MonitorEnumCtx ctx;
    DetectedMonitor mon;
    ctx.out = &mon;
    if (dxva) {
        ctx.get_count = reinterpret_cast<PFN_GetCount>(
            reinterpret_cast<void*>(GetProcAddress(dxva, "GetNumberOfPhysicalMonitorsFromHMONITOR")));
        ctx.get_phys = reinterpret_cast<PFN_GetPhys>(
            reinterpret_cast<void*>(GetProcAddress(dxva, "GetPhysicalMonitorsFromHMONITOR")));
        ctx.destroy = reinterpret_cast<PFN_Destroy>(
            reinterpret_cast<void*>(GetProcAddress(dxva, "DestroyPhysicalMonitors")));
        ctx.get_vcp = reinterpret_cast<PFN_GetVcp>(
            reinterpret_cast<void*>(GetProcAddress(dxva, "GetVCPFeatureAndVCPFeatureReply")));
        ctx.caps_len = reinterpret_cast<PFN_CapsLen>(
            reinterpret_cast<void*>(GetProcAddress(dxva, "GetCapabilitiesStringLength")));
        ctx.caps_reply = reinterpret_cast<PFN_CapsReply>(
            reinterpret_cast<void*>(GetProcAddress(dxva, "CapabilitiesRequestAndCapabilitiesReply")));
    }
    if (enum_monitors)
        enum_monitors(nullptr, nullptr, detect_monitor_cb, reinterpret_cast<LPARAM>(&ctx));
    if (dxva)
        FreeLibrary(dxva);
    st.monitor_found = mon.count > 0;
    st.monitor_name = st.monitor_found ? (mon.name.empty() ? L"Physical monitor" : mon.name)
                                       : L"No monitor detected";
    st.monitor_ddc = mon.ddc_ok;
}

// ------------------------------------------------------------------ UI ----

void paint_setup(SetupState& st)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(st.hwnd, &ps);
    RECT rc{};
    GetClientRect(st.hwnd, &rc);
    const int w = rc.right, h = rc.bottom;
    Canvas c;
    if (!c.begin(dc, w, h, st.theme.bg, st.dpi)) {
        EndPaint(st.hwnd, &ps);
        return;
    }
    const int pad = st.s(24);
    if (st.icon) {
        DrawIconEx(c.dc(), pad, pad, st.icon, st.s(44), st.s(44), 0, nullptr, DI_NORMAL);
        c.sync_gdi();
    }
    const int tx = pad + st.s(58);
    const bool uninstall = st.mode == SetupState::Mode::Uninstall;
    c.text(st.fonts.title, uninstall ? L"Uninstall LightMonitor" : L"LightMonitor Setup",
           RECT{ tx, pad - st.s(2), w - pad, pad + st.s(24) }, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX,
           st.theme.text);
    std::wstring subtitle = uninstall ? (L"LightMonitor " LIGHTMONITOR_VERSION_WIDE)
                                      : (L"Version " LIGHTMONITOR_VERSION_WIDE L" \u00B7 Created by Daniel Khadour");
    c.text(st.fonts.small, subtitle, RECT{ tx, pad + st.s(22), w - pad, pad + st.s(42) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, st.theme.text2);

    int y = pad + st.s(68);
    const int left = pad;
    const int right = w - pad;

    auto checkbox = [&](RECT r, const std::wstring& label, bool checked) {
        const int size = st.s(18);
        RECT box{ r.left, r.top + (r.bottom - r.top - size) / 2, r.left + size,
                  r.top + (r.bottom - r.top - size) / 2 + size };
        c.boxed(box.left, box.top, box.right, box.bottom, st.s(4), checked ? st.theme.accent : st.theme.bg,
                checked ? st.theme.accent : blend_color(st.theme.bg, st.theme.text2, 0.65));
        if (checked)
            c.text(st.fonts.icons_small, L"\uE73E", box, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX,
                   st.theme.on_accent);
        c.text(st.fonts.body, label, RECT{ box.right + st.s(10), r.top, r.right, r.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, st.theme.text);
    };
    auto button = [&](RECT r, const std::wstring& label, bool primary, bool danger, bool hover, bool enabled) {
        COLORREF fill = primary ? (hover ? style_accent_hover(st.theme) : st.theme.accent)
                                : danger ? (hover ? blend_color(st.theme.bad, st.theme.text, 0.12) : st.theme.bad)
                                         : (hover ? st.theme.hover : st.theme.control);
        COLORREF edge = primary || danger ? fill : st.theme.border;
        COLORREF fg = primary ? st.theme.on_accent : danger ? (st.theme.dark ? RGB(0, 0, 0) : RGB(255, 255, 255))
                                                             : st.theme.text;
        if (!enabled) {
            fill = st.theme.control;
            edge = st.theme.border;
            fg = style_disabled(st.theme);
        }
        c.boxed(r.left, r.top, r.right, r.bottom, st.s(6), fill, edge);
        c.text(st.fonts.button, label, r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, fg);
    };

    if (st.stage == SetupState::Stage::Done) {
        c.text(st.fonts.body_strong, uninstall ? L"LightMonitor was uninstalled." : L"LightMonitor is installed.",
               RECT{ left, y, right, y + st.s(26) }, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, st.theme.text);
        y += st.s(34);
        draw_wrapped(c, st.fonts.body, st.status, RECT{ left, y, right, y + st.s(80) }, st.theme.text2, st.s(20), 4);
        RECT btn{ right - st.s(116), h - pad - st.s(32), right, h - pad };
        st.rc_primary = btn;
        button(btn, uninstall ? L"Close" : L"Finish", true, false, st.hover_primary, true);
        c.end(0, 0);
        EndPaint(st.hwnd, &ps);
        return;
    }

    if (uninstall) {
        draw_wrapped(c, st.fonts.body, L"Remove LightMonitor from this computer? The installed files, shortcuts and the "
                                     L"uninstall entry in Windows Settings will be removed.",
                     RECT{ left, y, right, y + st.s(70) }, st.theme.text2, st.s(20), 4);
        y += st.s(58);
        st.rc_opt1 = RECT{ left, y, right, y + st.s(26) };
        checkbox(st.rc_opt1, L"Also remove settings and saved state", st.opt_remove_data);
        y += st.s(42);
        if (!st.status.empty()) {
            draw_wrapped(c, st.fonts.small_strong, st.status, RECT{ left, y, right, y + st.s(44) },
                         st.status_error ? st.theme.bad : st.theme.accent, st.s(17), 2);
        }
        const int bw = st.s(116), bh = st.s(32);
        st.rc_primary = RECT{ right - bw, h - pad - bh, right, h - pad };
        st.rc_secondary = RECT{ st.rc_primary.left - st.s(8) - st.s(96), h - pad - bh,
                                st.rc_primary.left - st.s(8), h - pad };
        button(st.rc_secondary, L"Cancel", false, false, st.hover_secondary, st.stage == SetupState::Stage::Idle);
        button(st.rc_primary, L"Uninstall", false, true, st.hover_primary, st.stage == SetupState::Stage::Idle);
        c.end(0, 0);
        EndPaint(st.hwnd, &ps);
        return;
    }

    // Install / update.
    if (st.installed_before)
        c.text(st.fonts.small_strong, L"An existing installation will be updated in place.", RECT{ left, y, right, y + st.s(18) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, st.theme.accent);
    else
        c.text(st.fonts.small, L"Installs LightMonitor for all users. Windows will ask for administrator rights.",
               RECT{ left, y, right, y + st.s(18) }, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               st.theme.text2);
    y += st.s(26);

    c.text(st.fonts.section, L"SYSTEM CHECK", RECT{ left, y, right, y + st.s(16) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, st.theme.text2);
    y += st.s(18);
    const int card_h = st.s(60);
    c.boxed(left, y, right, y + card_h, st.s(8), st.theme.card, st.theme.border);
    auto check_row = [&](int row_y, const std::wstring& label, const std::wstring& value, int state) {
        const COLORREF col = state == 2 ? st.theme.good : (state == 1 ? st.theme.warn : st.theme.bad);
        const wchar_t* glyph = state == 2 ? L"\uE73E" : L"\uE7BA";
        c.text(st.fonts.icons_small, glyph,
               RECT{ left + st.s(12), row_y, left + st.s(28), row_y + st.s(24) },
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, col);
        c.text(st.fonts.small, label,
               RECT{ left + st.s(34), row_y, left + st.s(126), row_y + st.s(24) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, st.theme.text2);
        c.text(st.fonts.body, value,
               RECT{ left + st.s(132), row_y, right - st.s(12), row_y + st.s(24) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, st.theme.text);
    };
    check_row(y + st.s(6), L"Video driver", st.video_driver, st.video_ok ? 2 : 0);
    std::wstring mon_val = st.monitor_found ? st.monitor_name : L"No monitor detected";
    if (st.monitor_found)
        mon_val += st.monitor_ddc ? L"  \u00B7  DDC/CI OK" : L"  \u00B7  DDC/CI not answering";
    check_row(y + st.s(31), L"Monitor", mon_val,
              !st.monitor_found ? 0 : (st.monitor_ddc ? 2 : 1));
    y += card_h + st.s(12);

    c.text(st.fonts.section, L"INSTALL LOCATION", RECT{ left, y, right, y + st.s(16) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, st.theme.text2);
    y += st.s(18);
    c.boxed(left, y, right, y + st.s(32), st.s(6), st.theme.card, st.theme.border);
    c.text(st.fonts.small, st.install_dir, RECT{ left + st.s(10), y, right - st.s(10), y + st.s(32) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_PATH_ELLIPSIS | DT_NOPREFIX, st.theme.text);
    y += st.s(44);

    st.rc_opt1 = RECT{ left, y, right, y + st.s(26) };
    checkbox(st.rc_opt1, L"Create a Desktop shortcut", st.opt_desktop);
    y += st.s(30);
    st.rc_opt2 = RECT{ left, y, right, y + st.s(26) };
    checkbox(st.rc_opt2, L"Create a Start Menu shortcut", st.opt_start_menu);
    y += st.s(30);
    st.rc_opt3 = RECT{ left, y, right, y + st.s(26) };
    checkbox(st.rc_opt3, L"Launch LightMonitor after installing", st.opt_launch);
    y += st.s(34);
    if (!st.status.empty()) {
        draw_wrapped(c, st.fonts.small_strong, st.status, RECT{ left, y, right, y + st.s(44) },
                     st.status_error ? st.theme.bad : st.theme.accent, st.s(17), 2);
    }

    const int bw = st.s(116), bh = st.s(32);
    st.rc_primary = RECT{ right - bw, h - pad - bh, right, h - pad };
    st.rc_secondary = RECT{ st.rc_primary.left - st.s(8) - st.s(96), h - pad - bh,
                            st.rc_primary.left - st.s(8), h - pad };
    const bool idle = st.stage == SetupState::Stage::Idle;
    button(st.rc_secondary, L"Cancel", false, false, st.hover_secondary, idle);
    button(st.rc_primary, st.installed_before ? L"Update" : L"Install", true, false, st.hover_primary, idle);
    c.end(0, 0);
    EndPaint(st.hwnd, &ps);
}

void do_install(SetupState& st)
{
    st.stage = SetupState::Stage::Busy;
    st.status = L"Installing...";
    st.status_error = false;
    InvalidateRect(st.hwnd, nullptr, FALSE);
    UpdateWindow(st.hwnd);
    const bool system = !g_opt.no_system && g_opt.elevated;
    const bool ok = install_product(st.install_dir, st.opt_desktop, st.opt_start_menu, system, st.status,
                                    st.status_error);
    st.install_ok = ok;
    st.stage = SetupState::Stage::Done;
    InvalidateRect(st.hwnd, nullptr, FALSE);
}

void do_uninstall(SetupState& st)
{
    if (!g_opt.elevated && !g_opt.no_system) {
        // Elevate: rerun self as elevated uninstaller (carry the data option).
        std::wstring args = L"--uninstall";
        if (st.opt_remove_data)
            args += L" --remove-data";
        args += L" --auto";
        if (!elevate_and_relaunch(args)) {
            st.status = L"Administrator rights are required to uninstall.";
            st.status_error = true;
            return;
        }
        PostMessageW(st.hwnd, WM_CLOSE, 0, 0);
        return;
    }
    st.stage = SetupState::Stage::Busy;
    close_running_app();
    if (!spawn_temp_uninstaller(st.install_dir, st.opt_remove_data, g_opt.no_system)) {
        st.stage = SetupState::Stage::Idle;
        st.status = L"Could not prepare the uninstaller.";
        st.status_error = true;
        return;
    }
    PostMessageW(st.hwnd, WM_CLOSE, 0, 0);
}

LRESULT CALLBACK setup_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    SetupState* st = reinterpret_cast<SetupState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        st = static_cast<SetupState*>(cs->lpCreateParams);
        st->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return TRUE;
    }
    if (!st)
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    switch (msg) {
    case WM_PAINT:
        paint_setup(*st);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        auto in = [&](RECT r) { return pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom; };
        st->hover_primary = in(st->rc_primary);
        st->hover_secondary = in(st->rc_secondary);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        auto in = [&](RECT r) { return pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom; };
        auto in_row = [&](RECT r) {
            return pt.x >= r.left && pt.x < r.right && pt.y >= r.top - st->s(3) && pt.y < r.bottom + st->s(3);
        };
        if (st->stage == SetupState::Stage::Done) {
            if (in(st->rc_primary)) {
                if (st->mode == SetupState::Mode::Install && st->install_ok && st->opt_launch)
                    launch_app_unelevated(join_ws(st->install_dir, L"LightMonitor.exe"), L"--window");
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            }
            return 0;
        }
        if (st->stage != SetupState::Stage::Idle)
            return 0;
        if (st->mode == SetupState::Mode::Uninstall) {
            if (in_row(st->rc_opt1)) {
                st->opt_remove_data = !st->opt_remove_data;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (in(st->rc_primary)) {
                do_uninstall(*st);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        } else {
            if (in_row(st->rc_opt1)) {
                st->opt_desktop = !st->opt_desktop;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (in_row(st->rc_opt2)) {
                st->opt_start_menu = !st->opt_start_menu;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (in_row(st->rc_opt3)) {
                st->opt_launch = !st->opt_launch;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (in(st->rc_primary)) {
                if (!g_opt.elevated && !g_opt.no_system) {
                    std::wstring extra;
                    if (!st->opt_desktop)
                        extra += L" --no-desktop";
                    if (!st->opt_start_menu)
                        extra += L" --no-startmenu";
                    if (!st->opt_launch)
                        extra += L" --no-launch";
                    if (!g_opt.dir_override.empty())
                        extra += L" --dir \"" + g_opt.dir_override + L"\"";
                    extra += L" --auto";
                    if (!elevate_and_relaunch(extra)) {
                        st->status = L"Administrator rights are required to install for all users.";
                        st->status_error = true;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    } else {
                        PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    }
                    return 0;
                }
                do_install(*st);
                return 0;
            }
        }
        if (in(st->rc_secondary)) {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;
        }
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void enable_dpi_awareness()
{
    using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32)
        return;
    auto fn = reinterpret_cast<SetProcessDpiAwarenessContextFn>(
        reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
    if (fn && fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
        return;
    using SetProcessDPIAwareFn = BOOL(WINAPI*)();
    auto aware = reinterpret_cast<SetProcessDPIAwareFn>(
        reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDPIAware")));
    if (aware)
        aware();
}

Options parse_options()
{
    Options o;
    for (const std::wstring& a : split_args(GetCommandLineW())) {
        if (a == L"--uninstall")
            o.uninstall_mode = true;
        else if (a == L"--elevated")
            o.elevated = true;
        else if (a == L"--unattended")
            o.unattended = true;
        else if (a == L"--no-system")
            o.no_system = true;
        else if (a == L"--no-shortcuts")
            o.no_shortcuts = true;
        else if (a == L"--no-desktop")
            o.no_desktop = true;
        else if (a == L"--no-startmenu")
            o.no_startmenu = true;
        else if (a == L"--no-launch")
            o.no_launch = true;
        else if (a == L"--remove-data")
            o.uninstall_remove_data = true;
        else if (a == L"--auto")
            o.auto_go = true;
        else if (a == L"--uninstall-continue")
            o.uninstall_continue = true;
    }
    // Second pass with index access for value-taking flags.
    std::vector<std::wstring> args = split_args(GetCommandLineW());
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == L"--dir" && i + 1 < args.size())
            o.dir_override = args[++i];
        else if (args[i] == L"--uninstall-continue" && i + 2 < args.size()) {
            o.uninstall_continue = true;
            o.uninstall_dir = args[++i];
            o.uninstall_remove_data = args[++i] == L"1";
        }
    }
    return o;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    enable_dpi_awareness();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    g_opt = parse_options();
    g_opt.elevated = g_opt.elevated || is_elevated();

    if (g_opt.uninstall_continue) {
        std::wstring status;
        const bool ok = uninstall_cleanup(g_opt.uninstall_dir, g_opt.uninstall_remove_data, !g_opt.no_system, status);
        // Self-delete the temp copy after this process exits.
        wchar_t cmd[MAX_PATH + 64] = L"";
        swprintf(cmd, std::size(cmd), L"cmd.exe /c ping -n 2 127.0.0.1 >nul & del /f /q \"%ls\"", module_path().c_str());
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> mutable_cmd(cmd, cmd + wcslen(cmd));
        mutable_cmd.push_back(L'\0');
        if (CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                           &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        return ok ? 0 : 1;
    }

    if (g_opt.unattended) {
        if (g_opt.uninstall_mode) {
            const std::wstring dir = !g_opt.dir_override.empty() ? g_opt.dir_override
                                      : !g_opt.uninstall_dir.empty() ? g_opt.uninstall_dir
                                                                     : default_install_dir();
            close_running_app();
            return spawn_temp_uninstaller(dir, g_opt.uninstall_remove_data, g_opt.no_system) ? 0 : 1;
        }
        const std::wstring dir = g_opt.dir_override.empty() ? default_install_dir() : g_opt.dir_override;
        std::wstring status;
        bool error = false;
        const bool ok = install_product(dir, !g_opt.no_shortcuts, !g_opt.no_shortcuts,
                                        !g_opt.no_system && g_opt.elevated, status, error);
        return ok ? 0 : 1;
    }

    if (!text_init())
        return 1;

    auto* st = new SetupState();
    st->mode = g_opt.uninstall_mode ? SetupState::Mode::Uninstall : SetupState::Mode::Install;
    st->theme = load_theme(0);
    HDC screen = GetDC(nullptr);
    st->dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(nullptr, screen);
    if (st->dpi < 96)
        st->dpi = 96;
    st->fonts = make_ui_fonts(st->dpi, 100);
    st->icon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                             st->s(44), st->s(44), LR_DEFAULTCOLOR));
    st->install_dir = g_opt.dir_override.empty() ? default_install_dir() : g_opt.dir_override;
    if (st->mode == SetupState::Mode::Install) {
        st->installed_before = file_exists(join_ws(st->install_dir, L"LightMonitor.exe"));
        st->opt_desktop = !g_opt.no_desktop && !g_opt.no_shortcuts;
        st->opt_start_menu = !g_opt.no_startmenu && !g_opt.no_shortcuts;
        st->opt_launch = !g_opt.no_launch;
        detect_hardware(*st);
    }
    st->opt_remove_data = g_opt.uninstall_remove_data;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = setup_proc;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(101));
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"LightMonitor.Setup";
    RegisterClassExW(&wc);

    const int cw = st->s(560);
    const int ch = st->s(st->mode == SetupState::Mode::Install ? 500 : 396);
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
    RECT wr{ 0, 0, cw, ch };
    AdjustWindowRectEx(&wr, style, FALSE, 0);
    const int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    const int x = work.left + ((work.right - work.left) - ww) / 2;
    const int y = work.top + ((work.bottom - work.top) - wh) / 2;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, st->mode == SetupState::Mode::Uninstall ? L"Uninstall LightMonitor" : L"LightMonitor Setup",
                                style, x, y, ww, wh, nullptr, nullptr, instance, st);
    if (!hwnd) {
        delete st;
        text_shutdown();
        return 1;
    }
    apply_window_theme(hwnd, st->theme);
    if (g_opt.auto_go) {
        UpdateWindow(hwnd);
        if (st->mode == SetupState::Mode::Uninstall)
            do_uninstall(*st);
        else
            do_install(*st);
    }
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (st->icon)
        DestroyIcon(st->icon);
    delete st;
    text_shutdown();
    return 0;
}

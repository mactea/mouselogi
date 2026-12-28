#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#include <setupapi.h>
#include <shellapi.h>
#include <psapi.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <winioctl.h>
#include <wbemidl.h>
#include <comdef.h>
#include <shlobj.h>
#include <shldisp.h>
#include <exdisp.h>
#include <sddl.h>
#include <taskschd.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cwchar>
#include <exception>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include <array>
#include <set>
#include <memory>
#include <mutex>
#include <dbt.h>
#include "src/ConfigFile.h"
#include "src/MouseCatalog.h"
#include "src/HidIo.h"
#include "src/Resource.h"
#include "src/Version.h"

namespace
{
#include "src/Mapping.h"
    using Microsoft::WRL::ComPtr;
    HHOOK g_hook = nullptr;
    const wchar_t kSingleInstanceMutexName[] = L"Local\\MouseLogiNative.SingleInstance";
    const wchar_t kQuitEventName[] = L"Local\\MouseLogiNative.QuitEvent";
    const wchar_t kTrayWindowClassName[] = L"MouseLogiNative.TrayWindow";
    const DWORD kResetWaitMs = 60000;
    const DWORD kResetPollMs = 1000;
    const UINT kTrayIconId = 1;
    const UINT kTrayCallbackMessage = WM_APP + 1;
    const UINT kTrayShowMenuMessage = WM_APP + 2;
    const UINT kTrayMenuOpenConfig = 1001;
    const UINT kTrayMenuReset = 1002;
    const UINT kTrayMenuExit = 1003;
    const UINT kOpenNotes = 1115, kToggleNotes = 1116;
    const DWORD kTrayMenuDebounceMs = 300;

    std::wstring g_configPath;
    HWND g_trayWindow = NULL;
    // Owned by the input thread, which also owns the mouse hook. See InputThread.h.
    std::atomic<HWND> g_inputWindow{nullptr};
    const UINT kButtonEvent = WM_APP + 4;
    bool PostButton(unsigned token, int button, bool up)
    {
        return PostMessageW(g_inputWindow, kButtonEvent, token, (static_cast<LPARAM>(button) << 1) | (up ? 1 : 0)) != FALSE;
    }
    HICON g_trayIcon = NULL;
    bool g_trayIconVisible = false;
    bool g_trayEffective = false;
    bool g_trayWarning = false;
    UINT g_taskbarCreatedMessage = 0;
    bool g_trayMenuOpen = false;
    bool g_trayMenuPending = false;
    bool g_trayVersion4 = false;
    DWORD g_lastTrayMenuClosedTick = 0;

    bool AddTrayIcon(HWND hwnd);
    void ShowTrayMenu(HWND hwnd);

    const char kDefaultConfig[] =
        "# MouseLogi  ·  保存后自动生效。也可以通过托盘图标打开鼠标设置。\r\n"
        "XButton1 = Alt+Left\r\n"
        "XButton2 = Alt+Right\r\n";

    bool HasCommandLineArgument(const wchar_t* expected)
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv == NULL)
        {
            return false;
        }

        bool found = false;
        for (int i = 1; i < argc; ++i)
        {
            if (lstrcmpiW(argv[i], expected) == 0)
            {
                found = true;
                break;
            }
        }

        LocalFree(argv);
        return found;
    }

    bool SignalQuitEvent()
    {
        HANDLE quitEvent = OpenEventW(EVENT_MODIFY_STATE, FALSE, kQuitEventName);
        if (quitEvent == NULL)
        {
            return false;
        }

        BOOL signaled = SetEvent(quitEvent);
        CloseHandle(quitEvent);
        return signaled != FALSE;
    }

    std::wstring GetExeDirectory()
    {
        wchar_t path[MAX_PATH] = {};
        DWORD length = GetModuleFileNameW(NULL, path, MAX_PATH);
        if (length == 0 || length == MAX_PATH)
        {
            return L".";
        }

        std::wstring dir(path, length);
        size_t slash = dir.find_last_of(L"\\/");
        if (slash == std::wstring::npos)
        {
            return L".";
        }
        return dir.substr(0, slash);
    }

    void AppendLog(const std::string& message);

    // Ask the desktop Explorer instance to launch Notes at the user's normal
    // integrity level. Creating Shell.Application directly would inherit ours.
    HRESULT LaunchFromDesktop(const std::wstring& path)
    {
        ComPtr<IShellWindows> windows;
        HRESULT hr = CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&windows));
        if (FAILED(hr)) return hr;
        VARIANT empty{}, location{};
        location.vt = VT_I4;
        location.lVal = CSIDL_DESKTOP;
        long hwnd = 0;
        ComPtr<IDispatch> desktop;
        hr = windows->FindWindowSW(&location, &empty, SWC_DESKTOP, &hwnd, SWFO_NEEDDISPATCH, &desktop);
        if (FAILED(hr) || !desktop) return FAILED(hr) ? hr : E_NOINTERFACE;
        ComPtr<IServiceProvider> services;
        if (FAILED(hr = desktop.As(&services))) return hr;
        ComPtr<IShellBrowser> browser;
        hr = services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser));
        if (FAILED(hr)) return hr;
        ComPtr<IShellView> view;
        if (FAILED(hr = browser->QueryActiveShellView(&view))) return hr;
        ComPtr<IDispatch> background;
        hr = view->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(&background));
        if (FAILED(hr)) return hr;
        ComPtr<IShellFolderViewDual> folder;
        if (FAILED(hr = background.As(&folder))) return hr;
        ComPtr<IDispatch> application;
        if (FAILED(hr = folder->get_Application(&application))) return hr;
        ComPtr<IShellDispatch2> shell;
        if (FAILED(hr = application.As(&shell))) return hr;
        BSTR file = SysAllocString(path.c_str());
        if (!file) return E_OUTOFMEMORY;
        hr = shell->ShellExecute(file, empty, empty, empty, empty);
        SysFreeString(file);
        return hr;
    }

    DWORD LaunchNotes(const std::wstring& path)
    {
        DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) return GetLastError();
        if (attributes & FILE_ATTRIBUTE_DIRECTORY) return ERROR_DIRECTORY;

        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (SUCCEEDED(hr)) {
            hr = LaunchFromDesktop(path);
            CoUninitialize();
            if (hr == S_OK) return ERROR_SUCCESS;
        }
        AppendLog("Notes: Explorer launch failed, HRESULT=" + std::to_string(hr));
        // Fallback for shells without desktop automation. Never run the editor as admin.
        DWORD pid = 0;
        if (!GetWindowThreadProcessId(GetShellWindow(), &pid)) return ERROR_INVALID_WINDOW_HANDLE;
        HANDLE shell = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        HANDLE token = nullptr;
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        bool started = shell && OpenProcessToken(shell, TOKEN_QUERY | TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY, &token)
            && CreateProcessWithTokenW(token, 0, path.c_str(), nullptr, 0, nullptr, nullptr, &startup, &process);
        DWORD error = started ? ERROR_SUCCESS : GetLastError();
        if (token) CloseHandle(token);
        if (shell) CloseHandle(shell);
        if (started) {
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
        }
        return error;
    }

    void OpenNotes(bool toggle)
    {
        if (HWND notes = FindWindowW(L"MouseLogi.Notes", nullptr)) {
            if (PostMessageW(notes, WM_APP + 1, toggle, 0)) return;
        }
        auto path = GetExeDirectory() + L"\\MouseLogiNotes.exe";
        DWORD error = LaunchNotes(path);
        if (!error) return;
        AppendLog("Notes: launch failed, Win32=" + std::to_string(error));
        wchar_t reason[512]{};
        FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                       error, 0, reason, ARRAYSIZE(reason), nullptr);
        auto message = L"无法启动云写字板（错误 " + std::to_wstring(error) + L"）\n" + reason + L"\n" + path;
        MessageBoxW(g_trayWindow, message.c_str(), L"MouseLogi", MB_ICONERROR);
    }

    std::wstring GetExePath()
    {
        wchar_t path[MAX_PATH] = {};
        DWORD length = GetModuleFileNameW(NULL, path, MAX_PATH);
        if (length == 0 || length == MAX_PATH)
        {
            return L"";
        }

        return std::wstring(path, length);
    }

    void AppendLog(const std::string& message)
    {
        std::wstring logPath = GetExeDirectory() + L"\\MouseLogiNative.log";
        HANDLE file = CreateFileW(
            logPath.c_str(),
            FILE_APPEND_DATA,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            NULL,
            OPEN_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            NULL);
        if (file == INVALID_HANDLE_VALUE)
        {
            return;
        }

        SYSTEMTIME now = {};
        GetLocalTime(&now);

        char line[1200] = {};
        int length = _snprintf_s(
            line,
            sizeof(line),
            _TRUNCATE,
            "%04u-%02u-%02u %02u:%02u:%02u.%03u pid=%lu %s\r\n",
            static_cast<unsigned int>(now.wYear),
            static_cast<unsigned int>(now.wMonth),
            static_cast<unsigned int>(now.wDay),
            static_cast<unsigned int>(now.wHour),
            static_cast<unsigned int>(now.wMinute),
            static_cast<unsigned int>(now.wSecond),
            static_cast<unsigned int>(now.wMilliseconds),
            static_cast<unsigned long>(GetCurrentProcessId()),
            message.c_str());
        if (length < 0)
        {
            length = lstrlenA(line);
        }
        if (length > 0)
        {
            DWORD written = 0;
            WriteFile(file, line, static_cast<DWORD>(length), &written, NULL);
        }

        CloseHandle(file);
    }


#include "src/Devices.h"
#include "src/Input.h"
#include "src/InputThread.h"
    DeviceManager g_manager;
    DeviceSnapshot g_status;
    std::shared_ptr<const Config> g_config=std::make_shared<Config>();
    std::wstring g_configError;
    std::string g_app;
    HWINEVENTHOOK g_foreground=nullptr;
    void ReloadConfig(bool force);
    void OpenConfigFile();
    void RequestScan(bool battery,bool reconnect=false);
    void ApplyProfiles(bool scan);
    void UpdateApp();

#include "src/MediaButtons.h"
#include "src/Settings.h"
#include "src/Startup.h"
#include "src/Temperature.h"
#include "src/Tray.h"

    std::string ForegroundName()
    {
        DWORD pid=0;
        GetWindowThreadProcessId(GetForegroundWindow(),&pid);
        if (!pid) return "";
        HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
        if (!process) return "";
        wchar_t path[2048]{};
        DWORD length=ARRAYSIZE(path);
        BOOL ok=QueryFullProcessImageNameW(process,0,path,&length);
        CloseHandle(process);
        if (!ok) return "";
        std::wstring name(path,length);
        return config_file::Upper(Utf8(name.substr(name.find_last_of(L"\\/")+1)));
    }

    void CALLBACK ForegroundEvent(HWINEVENTHOOK,DWORD,HWND,LONG,LONG,DWORD,DWORD)
    {
        PostMessageW(g_trayWindow,kAppChange,0,0);
    }

    void RequestScan(bool battery,bool reconnect)
    {
        g_manager.Submit({g_config,g_app,g_paused,battery,reconnect});
    }

    void ApplyProfiles(bool scan)
    {
        auto standard=g_config->For(g_status.primary,g_app);
        standard.erase(standard.lower_bound(cidBase),standard.end());
        std::map<unsigned,Profile> devices;
        for (auto& d:g_status.devices)
            if (!d.active.empty()) devices.emplace(d.token,g_config->For(d.id,g_app));
        if (MediaEnabled()) AddMediaProfiles(devices);
        {
            // Build outside the lock and swap inside, so the hook never waits for parsing.
            std::lock_guard<std::recursive_mutex> lock(g_inputMutex);
            g_standard.swap(standard);
            g_devices.swap(devices);
            for (auto it=g_pending.begin();it!=g_pending.end();) {
                if (!Lookup(it->first)) it=g_pending.erase(it);
                else ++it;
            }
        }
        UpdateMedia();
        if (scan) RequestScan(false);
        UpdateTrayStatus();
    }

    void UpdateApp()
    {
        std::string next=g_config->hasApps ? ForegroundName() : "";
        if (next!=g_app) {
            g_app=next;
            ClearPresses();
            ApplyProfiles(g_config->hasCid);
        }
    }

    void ReloadConfig(bool force)
    {
        std::string bytes;
        auto state=config_file::Read(g_configPath,bytes);
        if (!force && state==config_file::Result::ok && bytes==g_config->bytes && g_configError.empty()) return;
        auto candidate=std::make_shared<Config>();
        if (state!=config_file::Result::ok)
            g_configError=L"配置读取失败，保留原设置";
        else if (ParseConfig(bytes,*candidate,g_configError)) {
            g_config=std::move(candidate);
            g_errorPosted=false;
            if (g_config->hasApps && !g_foreground)
                g_foreground=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,
                                             ForegroundEvent,0,0,WINEVENT_OUTOFCONTEXT);
            if (!g_config->hasApps && g_foreground) { UnhookWinEvent(g_foreground); g_foreground=nullptr; }
            g_app=g_config->hasApps ? ForegroundName() : "";
            ClearPresses();
            ApplyProfiles(false);
            RequestScan(false,force);
        }
        if (!g_configError.empty()) UpdateTrayStatus();
        RefreshEditor();
    }

    bool WaitForResetMutex(HANDLE mutex)
    {
        DWORD waitedMs = 0;
        while (waitedMs < kResetWaitMs)
        {
            DWORD remainingMs = kResetWaitMs - waitedMs;
            DWORD waitMs = remainingMs < kResetPollMs ? remainingMs : kResetPollMs;
            DWORD waitResult = WaitForSingleObject(mutex, waitMs);
            if (waitResult == WAIT_OBJECT_0 || waitResult == WAIT_ABANDONED)
            {
                return true;
            }

            if (waitResult != WAIT_TIMEOUT)
            {
                AppendLog("reset wait failed; error=" + std::to_string(GetLastError()));
                return false;
            }

            SignalQuitEvent();
            waitedMs += waitMs;
        }

        AppendLog("reset timed out waiting for previous instance");
        return false;
    }
}

int RunMouseLogiNative(HINSTANCE instance)
{
    SetProcessDPIAware();
    g_configPath=GetExeDirectory()+L"\\config.ini";
    if (HasCommandLineArgument(L"--check")) {
        Config cfg;
        std::string bytes;
        std::wstring error;
        if (config_file::Read(g_configPath,bytes)!=config_file::Result::ok) return 2;
        if (!ParseConfig(bytes,cfg,error)) { AppendLog(Utf8(error)); return 3; }
        return 0;
    }
    if (HasCommandLineArgument(L"--stop")) return StopRunning() ? 0 : 1;
    if (HasCommandLineArgument(L"--autostart-on")) return SetStartup(true) ? 0 : 1;
    if (HasCommandLineArgument(L"--autostart-off")) return SetStartup(false) ? 0 : 1;
    bool quitRequested = HasCommandLineArgument(L"--quit") || HasCommandLineArgument(L"quit");
    bool resetRequested = HasCommandLineArgument(L"--reset") || HasCommandLineArgument(L"reset");

    if (quitRequested)
    {
        bool signaled = SignalQuitEvent();
        AppendLog(std::string("quit requested; signaled=") + (signaled ? "true" : "false"));
        return 0;
    }

    if (resetRequested)
    {
        bool signaled = SignalQuitEvent();
        AppendLog(std::string("reset requested; initial signal=") + (signaled ? "true" : "false"));
    }

    HANDLE mutex = CreateMutexW(NULL, TRUE, kSingleInstanceMutexName);
    if (mutex == NULL)
    {
        AppendLog("CreateMutex failed; error=" + std::to_string(GetLastError()));
        return 1;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        if (!resetRequested)
        {
            if (!HasCommandLineArgument(L"--background")) {
                auto hwnd=FindWindowW(kTrayWindowClassName,L"MouseLogiNative");
                if (hwnd) PostMessageW(hwnd,WM_COMMAND,kSettings,0);
            }
            CloseHandle(mutex);
            return 0;
        }

        if (!WaitForResetMutex(mutex))
        {
            CloseHandle(mutex);
            return 1;
        }
    }


    HANDLE quitEvent=CreateEventW(nullptr,FALSE,FALSE,kQuitEventName);
    if (!quitEvent || !(g_trayWindow=CreateTrayWindow(instance)) || !g_manager.Start(g_trayWindow)) {
        AppendLog("could not initialize");
        return 1;
    }
    std::string bytes;
    if (config_file::Read(g_configPath,bytes)==config_file::Result::missing) config_file::Save(g_configPath,nullptr,kDefaultConfig);
    DEV_BROADCAST_DEVICEINTERFACE_W filter{};
    filter.dbcc_size=sizeof(filter);
    filter.dbcc_devicetype=DBT_DEVTYP_DEVICEINTERFACE;
    HidD_GetHidGuid(&filter.dbcc_classguid);
    auto notification=RegisterDeviceNotificationW(g_trayWindow,&filter,DEVICE_NOTIFY_WINDOW_HANDLE);
    auto watcher=FindFirstChangeNotificationW(GetExeDirectory().c_str(),FALSE,
                          FILE_NOTIFY_CHANGE_FILE_NAME|FILE_NOTIFY_CHANGE_LAST_WRITE|FILE_NOTIFY_CHANGE_SIZE);
    // The input window must exist before the first scan can start device readers.
    const bool hooked=StartInput(instance);
    ReloadConfig(true);
    bool running=hooked;
    if (!running) MessageBoxW(nullptr,L"无法启动鼠标按键，请关闭其他实例后重试。",L"MouseLogi",MB_ICONERROR);
    if (running && !HasCommandLineArgument(L"--background") && !resetRequested) OpenSettings();
    StartTemperatureMonitor();
    CleanUpdate();
    if (HasCommandLineArgument(L"--updated")) ShowBalloon(L"MouseLogi 已更新",L"当前版本 "+VersionText(CurrentVersion()));
    SetTimer(g_trayWindow,kUpdateTimer,kFirstUpdateCheckMs,nullptr);
    while (running) {
        HANDLE waits[]={quitEvent,watcher};
        DWORD count=watcher==INVALID_HANDLE_VALUE ? 1 : 2;
        DWORD result=MsgWaitForMultipleObjectsEx(count,waits,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if (result==WAIT_OBJECT_0 || result==WAIT_FAILED) break;
        if (count==2 && result==WAIT_OBJECT_0+1) {
            if (!FindNextChangeNotification(watcher)) {
                FindCloseChangeNotification(watcher);
                watcher=INVALID_HANDLE_VALUE;
            }
            SetTimer(g_trayWindow,kReload,300,nullptr);
        }
        MSG msg;
        for (int i=0;i<128 && PeekMessageW(&msg,nullptr,0,0,PM_REMOVE);++i) {
            if (msg.message==WM_QUIT) { running=false; break; }
            if (!g_settings || !IsDialogMessageW(g_settings,&msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
    }
    StopTemperatureMonitor();
    StopMedia();
    if (g_foreground) UnhookWinEvent(g_foreground);
    if (notification) UnregisterDeviceNotification(notification);
    if (watcher!=INVALID_HANDLE_VALUE) FindCloseChangeNotification(watcher);
    g_manager.Stop();
    StopInput();
    StopTray();
    CloseHandle(quitEvent);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return hooked ? 0 : 1;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    try
    {
        return RunMouseLogiNative(instance);
    }
    catch (const std::exception& ex)
    {
        AppendLog(std::string("fatal exception: ") + ex.what());
        return 1;
    }
    catch (...)
    {
        AppendLog("fatal unknown exception");
        return 1;
    }
}

#pragma once
    uint32_t Argb(BYTE alpha, BYTE red, BYTE green, BYTE blue)
    {
        return (static_cast<uint32_t>(alpha) << 24) |
            (static_cast<uint32_t>(red) << 16) |
            (static_cast<uint32_t>(green) << 8) |
            static_cast<uint32_t>(blue);
    }

    void SetIconPixel(uint32_t* pixels, int size, int x, int y, uint32_t color)
    {
        if (x < 0 || y < 0 || x >= size || y >= size)
        {
            return;
        }

        pixels[y * size + x] = color;
    }

    void DrawIconLine(uint32_t* pixels, int size, int x1, int y1, int x2, int y2, int thickness, uint32_t color)
    {
        int dx = abs(x2 - x1);
        int sx = x1 < x2 ? 1 : -1;
        int dy = -abs(y2 - y1);
        int sy = y1 < y2 ? 1 : -1;
        int error = dx + dy;
        int radius = thickness / 2;

        for (;;)
        {
            for (int y = y1 - radius; y <= y1 + radius; ++y)
            {
                for (int x = x1 - radius; x <= x1 + radius; ++x)
                {
                    SetIconPixel(pixels, size, x, y, color);
                }
            }

            if (x1 == x2 && y1 == y2)
            {
                break;
            }

            int twiceError = 2 * error;
            if (twiceError >= dy)
            {
                error += dy;
                x1 += sx;
            }
            if (twiceError <= dx)
            {
                error += dx;
                y1 += sy;
            }
        }
    }

    HICON CreateTrayStatusIcon(bool effective, bool warning)
    {
        const int size = 32;
        HICON fallbackIcon = CopyIcon(LoadIconW(NULL, IDI_APPLICATION));
        BITMAPV5HEADER header = {};
        header.bV5Size = sizeof(header);
        header.bV5Width = size;
        header.bV5Height = -size;
        header.bV5Planes = 1;
        header.bV5BitCount = 32;
        header.bV5Compression = BI_BITFIELDS;
        header.bV5RedMask = 0x00FF0000;
        header.bV5GreenMask = 0x0000FF00;
        header.bV5BlueMask = 0x000000FF;
        header.bV5AlphaMask = 0xFF000000;

        HDC dc = GetDC(NULL);
        void* bits = NULL;
        HBITMAP colorBitmap = CreateDIBSection(dc, reinterpret_cast<BITMAPINFO*>(&header), DIB_RGB_COLORS, &bits, NULL, 0);
        ReleaseDC(NULL, dc);
        if (colorBitmap == NULL || bits == NULL)
        {
            return fallbackIcon;
        }

        uint32_t* pixels = static_cast<uint32_t*>(bits);
        for (int i = 0; i < size * size; ++i)
        {
            pixels[i] = 0;
        }

        BYTE red = warning ? 220 : (effective ? 20 : 115);
        BYTE green = warning ? 145 : (effective ? 150 : 115);
        BYTE blue = warning ? 25 : (effective ? 80 : 115);
        uint32_t fill = Argb(255, red, green, blue);
        uint32_t edge = Argb(255, 255, 255, 255);
        uint32_t dark = Argb(255, 35, 35, 35);

        int center = size / 2;
        int radius = 14;
        for (int y = 0; y < size; ++y)
        {
            for (int x = 0; x < size; ++x)
            {
                int dx = x - center;
                int dy = y - center;
                int distance = dx * dx + dy * dy;
                if (distance <= radius * radius)
                {
                    SetIconPixel(pixels, size, x, y, fill);
                }
            }
        }

        if (effective && !warning)
        {
            DrawIconLine(pixels, size, 8, 17, 13, 22, 4, edge);
            DrawIconLine(pixels, size, 13, 22, 24, 10, 4, edge);
        }
        else
        {
            uint32_t mark = warning ? dark : edge;
            DrawIconLine(pixels, size, 16, 9, 16, 20, 4, mark);
            DrawIconLine(pixels, size, 16, 24, 16, 24, 4, mark);
        }

        std::vector<BYTE> maskBits(size * 4, 0);
        HBITMAP maskBitmap = CreateBitmap(size, size, 1, 1, maskBits.data());
        if (maskBitmap == NULL)
        {
            DeleteObject(colorBitmap);
            return fallbackIcon;
        }

        ICONINFO iconInfo = {};
        iconInfo.fIcon = TRUE;
        iconInfo.hbmColor = colorBitmap;
        iconInfo.hbmMask = maskBitmap;

        HICON icon = CreateIconIndirect(&iconInfo);
        DeleteObject(colorBitmap);
        DeleteObject(maskBitmap);
        if (icon != NULL && fallbackIcon != NULL)
        {
            DestroyIcon(fallbackIcon);
        }
        return icon != NULL ? icon : fallbackIcon;
    }


    const UINT kSettings=1111,kPause=1112,kStartup=1113,kBattery=1114;
    constexpr UINT_PTR kReload=23,kScan=24,kRetryTray=25;
    bool g_resume=false;
    const UINT kAppChange=WM_APP+6;
    std::wstring g_statusText;
    std::wstring BuildTrayStatusText()
    {
        if (!g_configError.empty()) return g_configError;
        if (g_paused) return L"已暂停";
        if (g_errorPosted) return L"部分按键发送失败，请检查目标程序权限";
        return g_statusText;
    }
    std::wstring FormatMemoryBytes(SIZE_T bytes)
    {
        double megabytes = static_cast<double>(bytes) / (1024.0 * 1024.0);
        wchar_t buffer[32] = {};
        if (megabytes < 100.0)
        {
            swprintf_s(buffer, L"%.1f MB", megabytes);
        }
        else
        {
            swprintf_s(buffer, L"%.0f MB", megabytes);
        }
        return buffer;
    }

    std::wstring GetCurrentMemoryText()
    {
        PROCESS_MEMORY_COUNTERS counters = {};
        counters.cb = sizeof(counters);
        if (!GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
        {
            return L"暂无数据";
        }

        return FormatMemoryBytes(counters.WorkingSetSize);
    }

    std::wstring BuildTrayMemoryText()
    {
        return L"内存  " + GetCurrentMemoryText();
    }


    std::wstring BuildTrayTooltip()
    {
        auto tip=L"MouseLogi  ·  "+BuildTrayStatusText();
        for (auto& d:g_status.devices) if (!d.battery.empty()) tip+=L"  ·  "+d.battery;
        std::lock_guard<std::mutex> lock(g_temperatureMutex);
        if (!g_temperatureShort.empty()) tip+=L"   "+g_temperatureShort;
        return tip;
    }
    void FillTrayData(NOTIFYICONDATAW* data, HWND hwnd)
    {
        ZeroMemory(data, sizeof(*data));
        data->cbSize = sizeof(*data);
        data->hWnd = hwnd;
        data->uID = kTrayIconId;
    }

    bool AddTrayIcon(HWND hwnd)
    {
        if (hwnd == NULL)
        {
            return false;
        }

        NOTIFYICONDATAW data = {};
        FillTrayData(&data, hwnd);
        data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
        data.uCallbackMessage = kTrayCallbackMessage;
        data.hIcon = g_trayIcon;

        std::wstring tooltip = BuildTrayTooltip();
        lstrcpynW(data.szTip, tooltip.c_str(), ARRAYSIZE(data.szTip));

        bool addingIcon = !g_trayIconVisible;
        BOOL ok = Shell_NotifyIconW(g_trayIconVisible ? NIM_MODIFY : NIM_ADD, &data);
        if (!ok && g_trayIconVisible)
        {
            ok = Shell_NotifyIconW(NIM_ADD, &data);
            addingIcon = true;
        }

        if (!ok)
        {
            AppendLog("Shell_NotifyIcon add failed");
            return false;
        }

        g_trayIconVisible = true;
        if (addingIcon)
        {
            data.uVersion = NOTIFYICON_VERSION_4;
            g_trayVersion4 = Shell_NotifyIconW(NIM_SETVERSION, &data) != FALSE;
        }
        return true;
    }

    void RemoveTrayIcon()
    {
        if (!g_trayIconVisible || g_trayWindow == NULL)
        {
            return;
        }

        NOTIFYICONDATAW data = {};
        FillTrayData(&data, g_trayWindow);
        Shell_NotifyIconW(NIM_DELETE, &data);
        g_trayIconVisible = false;
        g_trayVersion4 = false;
    }

    void ShowBalloon(const std::wstring& title, const std::wstring& text)
    {
        if (!g_trayIconVisible)
        {
            return;
        }

        NOTIFYICONDATAW data = {};
        FillTrayData(&data, g_trayWindow);
        data.uFlags = NIF_INFO;
        data.dwInfoFlags = NIIF_INFO;
        lstrcpynW(data.szInfoTitle, title.c_str(), ARRAYSIZE(data.szInfoTitle));
        lstrcpynW(data.szInfo, text.c_str(), ARRAYSIZE(data.szInfo));
        Shell_NotifyIconW(NIM_MODIFY, &data);
    }

#include "Update.h"

    void OpenConfigFile()
    {
        if (g_configPath.empty())
        {
            return;
        }

        HINSTANCE result = ShellExecuteW(NULL, L"open", g_configPath.c_str(), NULL, NULL, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(result) <= 32)
        {
            AppendLog("open config failed");
        }
    }


    void UpdateTrayStatus()
    {
        size_t active=0,requested=0;
        bool hasHidpp=false;
        for (auto& d:g_status.devices) {
            if (!d.hidpp) continue;
            hasHidpp=true;
            auto desired=Cids(g_config->For(d.id,g_app));
            requested+=desired.size();
            for (auto cid:desired) if (d.active.count(cid)) ++active;
        }
        if (!hasHidpp) requested=Cids(g_config->For("",g_app)).size();
        size_t media=0;
        for (const auto& entry:g_devices) {
            if (entry.first<mediaToken) continue;
            for (auto& button:entry.second) if (button.first>=mediaBase) ++media;
        }
        g_statusText=L"普通按键 "+std::to_wstring(g_standard.size())+L" 个";
        if (media) g_statusText+=L"   多媒体键 "+std::to_wstring(media)+L" 个";
        if (requested) g_statusText+=L"   特殊按键 "+std::to_wstring(active)+L"/"+std::to_wstring(requested);
        if (g_status.failed) g_statusText+=L"   正在重连";
        else if (active<requested) g_statusText+=L"   部分按键未启用";
        bool effective=!g_paused && (!g_standard.empty() || active || (media && g_mediaListening));
        bool warning=!g_configError.empty() || (!g_paused && (g_status.failed || active<requested || g_errorPosted || (media && !g_mediaListening)));
        if (!g_trayIcon || effective!=g_trayEffective || warning!=g_trayWarning) {
            auto previous=g_trayIcon;
            g_trayIcon=CreateTrayStatusIcon(effective,warning);
            if (previous) DestroyIcon(previous);
        }
        g_trayEffective=effective;
        g_trayWarning=warning;
        if (g_trayWindow && !AddTrayIcon(g_trayWindow)) SetTimer(g_trayWindow,kRetryTray,5000,nullptr);
    }
    void CopyMouseIdToClipboard()
    {
        if (g_status.primary.empty())
        {
            return;
        }

        std::wstring id(g_status.primary.begin(), g_status.primary.end());
        if (!OpenClipboard(g_trayWindow))
        {
            return;
        }

        EmptyClipboard();
        SIZE_T bytes = (id.size() + 1) * sizeof(wchar_t);
        HGLOBAL handle = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (handle != NULL)
        {
            void* buffer = GlobalLock(handle);
            if (buffer != NULL)
            {
                CopyMemory(buffer, id.c_str(), bytes);
                GlobalUnlock(handle);
                if (SetClipboardData(CF_UNICODETEXT, handle) == NULL)
                {
                    GlobalFree(handle);
                }
            }
            else
            {
                GlobalFree(handle);
            }
        }
        CloseClipboard();
    }

    void ShowTrayMenu(HWND hwnd)
    {
        POINT cursor = {};
        GetCursorPos(&cursor);
        RequestTemperatures();
        WaitForSingleObject(g_temperatureReady, 300);

        HMENU menu = CreatePopupMenu();
        if (menu == NULL)
        {
            return;
        }

        AppendMenuW(menu,MF_GRAYED,0,BuildTrayStatusText().c_str());
        for (auto& d:g_status.devices) {
            std::wstring text=DeviceName(d)+(d.battery.empty()?L"":L"   电量 "+d.battery);
            AppendMenuW(menu,MF_GRAYED,0,text.c_str());
        }
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING,kSettings,L"鼠标设置…");
        AppendMenuW(menu,MF_STRING,kOpenNotes,L"云写字板…");
        SetMenuDefaultItem(menu,kSettings,FALSE);
        AppendMenuW(menu,MF_STRING,kPause,g_paused?L"恢复快捷键":L"暂停快捷键");
        AppendMenuW(menu,MF_STRING | (StartsAtLogin()?MF_CHECKED:0),kStartup,L"开机自动启动");
        AppendMenuW(menu,g_paused?MF_GRAYED:MF_STRING,kBattery,L"查询鼠标电量");
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING,kTrayMenuOpenConfig,L"打开配置文件");
        AppendMenuW(menu,MF_STRING,kTrayMenuReset,L"重新载入设置");
        if (!g_status.primary.empty()) AppendMenuW(menu,MF_STRING,1005,(L"复制鼠标 ID  "+Wide(g_status.primary)).c_str());
        AppendMenuW(menu,MF_GRAYED,0,BuildTrayMemoryText().c_str());
        {
            std::lock_guard<std::mutex> lock(g_temperatureMutex);
            for (const auto& line:g_temperatureLines) AppendMenuW(menu,MF_GRAYED,0,line.c_str());
        }
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendUpdateMenu(menu);
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING,kTrayMenuExit,L"退出");

        SetWindowPos(hwnd, HWND_TOP, -32000, -32000, 1, 1, SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd);
        g_trayMenuOpen = true;
        UINT command = TrackPopupMenuEx(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD, cursor.x, cursor.y, hwnd, NULL);
        g_trayMenuOpen = false;
        g_lastTrayMenuClosedTick = GetTickCount();
        DestroyMenu(menu);
        ShowWindow(hwnd, SW_HIDE);
        PostMessageW(hwnd, WM_NULL, 0, 0);
        if (command != 0)
        {
            PostMessageW(hwnd, WM_COMMAND, command, 0);
        }
    }

    bool IsTrayMenuRequest(LPARAM lParam)
    {
        UINT event = LOWORD(lParam);
        if (event == WM_CONTEXTMENU)
        {
            return true;
        }

        return !g_trayVersion4 && event == WM_RBUTTONUP;
    }

    void RequestTrayMenu(HWND hwnd)
    {
        DWORD now = GetTickCount();
        if (g_trayMenuOpen || g_trayMenuPending)
        {
            return;
        }

        if (g_lastTrayMenuClosedTick != 0 && now - g_lastTrayMenuClosedTick < kTrayMenuDebounceMs)
        {
            return;
        }

        g_trayMenuPending = true;
        PostMessageW(hwnd, kTrayShowMenuMessage, 0, 0);
    }

    LRESULT CALLBACK TrayWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (g_taskbarCreatedMessage != 0 && message == g_taskbarCreatedMessage)
        {
            g_trayIconVisible = false;
            AddTrayIcon(hwnd);
            return 0;
        }

        switch (message)
        {
            case kTemperatureChanged: AddTrayIcon(hwnd); return 0;
            case kUpdateDone: FinishUpdateJob(); return 0;
            case kAppChange:
                UpdateApp();
                return 0;
            case kDevicesChanged:
            {
                auto next=g_manager.Snapshot();
                if (g_status.primary!=next.primary) ClearPresses();
                // Consumer tokens refer to positions in the current inventory.
                {
                    std::lock_guard<std::recursive_mutex> lock(g_inputMutex);
                    for (auto it=g_pending.begin();it!=g_pending.end();) {
                        if (it->first.first>=mediaToken) it=g_pending.erase(it);
                        else ++it;
                    }
                }
                g_consumers.clear();
                g_status=std::move(next);
                ShowDevices();
                ApplyProfiles(false);
                return 0;
            }
            case WM_INPUT:
                ProcessMedia(reinterpret_cast<HRAWINPUT>(lParam));
                return DefWindowProcW(hwnd,message,wParam,lParam);
            case WM_INPUT_DEVICE_CHANGE:
                g_consumers.erase(reinterpret_cast<HANDLE>(lParam));
                SetTimer(hwnd,kScan,350,nullptr);
                return 0;
            case kSendError:
                UpdateTrayStatus();
                return 0;
            case WM_DEVICECHANGE:
            case WM_POWERBROADCAST:
                if (message==WM_POWERBROADCAST && wParam==PBT_APMRESUMEAUTOMATIC) g_resume=true;
                if (wParam==DBT_DEVICEARRIVAL || wParam==DBT_DEVICEREMOVECOMPLETE ||
                     wParam==DBT_DEVNODES_CHANGED || wParam==PBT_APMRESUMEAUTOMATIC)
                    SetTimer(hwnd,kScan,350,nullptr);
                return TRUE;
            case WM_ENDSESSION:
                if (wParam) SignalQuitEvent();
                return 0;
            case WM_CLOSE:
                SignalQuitEvent();
                return 0;
            case kTrayCallbackMessage:
                if (LOWORD(lParam)==WM_MOUSEMOVE || LOWORD(lParam)==NIN_POPUPOPEN) RequestTemperatures();
                if (LOWORD(lParam)==WM_LBUTTONUP || LOWORD(lParam)==NIN_KEYSELECT) OpenSettings();
                else if (LOWORD(lParam)==NIN_BALLOONUSERCLICK) PromptUpdate();
                else if (IsTrayMenuRequest(lParam)) RequestTrayMenu(hwnd);
                return 0;
            case kTrayShowMenuMessage:
                g_trayMenuPending = false;
                ShowTrayMenu(hwnd);
                return 0;

            case WM_COMMAND:
                switch (LOWORD(wParam))
                {
                    case 1005: CopyMouseIdToClipboard(); return 0;
                    case kSettings: OpenSettings(); return 0;
                    case kOpenNotes:
                    case kToggleNotes:
                        OpenNotes(LOWORD(wParam)==kToggleNotes);
                        return 0;
                    case kBattery:
                        OpenSettings();
                        if (g_settings) SendMessageW(g_settings,WM_COMMAND,ID_DISCOVER,0);
                        return 0;
                    case kStartup: ToggleStartup(); return 0;
                    case kPause:
                        g_paused=!g_paused;
                        ClearPresses();
                        ApplyProfiles(true);
                        return 0;
                    case kTrayMenuOpenConfig:
                        OpenConfigFile();
                        return 0;
                    case kTrayMenuReset:
                        ReloadConfig(true);
                        return 0;
                    case kUpdate:
                        if (g_available.sha256.empty()) StartUpdateJob(false,true);
                        else PromptUpdate();
                        return 0;
                    case kAutoUpdate: SetAutoUpdate(!AutoUpdate()); return 0;
                    case kTrayMenuExit:
                        SignalQuitEvent();
                        return 0;
                    default:
                        break;
                }
                break;

            case WM_TIMER:
                if (wParam==kUpdateTimer) {
                    SetTimer(hwnd,kUpdateTimer,kUpdateIntervalMs,nullptr);
                    if (AutoUpdate()) StartUpdateJob(false,false);
                }
                if (wParam==kScan) { KillTimer(hwnd,kScan); RequestScan(false,g_resume); g_resume=false; }
                if (wParam==kReload) { KillTimer(hwnd,kReload); ReloadConfig(false); }
                if (wParam==kRetryTray && AddTrayIcon(hwnd)) KillTimer(hwnd,kRetryTray);
                return 0;
            default:
                break;
        }

        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    HWND CreateTrayWindow(HINSTANCE instance)
    {
        g_taskbarCreatedMessage = RegisterWindowMessageW(L"TaskbarCreated");

        WNDCLASSEXW windowClass = {};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.lpfnWndProc = TrayWindowProc;
        windowClass.hInstance = instance;
        windowClass.hIcon = LoadIconW(instance,MAKEINTRESOURCEW(ID_APPICON));
        windowClass.lpszClassName = kTrayWindowClassName;

        if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        {
            AppendLog("RegisterClassEx tray failed; error=" + std::to_string(GetLastError()));
            return NULL;
        }

        HWND hwnd = CreateWindowExW(
            WS_EX_TOOLWINDOW,
            kTrayWindowClassName,
            L"MouseLogiNative",
            WS_POPUP,
            -32000,
            -32000,
            1,
            1,
            NULL,
            NULL,
            instance,
            NULL);
        if (hwnd == NULL)
        {
            AppendLog("CreateWindowEx tray failed; error=" + std::to_string(GetLastError()));
        }

        return hwnd;
    }

    void StopTray()
    {
        if (g_trayWindow != NULL)
        {
            if (g_settings) DestroyWindow(g_settings);
        }

        RemoveTrayIcon();

        if (g_trayWindow != NULL)
        {
            DestroyWindow(g_trayWindow);
            g_trayWindow = NULL;
        }

        if (g_trayIcon != NULL)
        {
            DestroyIcon(g_trayIcon);
            g_trayIcon = NULL;
        }
    }

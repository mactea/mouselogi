#pragma once
    // The low-level mouse hook runs on the thread that installed it, and Windows holds
    // back mouse input until it returns. This thread therefore does nothing else: no
    // tray, dialog, file or COM work. It alone dispatches buttons and gesture timers.
    // The UI thread only swaps profiles and clears presses, under g_inputMutex.
    std::thread g_inputThread;

    LRESULT CALLBACK InputWindowProc(HWND hwnd,UINT message,WPARAM wParam,LPARAM lParam)
    {
        if (message==WM_TIMER && wParam==kClickTimer) {
            std::lock_guard<std::recursive_mutex> lock(g_inputMutex);
            ProcessTimers();
            return 0;
        }
        if (message==kButtonEvent) {
            const int button=static_cast<int>(lParam>>1);
            const bool up=(lParam&1)!=0;
            // Media keys were already offered to the settings dialog by MediaChange.
            if (!up && button<mediaBase && Learn(button)) return 0;
            POINT cursor{};
            GetCursorPos(&cursor);
            std::lock_guard<std::recursive_mutex> lock(g_inputMutex);
            HandleButton({static_cast<unsigned>(wParam),button},up,cursor);
            return 0;
        }
        if (message==WM_CLOSE) { DestroyWindow(hwnd); return 0; }
        if (message==WM_DESTROY) { PostQuitMessage(0); return 0; }
        return DefWindowProcW(hwnd,message,wParam,lParam);
    }

    void InputThreadProc(HINSTANCE instance,HANDLE ready)
    {
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_ABOVE_NORMAL);
        const wchar_t name[]=L"MouseLogiNative.Input";
        WNDCLASSW windowClass{};
        windowClass.lpfnWndProc=InputWindowProc;
        windowClass.hInstance=instance;
        windowClass.lpszClassName=name;
        RegisterClassW(&windowClass);
        HWND hwnd=CreateWindowExW(0,name,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,instance,nullptr);
        if (hwnd) g_hook=SetWindowsHookExW(WH_MOUSE_LL,MouseHookProc,instance,0);
        const bool ok=g_hook!=nullptr;
        if (ok) g_inputWindow=hwnd;
        SetEvent(ready);
        if (!ok) {
            if (hwnd) DestroyWindow(hwnd);
            return;
        }
        MSG message;
        while (GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        UnhookWindowsHookEx(g_hook);
        g_hook=nullptr;
    }

    void StopInput()
    {
        if (!g_inputThread.joinable()) return;
        if (HWND hwnd=g_inputWindow.exchange(nullptr)) PostMessageW(hwnd,WM_CLOSE,0,0);
        g_inputThread.join();
    }

    bool StartInput(HINSTANCE instance)
    {
        HANDLE ready=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if (!ready) return false;
        g_inputThread=std::thread(InputThreadProc,instance,ready);
        WaitForSingleObject(ready,INFINITE);
        CloseHandle(ready);
        if (g_inputWindow.load()) return true;
        g_inputThread.join();
        return false;
    }

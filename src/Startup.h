#pragma once
    // The program needs administrator rights, and Windows blocks such programs in the
    // Run key at logon. A scheduled task with highest privileges starts it silently.
    constexpr wchar_t kRunKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    constexpr wchar_t kStartupName[]=L"MouseLogiNative";

    struct ComScope {
        HRESULT result=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        ~ComScope() { if (SUCCEEDED(result)) CoUninitialize(); }
    };

    std::wstring XmlText(const std::wstring& text)
    {
        std::wstring out;
        for (wchar_t c:text) {
            if (c==L'&') out+=L"&amp;";
            else if (c==L'<') out+=L"&lt;";
            else if (c==L'>') out+=L"&gt;";
            else out+=c;
        }
        return out;
    }

    std::wstring CurrentUserSid()
    {
        HANDLE token=nullptr;
        if (!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token)) return L"";
        DWORD size=0;
        GetTokenInformation(token,TokenUser,nullptr,0,&size);
        std::vector<BYTE> data(size);
        std::wstring result;
        LPWSTR text=nullptr;
        if (size && GetTokenInformation(token,TokenUser,data.data(),size,&size) &&
            ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid,&text)) {
            result=text;
            LocalFree(text);
        }
        CloseHandle(token);
        return result;
    }

    std::wstring StartupCommand() { return L"<Command>"+XmlText(GetExePath())+L"</Command>"; }

    std::wstring StartupTaskXml(const std::wstring& user)
    {
        return L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">"
            L"<Triggers><LogonTrigger><Enabled>true</Enabled><UserId>"+user+L"</UserId></LogonTrigger></Triggers>"
            L"<Principals><Principal id=\"Author\"><UserId>"+user+L"</UserId>"
            L"<LogonType>InteractiveToken</LogonType><RunLevel>HighestAvailable</RunLevel></Principal></Principals>"
            L"<Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>"
            L"<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"
            L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
            L"<StartWhenAvailable>true</StartWhenAvailable>"
            L"<ExecutionTimeLimit>PT0S</ExecutionTimeLimit></Settings>"
            L"<Actions Context=\"Author\"><Exec>"+StartupCommand()+L"<Arguments>--background</Arguments></Exec></Actions></Task>";
    }

    HRESULT OpenTaskFolder(ComPtr<ITaskFolder>& folder)
    {
        ComPtr<ITaskService> service;
        HRESULT hr=CoCreateInstance(__uuidof(TaskScheduler),nullptr,CLSCTX_INPROC_SERVER,
                                    __uuidof(ITaskService),reinterpret_cast<void**>(service.GetAddressOf()));
        if (SUCCEEDED(hr)) hr=service->Connect(_variant_t(),_variant_t(),_variant_t(),_variant_t());
        if (SUCCEEDED(hr)) hr=service->GetFolder(_bstr_t(L"\\"),folder.GetAddressOf());
        return hr;
    }

    bool StartsAtLogin()
    {
        ComScope com;
        ComPtr<ITaskFolder> folder;
        ComPtr<IRegisteredTask> task;
        if (FAILED(OpenTaskFolder(folder)) || FAILED(folder->GetTask(_bstr_t(kStartupName),task.GetAddressOf()))) return false;
        VARIANT_BOOL enabled=VARIANT_FALSE;
        BSTR xml=nullptr;
        if (FAILED(task->get_Enabled(&enabled)) || !enabled || FAILED(task->get_Xml(&xml)) || !xml) return false;
        const bool mine=std::wstring(xml).find(StartupCommand())!=std::wstring::npos;
        SysFreeString(xml);
        return mine;
    }

    bool SetStartup(bool enable)
    {
        ComScope com;
        ComPtr<ITaskFolder> folder;
        HRESULT hr=OpenTaskFolder(folder);
        if (SUCCEEDED(hr) && enable) {
            ComPtr<IRegisteredTask> task;
            hr=folder->RegisterTask(_bstr_t(kStartupName),_bstr_t(StartupTaskXml(CurrentUserSid()).c_str()),
                TASK_CREATE_OR_UPDATE,_variant_t(),_variant_t(),TASK_LOGON_INTERACTIVE_TOKEN,_variant_t(),task.GetAddressOf());
        } else if (SUCCEEDED(hr)) {
            hr=folder->DeleteTask(_bstr_t(kStartupName),0);
            if (hr==HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) hr=S_OK;
        }
        if (FAILED(hr)) {
            AppendLog("startup task failed, HRESULT="+std::to_string(hr));
            return false;
        }
        // Left by earlier versions. It never worked with administrator rights.
        RegDeleteKeyValueW(HKEY_CURRENT_USER,kRunKey,kStartupName);
        return true;
    }

    void ToggleStartup()
    {
        if (!SetStartup(!StartsAtLogin()))
            MessageBoxW(g_settings,L"无法更改开机启动设置。",L"MouseLogi",MB_ICONWARNING);
    }

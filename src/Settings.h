#pragma once
    HFONT g_titleFont=nullptr;
    const wchar_t* const uiButtons[]={
        L"后侧键", L"前侧键", L"滚轮中键", L"向上滚动", L"向下滚动", L"向左滚动", L"向右滚动", L"前后侧键同时按",
        L"罗技后退键  CID0053", L"罗技前进键  CID0056", L"罗技手势键  CID00C3"
    };
    const char* const extraButtons[]={"CID0053","CID0056","CID00C3"};
    const wchar_t* const uiActions[]={L"单击",L"长按",L"双击",L"按住向左移动",L"按住向右移动",L"按住向上移动",L"按住向下移动"};
    const wchar_t* const uiKeys[]={
        L"后退    Alt+Left",L"前进    Alt+Right",L"复制    Ctrl+C",L"粘贴    Ctrl+V",L"关闭标签页    Ctrl+W",
        L"撤销    Ctrl+Z",L"截图    Win+Shift+S",L"显示桌面    Win+D",L"切换窗口    Alt+Tab",
        L"重新打开标签页    Ctrl+Shift+T",L"保存    Ctrl+S",L"全选    Ctrl+A",L"任务视图    Win+Tab",
        L"上一个标签页    Ctrl+Shift+Tab",L"下一个标签页    Ctrl+Tab",L"云写字板    ToggleNotes",L"恢复原按键    Off"
    };
    std::wstring Wide(const std::string& s)
    {
        int n=MultiByteToWideChar(CP_UTF8,0,s.c_str(),-1,nullptr,0);
        if (!n) return L"";
        std::wstring out(n,L'\0');
        MultiByteToWideChar(CP_UTF8,0,s.c_str(),-1,&out[0],n);
        out.pop_back();
        return out;
    }
    std::string Utf8(const std::wstring& s)
    {
        int n=WideCharToMultiByte(CP_UTF8,0,s.c_str(),-1,nullptr,0,nullptr,nullptr);
        if (!n) return "";
        std::string out(n,0);
        WideCharToMultiByte(CP_UTF8,0,s.c_str(),-1,&out[0],n,nullptr,nullptr);
        out.pop_back();
        return out;
    }

    std::wstring ButtonLabel(int id)
    {
        if (id>=0 && id<TriggerCount) return uiButtons[id];
        wchar_t name[16]{};
        if (id>=mediaBase) {
            swprintf_s(name,L"Media%04X",static_cast<unsigned>(id-mediaBase));
            return name;
        }
        swprintf_s(name,L"CID%04X",static_cast<unsigned>(id-cidBase));
        for (int i=0;i<3;++i) if (Wide(extraButtons[i])==name) return uiButtons[TriggerCount+i];
        return name;
    }

    std::wstring Field(HWND hwnd,int id);

    std::wstring DeviceName(const DeviceState& d)
    {
        return d.name.empty() ? (d.hidpp?L"罗技鼠标":L"标准鼠标") : d.name;
    }

    std::wstring ScopeName(const std::string& id)
    {
        for (auto& d:g_status.devices) if (d.id==id)
            return L"鼠标 "+Wide(id)+L"  ·  "+DeviceName(d);
        return L"鼠标 "+Wide(id);
    }

    void ShowDevices()
    {
        if (!g_settings) return;
        HWND list=GetDlgItem(g_settings,ID_MICE);
        auto selected=Field(g_settings,ID_MICE);
        SendMessageW(list,CB_RESETCONTENT,0,0);
        auto scope=Field(g_settings,ID_SCOPE);
        auto key=Field(g_settings,ID_BUTTON);
        HWND scopes=GetDlgItem(g_settings,ID_SCOPE);
        HWND buttons=GetDlgItem(g_settings,ID_BUTTON);
        while (SendMessageW(scopes,CB_GETCOUNT,0,0)>6) SendMessageW(scopes,CB_DELETESTRING,6,0);
        while (SendMessageW(buttons,CB_GETCOUNT,0,0)>TriggerCount)
            SendMessageW(buttons,CB_DELETESTRING,TriggerCount,0);
        int choice=0, i=0;
        bool logitech=false;
        for (auto& d:g_status.devices) {
            logitech|=d.hidpp;
            auto label=DeviceName(d)+L"   ·   "+(d.battery.empty()?L"未提供电量":L"电量 "+d.battery);
            if (d.hidpp) label+=L"   ·   HID++";
            if (selected==label) choice=i;
            SendMessageW(list,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
            if (!d.id.empty()) {
                auto item=ScopeName(d.id);
                SendMessageW(scopes,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(item.c_str()));
            }
            ++i;
        }
        if (logitech)
            for (size_t j=TriggerCount;j<ARRAYSIZE(uiButtons);++j)
                SendMessageW(buttons,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(uiButtons[j]));
        if (!i) SendMessageW(list,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"暂无设备信息，可点击刷新设备"));
        SendMessageW(list,CB_SETCURSEL,choice,0);
        SetWindowTextW(scopes,scope.c_str());
        SetWindowTextW(buttons,key.c_str());
        if (g_status.queried && g_configError.empty() && !g_learning)
            SetDlgItemTextW(g_settings,ID_STATUS,i?L"设备列表已刷新。点「识别按键」可以测试鼠标。":L"未发现设备，可尝试重新连接鼠标。");
    }

    void EndLearn(HWND hwnd,const wchar_t* status)
    {
        g_learning=false;
        KillTimer(hwnd,kLearnTimeout);
        SetDlgItemTextW(hwnd,ID_LEARN,L"识别按键");
        if (status) SetDlgItemTextW(hwnd,ID_STATUS,status);
        UpdateMedia();
    }

    void PickButton(HWND hwnd,int button,unsigned source)
    {
        EndLearn(hwnd,nullptr);
        auto name=ButtonLabel(button);
        SetDlgItemTextW(hwnd,ID_BUTTON,name.c_str());
        SendDlgItemMessageW(hwnd,ID_ACTION,CB_SETCURSEL,Tap,0);
        if (button>=mediaBase && source>=mediaToken && source-mediaToken<g_status.devices.size()) {
            auto scope=ScopeName(g_status.devices[source-mediaToken].id);
            SetDlgItemTextW(hwnd,ID_SCOPE,scope.c_str());
        }
        std::wstring status=L"已识别「"+name+L"」。请选择操作，再点「保存设置」。";
        if (button>=mediaBase) status=L"识别到多媒体键。保存后会额外执行快捷键，原功能可能仍会触发。";
        SetDlgItemTextW(hwnd,ID_STATUS,status.c_str());
    }

    void RefreshEditor()
    {
        if (!g_settings) return;
        HWND list=GetDlgItem(g_settings,ID_RULES);
        SendMessageW(list,LB_RESETCONTENT,0,0);
        for (auto& rule:g_config->rules) {
            std::wstring where=!rule.device.empty()?Wide(rule.device):!rule.app.empty()?Wide(rule.app):L"全部";
            std::wstring label=where+L"    "+ButtonLabel(rule.button)+L"  "+uiActions[rule.action]+L"   →   "+
                              (rule.shortcut.label.empty()?L"原按键":Wide(rule.shortcut.label));
            SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
        }
        SetDlgItemTextW(g_settings,ID_STATUS,g_configError.empty() ?
            L"点「识别按键」，再按侧键、中键或滚动滚轮。" : g_configError.c_str());
    }

    std::wstring Field(HWND hwnd,int id)
    {
        wchar_t buffer[300]{};
        GetDlgItemTextW(hwnd,id,buffer,ARRAYSIZE(buffer));
        return buffer;
    }

    bool ReadEditor(HWND hwnd,std::string& bytes)
    {
        auto scope=Field(hwnd,ID_SCOPE), button=Field(hwnd,ID_BUTTON), keys=Field(hwnd,ID_KEYS);
        std::string section="global";
        if (scope!=L"所有程序") {
            if (scope.find(L"鼠标 ")==0) {
                auto id=config_file::Upper(Utf8(scope.substr(3,scope.find(L' ',3)-3)));
                if (id.size()<6 || id.size()>12 || id.find_first_not_of("0123456789ABCDEF")!=id.npos) return false;
                section="mouse:"+id;
            }
            else {
                auto app=Trim(Utf8(scope));
                if (app.find_first_of("[]\\/:")!=app.npos || app.empty()) return false;
                if (app.size()<4 || config_file::Upper(app.substr(app.size()-4))!=".EXE") app+=".exe";
                section="app:"+app;
            }
        }
        std::string name=Trim(Utf8(button));
        for (size_t i=0;i<ARRAYSIZE(uiButtons);++i)
            if (button==uiButtons[i]) name=i<TriggerCount ? buttonNames[i] : extraButtons[i-TriggerCount];
        int action=static_cast<int>(SendDlgItemMessageW(hwnd,ID_ACTION,CB_GETCURSEL,0,0));
        if (action<0 || action>=ActionCount || name.find('.')!=name.npos) return false;
        if (action) name+="."+std::string(actionNames[action]);
        int id;
        Action kind;
        if (!ParseButton(name,id,kind)) return false;
        for (auto item:uiKeys) if (keys==item) keys=keys.substr(keys.rfind(L' ')+1);
        auto value=Trim(Utf8(keys));
        Shortcut test;
        if (NormalizeToken(value)!="OFF" && !TryParseShortcut(value,&test)) return false;
        bytes=EditRule(*g_config,section,name,value);
        return true;
    }

    bool SystemHighContrast()
    {
        HIGHCONTRASTW mode{};
        mode.cbSize=sizeof(mode);
        return SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(mode),&mode,0) && (mode.dwFlags&HCF_HIGHCONTRASTON);
    }

    INT_PTR CALLBACK SettingsProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
    {
        if (msg==WM_INITDIALOG) {
            g_settings=hwnd;
            LOGFONTW font{};
            auto base=reinterpret_cast<HFONT>(SendMessageW(hwnd,WM_GETFONT,0,0));
            if (base && GetObjectW(base,sizeof(font),&font)) {
                font.lfHeight=MulDiv(font.lfHeight,3,2);
                font.lfWeight=FW_BOLD;
                g_titleFont=CreateFontIndirectW(&font);
                if (g_titleFont) SendDlgItemMessageW(hwnd,ID_TITLE,WM_SETFONT,reinterpret_cast<WPARAM>(g_titleFont),TRUE);
            }
            SendMessageW(hwnd,WM_SETICON,ICON_SMALL,reinterpret_cast<LPARAM>(
                LoadIconW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(ID_APPICON))));
            auto add=[&](int id,const wchar_t* text){
                SendDlgItemMessageW(hwnd,id,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));
            };
            add(ID_SCOPE,L"所有程序");
            for (auto s:{L"chrome.exe",L"msedge.exe",L"Code.exe",L"EXCEL.EXE",L"WINWORD.EXE"}) add(ID_SCOPE,s);
            for (int i=0;i<TriggerCount;++i) add(ID_BUTTON,uiButtons[i]);
            for (auto label:uiActions) add(ID_ACTION,label);
            for (auto label:uiKeys) add(ID_KEYS,label);
            for (int id:{ID_SCOPE,ID_BUTTON,ID_ACTION,ID_KEYS}) {
                SendDlgItemMessageW(hwnd,id,CB_SETCURSEL,0,0);
                if (id!=ID_ACTION) SendDlgItemMessageW(hwnd,id,CB_LIMITTEXT,128,0);
            }
            RefreshEditor();
            ShowDevices();
            return TRUE;
        }
        if (msg==WM_CLOSE || (msg==WM_COMMAND && LOWORD(wp)==IDCANCEL)) {
            DestroyWindow(hwnd);
            return TRUE;
        }
        if (msg==kLearned) {
            PickButton(hwnd,static_cast<int>(wp),static_cast<unsigned>(lp));
            return TRUE;
        }
        if (msg==WM_TIMER && wp==kLearnTimeout) {
            EndLearn(hwnd,L"未收到可识别按键。请尝试侧键、中键或滚轮。");
            return TRUE;
        }
        if (msg==WM_ACTIVATE && LOWORD(wp)==WA_INACTIVE && g_learning)
            EndLearn(hwnd,L"已停止识别。");
        if (msg==WM_DESTROY) {
            if (g_learning) EndLearn(hwnd,nullptr);
            if (g_titleFont) DeleteObject(g_titleFont);
            g_titleFont=nullptr;
            g_settings=nullptr;
            return TRUE;
        }
        if ((msg==WM_CTLCOLORDLG || msg==WM_CTLCOLORSTATIC) && !SystemHighContrast()) {
            if (msg==WM_CTLCOLORSTATIC) {
                int id=GetDlgCtrlID(reinterpret_cast<HWND>(lp));
                auto dc=reinterpret_cast<HDC>(wp);
                SetBkMode(dc,TRANSPARENT);
                SetTextColor(dc,(id==ID_TITLE || id==ID_CAPTION) ? RGB(0,81,151) : RGB(42,57,72));
            }
            return reinterpret_cast<INT_PTR>(GetStockObject(WHITE_BRUSH));
        }
        if (msg!=WM_COMMAND) return FALSE;
        int cmd=LOWORD(wp);
        size_t index=static_cast<size_t>(SendDlgItemMessageW(hwnd,ID_RULES,LB_GETCURSEL,0,0));
        if (cmd==ID_RULES && HIWORD(wp)==LBN_SELCHANGE && index<g_config->rules.size()) {
            const auto& r=g_config->rules[index];
            auto scope=!r.device.empty()?ScopeName(r.device):!r.app.empty()?Wide(r.app):L"所有程序";
            SetDlgItemTextW(hwnd,ID_SCOPE,scope.c_str());
            SetDlgItemTextW(hwnd,ID_BUTTON,ButtonLabel(r.button).c_str());
            SendDlgItemMessageW(hwnd,ID_ACTION,CB_SETCURSEL,r.action,0);
            SetDlgItemTextW(hwnd,ID_KEYS,r.shortcut.label.empty()?L"Off":Wide(r.shortcut.label).c_str());
            return TRUE;
        }
        if (cmd==ID_LEARN) {
            if (g_learning) EndLearn(hwnd,L"已取消识别。");
            else {
                ClearPresses();
                g_learning=true;
                UpdateMedia();
                SetTimer(hwnd,kLearnTimeout,12000,nullptr);
                SetDlgItemTextW(hwnd,ID_LEARN,L"取消识别");
                SetDlgItemTextW(hwnd,ID_STATUS,L"请在 12 秒内按一下侧键、中键、滚轮或鼠标上的多媒体键。");
            }
            return TRUE;
        }
        if (cmd==ID_DISCOVER || cmd==IDOK || cmd==ID_RESTORE) EndLearn(hwnd,nullptr);
        if (cmd==ID_DISCOVER) {
            SetDlgItemTextW(hwnd,ID_STATUS,g_paused?L"请先在托盘恢复快捷键。":L"正在查找鼠标，请稍候…");
            if (!g_paused) RequestScan(true);
            return TRUE;
        }
        if (cmd!=IDOK && cmd!=ID_RESTORE) return FALSE;
        std::string bytes;
        if (cmd==ID_RESTORE) {
            if (index>=g_config->rules.size()) {
                SetDlgItemTextW(hwnd,ID_STATUS,L"请先在列表中选中要移除的设置。");
                return TRUE;
            }
            const auto& rule=g_config->rules[index];
            bytes=g_config->bytes;
            bytes.insert(rule.start,"# ");
        } else if (!ReadEditor(hwnd,bytes)) {
            SetDlgItemTextW(hwnd,ID_STATUS,L"请检查按键和快捷键。滚动或两个侧键同时按时，请选单击。");
            return TRUE;
        }
        Config test;
        std::wstring error;
        if (!ParseConfig(bytes,test,error) || !config_file::Save(g_configPath,&g_config->bytes,bytes)) {
            SetDlgItemTextW(hwnd,ID_STATUS,L"未保存。文件已被修改、只读或设置无效，请重新载入。");
        } else {
            ReloadConfig(false);
            SetDlgItemTextW(hwnd,ID_STATUS,g_configError.empty()?L"已保存。应用或设备专属设置仅在匹配时生效。":g_configError.c_str());
        }
        return TRUE;
    }

    void OpenSettings()
    {
        if (!g_settings)
            g_settings=CreateDialogParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(ID_SETTINGS),nullptr,SettingsProc,0);
        if (!g_settings) {OpenConfigFile(); return;}
        ShowWindow(g_settings,SW_RESTORE);
        SetForegroundWindow(g_settings);
    }

    constexpr wchar_t kRunKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    bool StartsAtLogin()
    {
        wchar_t value[1024]{};
        DWORD size=sizeof(value);
        return RegGetValueW(HKEY_CURRENT_USER,kRunKey,L"MouseLogiNative",RRF_RT_REG_SZ,nullptr,value,&size)==ERROR_SUCCESS
               && value==L"\""+GetExePath()+L"\" --background";
    }
    void ToggleStartup()
    {
        auto command=L"\""+GetExePath()+L"\" --background";
        LSTATUS result=StartsAtLogin() ? RegDeleteKeyValueW(HKEY_CURRENT_USER,kRunKey,L"MouseLogiNative")
            : RegSetKeyValueW(HKEY_CURRENT_USER,kRunKey,L"MouseLogiNative",REG_SZ,command.c_str(),
                              static_cast<DWORD>((command.size()+1)*sizeof(wchar_t)));
        if (result!=ERROR_SUCCESS) MessageBoxW(g_settings,L"无法更改开机启动设置。",L"MouseLogi",MB_ICONWARNING);
    }

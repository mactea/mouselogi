#pragma once
    // Online updates come from the GitHub releases of this project. The manifest and the
    // installer are fetched over HTTPS from a fixed address, never one the server supplies.
#ifndef MOUSELOGI_UPDATE_SITE
#define MOUSELOGI_UPDATE_SITE L"https://github.com/mactea/mouselogi/releases"
#endif
    constexpr UINT kUpdateDone=WM_APP+20;
    constexpr UINT kUpdate=1117, kAutoUpdate=1118;
    constexpr UINT_PTR kUpdateTimer=26;
    constexpr UINT kFirstUpdateCheckMs=60*1000, kUpdateIntervalMs=24*60*60*1000;
    constexpr ULONGLONG kUpdateSizeLimit=64ULL<<20;
    constexpr wchar_t kUserKey[]=L"Software\\MouseLogi";

    using Version=std::array<unsigned,3>;
    struct Release {
        Version version{};
        ULONGLONG size=0;
        std::string sha256;
    };

    bool ParseVersion(const std::string& text,Version& out)
    {
        Version result{};
        size_t part=0,digits=0;
        for (char c:text) {
            if (c=='.') {
                if (!digits || ++part==result.size()) return false;
                digits=0;
            } else if (c>='0' && c<='9' && ++digits<=5) {
                result[part]=result[part]*10+static_cast<unsigned>(c-'0');
            } else return false;
        }
        if (part+1!=result.size() || !digits) return false;
        out=result;
        return true;
    }

    std::wstring VersionText(const Version& v)
    {
        return std::to_wstring(v[0])+L"."+std::to_wstring(v[1])+L"."+std::to_wstring(v[2]);
    }

    Version CurrentVersion()
    {
        Version v{};
        ParseVersion(MOUSELOGI_VERSION,v);
        return v;
    }

    // Three lines after the header, written by packaging/windows/package.sh.
    bool ParseRelease(const std::string& text,Release& out)
    {
        std::map<std::string,std::string> fields;
        size_t start=0;
        for (int line=0;start<text.size();++line) {
            auto end=text.find('\n',start);
            if (end==text.npos) return false; // Truncated.
            auto row=text.substr(start,end-start);
            start=end+1;
            if (!line) {
                if (row!="MouseLogiUpdate/1") return false;
                continue;
            }
            auto equals=row.find('=');
            if (equals==row.npos) return false;
            fields[row.substr(0,equals)]=row.substr(equals+1);
        }
        Release result;
        result.sha256=fields["sha256"];
        const auto& size=fields["size"];
        if (!ParseVersion(fields["version"],result.version) ||
            result.sha256.size()!=64 || result.sha256.find_first_not_of("0123456789abcdef")!=std::string::npos ||
            size.empty() || size.size()>9 || size.find_first_not_of("0123456789")!=std::string::npos) return false;
        result.size=std::stoull(size);
        if (!result.size || result.size>kUpdateSizeLimit) return false;
        out=result;
        return true;
    }

    struct InternetCloser { void operator()(HINTERNET h) const { WinHttpCloseHandle(h); } };
    using InternetHandle=std::unique_ptr<void,InternetCloser>;

    // Returns an empty string on success. The sink returns false to stop.
    std::wstring Fetch(const std::wstring& url,const std::function<bool(const char*,DWORD)>& sink)
    {
        URL_COMPONENTS parts{};
        parts.dwStructSize=sizeof(parts);
        parts.dwHostNameLength=parts.dwUrlPathLength=static_cast<DWORD>(-1);
        if (!WinHttpCrackUrl(url.c_str(),0,0,&parts)) return L"更新地址无效";
        const std::wstring host(parts.lpszHostName,parts.dwHostNameLength);
        InternetHandle session(WinHttpOpen(L"MouseLogi",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,nullptr,nullptr,0));
        if (!session || !WinHttpSetTimeouts(session.get(),10000,10000,15000,30000)) return L"无法初始化网络";
        InternetHandle connection(WinHttpConnect(session.get(),host.c_str(),parts.nPort,0));
        // The default policy follows redirects, but never from HTTPS to HTTP.
        InternetHandle request(connection ? WinHttpOpenRequest(connection.get(),L"GET",parts.lpszUrlPath,nullptr,
            WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,
            WINHTTP_FLAG_REFRESH | (parts.nScheme==INTERNET_SCHEME_HTTPS?WINHTTP_FLAG_SECURE:0)) : nullptr);
        if (!request || !WinHttpSendRequest(request.get(),nullptr,0,nullptr,0,0,0) ||
            !WinHttpReceiveResponse(request.get(),nullptr))
            return L"无法连接更新服务器，请检查网络（错误 "+std::to_wstring(GetLastError())+L"）";
        DWORD code=0,size=sizeof(code);
        if (!WinHttpQueryHeaders(request.get(),WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&code,&size,nullptr))
            return L"无法读取服务器响应";
        if (code!=200) return L"更新服务器返回 HTTP "+std::to_wstring(code);
        std::vector<char> buffer(64*1024);
        for (;;) {
            DWORD n=0;
            if (!WinHttpReadData(request.get(),buffer.data(),static_cast<DWORD>(buffer.size()),&n)) return L"下载中断，请重试";
            if (!n) return L"";
            if (!sink(buffer.data(),n)) return L"下载内容与发布信息不符，或磁盘无法写入";
        }
    }

    std::string FileSha256(HANDLE file)
    {
        BCRYPT_ALG_HANDLE algorithm=nullptr;
        BCRYPT_HASH_HANDLE hash=nullptr;
        BYTE digest[32]{};
        bool ok=BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0
            && BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
        std::vector<BYTE> buffer(64*1024);
        DWORD n=1;
        while (ok && n) {
            ok=ReadFile(file,buffer.data(),static_cast<DWORD>(buffer.size()),&n,nullptr)
                && (!n || BCryptHashData(hash,buffer.data(),n,0)>=0);
        }
        ok=ok && BCryptFinishHash(hash,digest,sizeof(digest),0)>=0;
        if (hash) BCryptDestroyHash(hash);
        if (algorithm) BCryptCloseAlgorithmProvider(algorithm,0);
        std::string text;
        if (ok) for (BYTE b:digest) {
            text+="0123456789abcdef"[b>>4];
            text+="0123456789abcdef"[b&15];
        }
        return text;
    }

    // The returned handle denies writes, so the file cannot change before it is started.
    HANDLE OpenVerified(const std::wstring& path,const Release& release)
    {
        HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        LARGE_INTEGER size{};
        if (file!=INVALID_HANDLE_VALUE && GetFileSizeEx(file,&size) &&
            static_cast<ULONGLONG>(size.QuadPart)==release.size && FileSha256(file)==release.sha256) return file;
        if (file!=INVALID_HANDLE_VALUE) CloseHandle(file);
        return INVALID_HANDLE_VALUE;
    }

    // Next to the program, because %TEMP% is writable without administrator rights.
    std::wstring UpdateFolder() { return GetExeDirectory()+L"\\update"; }
    std::wstring UpdateFile() { return UpdateFolder()+L"\\setup.exe"; }
    void CleanUpdate()
    {
        DeleteFileW(UpdateFile().c_str());
        RemoveDirectoryW(UpdateFolder().c_str());
    }
    // Only the installer writes this file. A portable copy is updated by hand.
    bool IsInstalled() { return GetFileAttributesW((GetExeDirectory()+L"\\Uninstall.exe").c_str())!=INVALID_FILE_ATTRIBUTES; }

    std::wstring CheckRelease(Release& release)
    {
        std::string text;
        auto error=Fetch(MOUSELOGI_UPDATE_SITE L"/latest/download/update.txt",[&](const char* data,DWORD n) {
            text.append(data,n);
            return text.size()<=4096;
        });
        if (error.empty() && !ParseRelease(text,release)) error=L"更新信息格式不正确";
        return error;
    }

    std::wstring DownloadRelease(const Release& release,const std::wstring& path,std::atomic<unsigned>& percent)
    {
        HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr);
        if (file==INVALID_HANDLE_VALUE) return L"无法保存安装包";
        const auto version=VersionText(release.version);
        ULONGLONG total=0;
        auto error=Fetch(MOUSELOGI_UPDATE_SITE L"/download/v"+version+L"/MouseLogi-"+version+L"-setup.exe",
            [&](const char* data,DWORD n) {
                DWORD written=0;
                total+=n;
                percent=static_cast<unsigned>((std::min)(total,release.size)*100/release.size);
                return total<=release.size && WriteFile(file,data,n,&written,nullptr) && written==n;
            });
        CloseHandle(file);
        if (!error.empty()) return error;
        file=OpenVerified(path,release);
        if (file==INVALID_HANDLE_VALUE) return L"安装包校验失败，未安装";
        CloseHandle(file);
        return L"";
    }

    // The worker touches only its own job, so it may outlive the UI at exit.
    struct UpdateJob {
        bool download=false, manual=false;
        Release release;
        std::wstring error;
        std::atomic<unsigned> percent{0};
    };
    std::shared_ptr<UpdateJob> g_updateJob;
    Release g_available;       // Empty hash: no newer version is known.
    Version g_notified{};
    bool g_updatePrompt=false;

    bool AutoUpdate()
    {
        DWORD value=1,size=sizeof(value);
        RegGetValueW(HKEY_CURRENT_USER,kUserKey,L"AutoUpdate",RRF_RT_REG_DWORD,nullptr,&value,&size);
        return value!=0;
    }
    void SetAutoUpdate(bool enable)
    {
        DWORD value=enable;
        RegSetKeyValueW(HKEY_CURRENT_USER,kUserKey,L"AutoUpdate",REG_DWORD,&value,sizeof(value));
    }

    void StartUpdateJob(bool download,bool manual)
    {
        if (g_updateJob) return;
        auto job=std::make_shared<UpdateJob>();
        job->download=download;
        job->manual=manual;
        job->release=g_available;
        CleanUpdate();
        const auto path=UpdateFile();
        if (download) CreateDirectoryW(UpdateFolder().c_str(),nullptr);
        std::thread([job,path,target=g_trayWindow] {
            try {
                job->error=job->download ? DownloadRelease(job->release,path,job->percent) : CheckRelease(job->release);
            } catch (const std::exception&) {
                job->error=L"内存不足";
            }
            PostMessageW(target,kUpdateDone,0,0);
        }).detach();
        g_updateJob=job;
    }

    int UpdateMessage(const std::wstring& text,UINT flags)
    {
        g_updatePrompt=true;
        int result=MessageBoxW(nullptr,text.c_str(),L"MouseLogi 更新",flags|MB_SETFOREGROUND|MB_TOPMOST);
        g_updatePrompt=false;
        return result;
    }

    void PromptUpdate()
    {
        if (g_updatePrompt || g_updateJob || g_available.sha256.empty()) return;
        const auto text=L"发现新版本 "+VersionText(g_available.version)+L"，当前版本 "+VersionText(CurrentVersion())+L"。\n\n";
        if (!IsInstalled()) {
            if (UpdateMessage(text+L"便携版需要手动更新。现在打开下载页面吗？",MB_YESNO|MB_ICONINFORMATION)!=IDYES) return;
            ComScope com;
            HRESULT hr=LaunchFromDesktop(MOUSELOGI_UPDATE_SITE L"/latest"); // Not as administrator.
            if (FAILED(hr)) UpdateMessage(L"无法打开浏览器，请访问：\n" MOUSELOGI_UPDATE_SITE L"/latest",MB_ICONWARNING);
            return;
        }
        if (UpdateMessage(text+L"现在下载并安装吗？安装时会短暂退出，云写字板会自动保存并关闭。鼠标设置和笔记都会保留。",
                          MB_YESNO|MB_ICONINFORMATION)==IDYES) StartUpdateJob(true,true);
    }

    void InstallUpdate(const Release& release)
    {
        const auto path=UpdateFile();
        HANDLE file=OpenVerified(path,release);
        // NSIS takes everything after /D= as the folder, without quotes.
        auto command=L"\""+path+L"\" /S /UPDATE /D="+GetExeDirectory();
        STARTUPINFOW startup{};
        startup.cb=sizeof(startup);
        PROCESS_INFORMATION process{};
        // The installer asks this process to quit and starts the new version.
        const bool ok=file!=INVALID_HANDLE_VALUE &&
            CreateProcessW(path.c_str(),&command[0],nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process);
        const DWORD code=GetLastError();
        if (file!=INVALID_HANDLE_VALUE) CloseHandle(file);
        if (!ok) {
            UpdateMessage(L"无法启动安装程序（错误 "+std::to_wstring(code)+L"）。",MB_ICONWARNING);
            return;
        }
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }

    void FinishUpdateJob()
    {
        auto job=std::move(g_updateJob);
        g_updateJob.reset();
        if (!job) return;
        if (!job->error.empty()) {
            if (job->manual) UpdateMessage((job->download?L"更新失败：":L"检查更新失败：")+job->error+L"。",MB_ICONWARNING);
            return;
        }
        if (job->download) { InstallUpdate(job->release); return; }
        g_available=job->release.version>CurrentVersion() ? job->release : Release{};
        if (job->manual) {
            if (g_available.sha256.empty()) UpdateMessage(L"已是最新版本 "+VersionText(CurrentVersion())+L"。",MB_ICONINFORMATION);
            else PromptUpdate();
        } else if (!g_available.sha256.empty() && g_available.version!=g_notified) {
            g_notified=g_available.version;
            ShowBalloon(L"发现新版本 "+VersionText(g_available.version),L"点击这里，或从托盘菜单更新。");
        }
    }

    void AppendUpdateMenu(HMENU menu)
    {
        std::wstring text;
        if (g_updateJob) text=g_updateJob->download ? L"正在下载更新  "+std::to_wstring(g_updateJob->percent)+L"%" : L"正在检查更新…";
        else if (!g_available.sha256.empty()) text=L"更新到 "+VersionText(g_available.version)+L"…";
        else text=L"检查更新…   当前 "+VersionText(CurrentVersion());
        AppendMenuW(menu,g_updateJob?MF_GRAYED:MF_STRING,kUpdate,text.c_str());
        AppendMenuW(menu,MF_STRING | (AutoUpdate()?MF_CHECKED:0),kAutoUpdate,L"自动检查更新");
    }

    // Used by the installer: closes the tray program and Notes, then waits for both to
    // end so that their files can be replaced.
    bool StopRunning()
    {
        std::vector<HANDLE> running;
        for (auto name:{kTrayWindowClassName,L"MouseLogi.Notes"}) {
            DWORD pid=0;
            HWND hwnd=FindWindowW(name,nullptr);
            if (!hwnd || !GetWindowThreadProcessId(hwnd,&pid)) continue;
            if (HANDLE process=OpenProcess(SYNCHRONIZE,FALSE,pid)) running.push_back(process);
            PostMessageW(hwnd,WM_CLOSE,0,0); // The same as quitting. Notes saves first.
        }
        const bool ok=running.empty() ||
            WaitForMultipleObjects(static_cast<DWORD>(running.size()),running.data(),TRUE,30000)==WAIT_OBJECT_0;
        for (HANDLE process:running) CloseHandle(process);
        return ok;
    }

// Included in the editor namespace. Only snapshots cross the UI/worker boundary.
struct Transfer {
    std::atomic<bool> done{false};
    bool obsolete=false;
    bool regionalFallback=false;
    Book book;
    Cache cache;
    string baseline;
    wstring error;
};
std::shared_ptr<Transfer> transfer;
Settings settings;
Cache cache;
ULONGLONG nextSync=0,firstChange=0;
ULONGLONG retryAccelerationAt=0;
unsigned failures=0;

void SyncNow()
{
    nextSync=0;
    Schedule();
}

void LocalChange()
{
    if (!settings.enabled) { Status(L"已保存到本机"); return; }
    Status(L"已保存到本机 · 等待同步");
    ULONGLONG now=GetTickCount64();
    if (!firstChange) firstChange=now;
    nextSync=std::min(firstChange+3000,lastActivity+500);
    Schedule();
}

void StartSync()
{
    try {
        Settings saved;
        saved.LoadFrom(store.root+L"cos.dat");
        settings=saved;
        if (settings.enabled) Status(L"已保存到本机 · 等待同步");
    } catch (const wstring& error) {
        Status(L"仅本地 · "+error);
    }
}

void ApplyRemote(Book changes);

void TickSync()
{
    if (transfer && transfer->obsolete) {
        if (!transfer->done) return;
        transfer.reset();
    }
    if (!settings.enabled) return;
    auto now=GetTickCount64();
    if (transfer) {
        if (!transfer->done) return;
        auto result=std::move(transfer);
        cache=std::move(result->cache);
        if (result->regionalFallback) retryAccelerationAt=now+15*60*1000;
        try {
            if (!result->error.empty()) throw result->error;
            failures=0;
            if (dirty || result->baseline!=Manifest(store.book)) {
                if (!firstChange) nextSync=0;
                return;
            }
            if (Manifest(result->book)!=result->baseline) ApplyRemote(std::move(result->book));
            Status(now<retryAccelerationAt ? L"已同步 · COS 地域直连（桶未开启全球加速）" : L"已同步 · 腾讯云 COS");
        } catch (const wstring& error) {
            failures=std::min(6u,failures+1);
            nextSync=now+(1000ULL<<failures);
            Status(error+L" · 将自动重试");
        }
    }
    if (now<nextSync || (closeDeadline && !firstChange)) return;
    bool foreground=GetForegroundWindow()==window && !IsIconic(window);
    nextSync=now+(foreground?2000:now-lastActivity<300000?30000:300000);
    firstChange=0;
    auto job=std::make_shared<Transfer>();
    job->book=store.book;
    job->baseline=Manifest(store.book);
    job->cache=std::move(cache);
    auto config=settings;
    if (now<retryAccelerationAt) config.accelerate=false;
    std::thread([job,config,device=store.device,target=window] {
        try {
            auto& client=job->cache.Connection(config);
            Sync(client,job->cache,job->book,device);
            job->regionalFallback=config.accelerate && !client.Accelerated();
        } catch (const wstring& error) {
            job->cache.client.reset();
            job->error=error;
        }
        job->done=true;
        PostMessageW(target,kWorkerDone,0,0);
    }).detach();
    transfer=job;
}

Settings ReadSettings(HWND dlg)
{
    Settings config;
    auto field=[dlg](int id) { return config_file::Trim(Utf8(Text(GetDlgItem(dlg,id)))); };
    config.enabled=IsDlgButtonChecked(dlg,ID_ENABLED)==BST_CHECKED;
    config.accelerate=IsDlgButtonChecked(dlg,ID_ACCELERATE)==BST_CHECKED;
    config.bucket=field(ID_BUCKET);
    config.region=field(ID_REGION);
    config.access=field(ID_ACCESS);
    config.secret=field(ID_SECRET);
    return config;
}

INT_PTR CALLBACK SyncDialog(HWND dlg,UINT msg,WPARAM wp,LPARAM)
{
    static std::shared_ptr<Transfer> test;
    try {
        if (msg==WM_INITDIALOG) {
            CheckDlgButton(dlg,ID_ENABLED,settings.enabled?BST_CHECKED:BST_UNCHECKED);
            CheckDlgButton(dlg,ID_ACCELERATE,settings.accelerate?BST_CHECKED:BST_UNCHECKED);
            SetDlgItemTextW(dlg,ID_BUCKET,Wide(settings.bucket).c_str());
            SetDlgItemTextW(dlg,ID_REGION,Wide(settings.region).c_str());
            SetDlgItemTextW(dlg,ID_ACCESS,Wide(settings.access).c_str());
            SetDlgItemTextW(dlg,ID_SECRET,Wide(settings.secret).c_str());
            SendDlgItemMessageW(dlg,ID_BUCKET,EM_SETCUEBANNER,0,LPARAM(L"notes-1250000000"));
            SendDlgItemMessageW(dlg,ID_REGION,EM_SETCUEBANNER,0,LPARAM(L"ap-guangzhou"));
            return TRUE;
        }
        if (msg==WM_TIMER && test && test->done) {
            KillTimer(dlg,1);
            EnableWindow(GetDlgItem(dlg,ID_TEST),TRUE);
            auto connected=test->regionalFallback ? L"地域直连成功，桶未开启全球加速" : L"连接成功，已验证索引列举权限";
            SetDlgItemTextW(dlg,ID_FEEDBACK,test->error.empty()?connected:test->error.c_str());
            test.reset();
            return TRUE;
        }
        if (msg==WM_COMMAND && LOWORD(wp)==ID_TEST) {
            Settings config=ReadSettings(dlg);
            config.Validate();
            test=std::make_shared<Transfer>();
            std::thread([config,job=test] {
                try {
                    Cos client(config);
                    client.List();
                    job->regionalFallback=config.accelerate && !client.Accelerated();
                }
                catch (const wstring& error) { job->error=error; }
                job->done=true;
            }).detach();
            SetDlgItemTextW(dlg,ID_FEEDBACK,L"正在连接…");
            EnableWindow(GetDlgItem(dlg,ID_TEST),FALSE);
            SetTimer(dlg,1,100,nullptr);
            return TRUE;
        }
        if (msg==WM_COMMAND && LOWORD(wp)==IDOK) {
            auto config=ReadSettings(dlg);
            config.SaveTo(store.root+L"cos.dat");
            settings=config;
            retryAccelerationAt=0;
            cache={};
            failures=0;
            Status(config.enabled?L"等待同步":L"仅本地保存");
            SyncNow();
            EndDialog(dlg,IDOK);
            return TRUE;
        }
        if (msg==WM_COMMAND && LOWORD(wp)==IDCANCEL) EndDialog(dlg,IDCANCEL);
    } catch (const wstring& error) {
        SetDlgItemTextW(dlg,ID_FEEDBACK,error.c_str());
    }
    return FALSE;
}

void Configure()
{
    if (DialogBoxW(instance,MAKEINTRESOURCEW(ID_SYNC),window,SyncDialog)==IDOK) {
        // An already sent request may finish, but its result belongs to the old account.
        if (transfer) transfer->obsolete=true;
        firstChange=settings.enabled?GetTickCount64():0;
        Schedule();
    }
}

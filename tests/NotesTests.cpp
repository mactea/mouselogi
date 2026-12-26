#include "../MouseLogiNotes.cpp"
#include <cassert>
#include <cstdio>

using namespace notes;

struct FakeCos {
    std::map<string,string> objects;
    int reads=0,writes=0;
    bool interrupt=false;
    Tags List() const
    {
        Tags tags;
        for (auto& [key,bytes]:objects)
            if (key.find(indexes)==0) tags[key]=Sha1(bytes);
        return tags;
    }
    string Get(const string& key) { ++reads; return objects.at(key); }
    void Put(const string& key,const string& value)
    {
        if (interrupt && key.find(indexes)==0) throw wstring(L"网络中断");
        ++writes;
        objects[key]=value;
    }
};

static void TestCos()
{
    Settings config{true,false,"notes-123456","ap-guangzhou","test","test-secret"};
    config.Validate();
    auto signature=Authorization(config,"get","/","prefix=mouselogi%2Fnotes%2Fmanifests%2F","prefix",1700000000);
    // Cross-checked with Node crypto using fixed, fictitious credentials.
    assert(signature.find("q-signature=f9ad677b00e177d7f0b831a66be42c4877733fa2")!=string::npos);
    config.accelerate=true;
    assert(config.Host()=="notes-123456.cos.accelerate.myqcloud.com");
    const string disabled="<Error><Code>BucketAccelerateNotEnabled</Code></Error>";
    assert(AccelerationUnavailable(400,disabled));
    assert(!AccelerationUnavailable(403,disabled));
    assert(!AccelerationUnavailable(400,"<Error><Code>BadDigest</Code></Error>"));
    Tags tags;
    string key=indexes+NewId()+".tsv";
    assert(Page("<ListBucketResult><IsTruncated>false</IsTruncated><Contents><Key>"+key+
        "</Key><ETag>&quot;123&quot;</ETag></Contents></ListBucketResult>",tags).empty());
    assert(tags.count(key)==1);
    assert(Page("<IsTruncated>true</IsTruncated><NextMarker>"+key+"</NextMarker>",tags)==key);
    bool rejected=false;
    try { Parse("MouseLogi/1\n../bad\t..\t0\ttitle\n"); }
    catch (const wstring&) { rejected=true; }
    assert(rejected);
}

static void TestSync(bool leftWins)
{
    FakeCos cloud;
    Cache a,b;
    Book left,right;
    string one=NewId(),two=NewId(),id=NewId();
    Edit(left[id],one,"标题","内容\r\n🌏");
    cloud.interrupt=true;
    bool failed=false;
    try { Sync(cloud,a,left,one); }
    catch (const wstring&) { failed=true; }
    assert(failed && cloud.List().empty() && left[id].text=="内容\r\n🌏");
    cloud.interrupt=false;
    Sync(cloud,a,left,one);
    Sync(cloud,b,right,two);
    assert(right.at(id).text==left[id].text);
    Sync(cloud,b,right,two);
    cloud.reads=cloud.writes=0;
    Sync(cloud,b,right,two);
    assert(!cloud.reads && !cloud.writes);

    Edit(left[id],one,"标题","A");
    Edit(right[id],two,"标题","B");
    left[id].version=string(32,leftWins?'f':'1');
    right[id].version=string(32,leftWins?'1':'f');
    Sync(cloud,a,left,one);
    Sync(cloud,b,right,two);
    Sync(cloud,a,left,one);
    assert(left.size()==2 && Manifest(left)==Manifest(right));
    std::set<string> contents;
    for (auto& [key,n]:left) {
        assert(n.text==right.at(key).text);
        contents.insert(n.text);
    }
    assert(contents.count("A") && contents.count("B"));

    Edit(left[id],one,"","");
    Edit(right[id],two,"改名","离线修改");
    Sync(cloud,a,left,one);
    Sync(cloud,b,right,two);
    Sync(cloud,a,left,one);
    assert(left.size()==3 && left.at(id).title.empty() && Manifest(left)==Manifest(right));
    Book third;
    Cache c;
    Sync(cloud,c,third,NewId());
    assert(Manifest(third)==Manifest(left));
    bool preserved=false;
    for (auto& [key,n]:third) if (n.text=="离线修改") preserved=true;
    assert(preserved);
}

static void TestLocal()
{
    wchar_t temp[MAX_PATH]{};
    assert(GetTempPathW(MAX_PATH,temp));
    wstring dir=wstring(temp)+L"MouseLogiTest-"+Wide(NewId());
    store.Load(dir);
    string id=NewId();
    Book initial;
    Edit(initial[id],store.device,"计划","第一行\r\n第二行");
    store.Commit(initial);
    Store fresh;
    fresh.Load(dir);
    assert(fresh.device==store.device && fresh.book.at(id).text==initial.at(id).text);
    Settings sample{true,true,"test-123","ap-guangzhou","fake","fakeKey"};
    auto path=store.root+L"cos.dat";
    sample.SaveTo(path);
    Settings recovered;
    recovered.LoadFrom(path);
    assert(recovered.secret==sample.secret && recovered.enabled && recovered.accelerate);
    assert(Read(path).find("fakeKey")==string::npos);

    instance=GetModuleHandleW(nullptr);
    InitCommonControls();
    assert(LoadLibraryW(L"Msftedit.dll"));
    WNDCLASSW wc{};
    wc.hInstance=instance;
    wc.lpfnWndProc=Procedure;
    wc.lpszClassName=L"MouseLogi.Notes.Test";
    assert(RegisterClassW(&wc));
    assert(DeleteFileW(path.c_str()));
    assert(CreateWindowW(wc.lpszClassName,L"",WS_OVERLAPPEDWINDOW,0,0,640,450,
                         nullptr,nullptr,instance,nullptr));
    assert(!settings.enabled && active==id && Text(editor).find(L"第二行")!=wstring::npos);
    CHARFORMATW bodyFont{};
    bodyFont.cbSize=sizeof bodyFont;
    SendMessageW(editor,EM_GETCHARFORMAT,SCF_DEFAULT,LPARAM(&bodyFont));
    assert(wcscmp(bodyFont.szFaceName,L"Microsoft YaHei")==0 && bodyFont.yHeight==215);
    assert(!(bodyFont.dwEffects&(CFE_BOLD|CFE_ITALIC)));
    assert(!(GetWindowLongW(editor,GWL_EXSTYLE)&WS_EX_CLIENTEDGE));
    assert(bodyFont.dwEffects&CFE_AUTOCOLOR);
    assert(SendMessageW(editor,EM_SETBKGNDCOLOR,TRUE,0)==GetSysColor(COLOR_WINDOW));
    assert(!(GetWindowLongW(tabs,GWL_STYLE)&TCS_OWNERDRAWFIXED));
    auto edit=editor;
    SetWindowTextW(editor,L"后台保存中的版本");
    assert(dirty);
    SendMessageW(window,WM_TIMER,1,0);
    assert(!localSave);
    saveAt=0;
    SendMessageW(window,WM_TIMER,1,0);
    assert(localSave && dirty);
    SetWindowTextW(editor,L"更新后的正文");
    assert(FinishSave() && dirty && Text(editor)==L"更新后的正文");
    assert(store.book.at(id).text=="后台保存中的版本");
    assert(dirty && Save());
    auto pump=[](DWORD duration,bool untilSaved) {
        int timers=0;
        auto until=GetTickCount64()+duration;
        while (GetTickCount64()<until && !(untilSaved && !dirty && !localSave)) {
            MSG msg;
            while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
                if (msg.hwnd==window && msg.message==WM_TIMER) ++timers;
                DispatchMessageW(&msg);
            }
            Sleep(5);
        }
        return timers;
    };
    SetWindowTextW(editor,L"定时保存");
    pump(5000,true);
    assert(!dirty && !localSave && store.book.at(id).text=="定时保存");
    pump(300,false);
    assert(pump(600,false)==0); // Nothing to do, so no wakeups.
    SetWindowTextW(editor,L"更新后的正文");
    assert(Save());
    string other=NewId();
    auto next=store.book;
    Edit(next[other],store.device,"第二篇","new");
    store.Commit(next);
    Refresh(other);
    assert(editor!=edit && Text(editor)==L"new" && TabCtrl_GetItemCount(tabs)==2);
    Select(id);
    assert(editor==edit && Text(editor)==L"更新后的正文");
    DestroyWindow(window);

    Store reopened;
    reopened.Load(dir);
    assert(reopened.book.at(id).text=="更新后的正文" && reopened.book.at(other).text=="new");
    assert(reopened.history.size()==1 && reopened.history.front().title=="计划");
    assert(Read(reopened.Body(reopened.history.front().version))==initial[id].text);
    auto updated=reopened.book;
    string replaced=updated.at(id).version;
    Edit(updated[id],store.device,"计划","快速连续修改");
    reopened.Commit(updated);
    assert(GetFileAttributesW(reopened.Body(replaced).c_str())==INVALID_FILE_ATTRIBUTES);
    Edit(updated[id],store.device,"","");
    reopened.Commit(updated);
    assert(reopened.history.size()==2 && Read(reopened.Body(reopened.history.front().version))=="快速连续修改");
    DeleteFileW(reopened.Body(reopened.history.front().version).c_str());
    for (auto& [key,n]:reopened.book) DeleteFileW(reopened.Body(n.version).c_str());
    DeleteFileW(store.Body(initial[id].version).c_str());
    DeleteFileW((store.root+L"device").c_str());
    DeleteFileW((store.root+L"index").c_str());
    assert(RemoveDirectoryW(dir.c_str()));
}

int main()
{
    TestCos();
    TestSync(false);
    TestSync(true);
    TestLocal();
    puts("Notes tests passed.");
}

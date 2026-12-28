#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <vector>
#include <cassert>
#include <chrono>

static std::vector<INPUT> captured;
static UINT allow=999;
static UINT FakeSend(UINT count, INPUT* entries, int size)
{
    assert(size==sizeof(INPUT));
    UINT n=count<allow?count:allow;
    allow=999;
    captured.insert(captured.end(),entries,entries+n);
    return n;
}
#define SendInput FakeSend
#include "../MouseLogiNative.cpp"
#undef SendInput

static std::atomic<int> calls{0};
static bool Simulate(std::vector<HidDevice>* out)
{
    int i=++calls;
    if (i==1) return false;
    HidDevice device;
    device.deviceId=i==2?"111111111111":"222222222222";
    out->push_back(device);
    return true;
}
static bool WaitStatus(DeviceManager& manager, const std::string& id)
{
    auto until=GetTickCount64()+6300;
    while (GetTickCount64()<until) {
        auto status=manager.Snapshot();
        if (id.empty()?status.failed:status.primary==id) return true;
        // Simulated UI activity must not reset the worker's retry timer.
        PostMessageW(g_trayWindow,WM_NULL,0,0);
        MSG msg;
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {}
        Sleep(15);
    }
    return false;
}

// The caller never pumps messages here, so this also proves that a busy UI thread
// does not hold up button handling.
static bool WaitCaptured(size_t count)
{
    auto read=[] {
        std::lock_guard<std::recursive_mutex> lock(g_inputMutex);
        return captured.size();
    };
    auto until=GetTickCount64()+3000;
    while (read()<count && GetTickCount64()<until) Sleep(5);
    Sleep(50); // Let any unexpected extra input arrive.
    return read()==count;
}

int main()
{
    setvbuf(stdout,nullptr,_IONBF,0);
    assert(LaunchNotes(GetExeDirectory() + L"\\missing-notes-test.invalid") == ERROR_FILE_NOT_FOUND);
    assert(LaunchNotes(GetExeDirectory()) == ERROR_DIRECTORY);
    static_assert(sizeof(INPUT)==(sizeof(void*)==8?40:28));
    Config config;
    std::wstring error;
    const std::string profiles="\xEF\xBB\xBF# header\r\nXButton1=Alt+Left\r\n"
       "[mouse:111111111111]\nMButton=Ctrl+A\nCID0053=Ctrl+A\n"
       "[device:222222222222]\nMButton=Ctrl+B\nCID0053=Ctrl+B\n"
       "[app:chrome.exe]\nCID0053=Ctrl+T\nMButton=Off\n";
    assert(ParseConfig(profiles,config,error));
    assert(config.hasCid && config.hasApps && config.ids.size()==2);
    assert(config.For("","").size()==1);
    auto a=config.For("111111111111","");
    auto b=config.For("222222222222","");
    assert(a.at(TriggerMButton)[Tap].keys.front()=='A');
    assert(b.at(TriggerMButton)[Tap].keys.front()=='B');
    assert(a.at(cidBase+0x53)[Tap].keys.front()=='A');
    assert(b.at(cidBase+0x53)[Tap].keys.front()=='B');
    auto browser=config.For("222222222222","CHROME.EXE");
    assert(!browser.count(TriggerMButton));
    assert(browser.at(cidBase+0x53)[Tap].keys.front()=='T');
    assert(!ParseConfig("\n\nXButton1=Ctrl++",config,error));
    assert(error.find(L"3")!=error.npos && config.bytes==profiles);
    assert(!ParseConfig("[app:xxx]\nX1=Ctrl+W",config,error));
    assert(!ParseConfig("WheelDown.Hold=Ctrl+C",config,error));
    assert(!ParseConfig("CID0000=A",config,error));
    assert(ParseConfig(EditRule(config,"app:chrome.exe","MButton","Win+Shift+S"),config,error));
    assert(config.For("","CHROME.EXE").at(TriggerMButton)[Tap].inputs.size()==6);
    assert(ParseConfig(kDefaultConfig,config,error));
    auto shortcut=config.For("","").at(TriggerXButton1)[Tap];
    assert(shortcut.inputs.size()==4 && (shortcut.inputs[1].ki.dwFlags&KEYEVENTF_EXTENDEDKEY));
    assert(shortcut.inputs[3].ki.dwFlags&KEYEVENTF_KEYUP);
    allow=0;
    assert(!SendShortcut(shortcut) && captured.empty());
    allow=1;
    assert(SendShortcut(shortcut) && captured.size()==2 && captured.back().ki.dwFlags&KEYEVENTF_KEYUP);
    assert(captured[0].ki.wVk==captured[1].ki.wVk);
    int residual=0;
    for (int i=0;i<3;++i) assert(!WheelSteps(residual,30));
    assert(WheelSteps(residual,30)==1 && WheelSteps(residual,-240)==2);
    assert(Direction({0,0},{12,5})==Tap && Direction({0,0},{-60,10})==MoveLeft);
    assert(hid_io::Notification({17,255,4,0,0,83},6,255,4));
    assert(!hid_io::Notification({17,255,4,0,0,83},4,255,4));
    assert(!hid_io::Notification({17,255,1,10,18,52},6,255,4));
    assert(hid_io::Remaining(100,120)==0 && hid_io::Remaining(120,100)==20);
    puts("PASS profiles, app overrides, input layout, partial sends, wheel, HID reports");

    auto id=catalog::BluetoothId(catalog::Instance(L"\\\\?\\HID#BLE_Dev_VID&02a8a4_PID&2265_REV&0001_112233aabbcc&Col01#9&1#{abc}"));
    assert(id=="112233AABBCC");
    assert(catalog::BluetoothId(L"USB\\VID_046D&PID_C000").empty());
    assert(catalog::LocalId(L"mouse-a")!=catalog::LocalId(L"mouse-b"));
    catalog::Mouse mouse;
    mouse.name=L"S118 BT1"; mouse.id=id; mouse.path=L"standard";
    HidDevice extension;
    extension.deviceId="012345ABCDEF"; extension.hidpp=true; extension.path=L"extension";
    auto inventory=MergeMice({mouse},{extension});
    assert(inventory.size()==2 && !inventory.front().hidpp && inventory.back().hidpp);
    auto simulator=inventory.front();
    DeviceBus bus;
    DeviceSession generic(bus,simulator,{});
    assert(!generic.Open(true));
    mouse.id=extension.deviceId;
    auto merged=MergeMice({mouse},{extension});
    assert(merged.size()==1 && merged.front().path==extension.path && merged.front().hidpp);
    assert(ParseConfig("[mouse:112233AABBCC]\nMedia00CD=Ctrl+P\n",config,error));
    assert(config.hasMedia && !config.hasCid && Cids(config.For(id,"")).empty());
    assert(config.For("","").empty());
    assert(!ParseConfig("Media0000=A",config,error));
    assert(!ParseConfig("MediaFFFFF=B",config,error));
    DeviceState sample;
    sample.name=L"S118 BT1"; sample.id=id;
    g_status.devices={sample};
    assert(MediaSource(id)==mediaToken && MediaSource("unrelated")==0);
    ConsumerInput source;
    source.token=mediaToken;
    g_devices[source.token]=config.For(id,"");
    captured.clear();
    assert(StartInput(GetModuleHandleW(nullptr)) && g_inputWindow.load() && g_hook);
    MediaChange(source,3,{0xcd});
    MediaChange(source,3,{0xcd});
    MediaChange(source,3,{});
    assert(WaitCaptured(4) && captured[1].ki.wVk=='P');
    Config wheels;
    assert(ParseConfig("[mouse:112233AABBCC]\nMedia00E9=WheelRight\nMedia00EA=WheelLeft\nMedia00CD=WheelUp\nMedia00B5=WheelDown\n",wheels,error));
    g_devices[source.token]=wheels.For(id,"");
    captured.clear();
    for (USAGE key:std::initializer_list<USAGE>{0xe9,0xea,0xcd,0xb5}) {
        MediaChange(source,6,{key});
        MediaChange(source,6,{});
    }
    assert(WaitCaptured(4));
    for (int i=0;i<4;++i) {
        assert(captured[i].type==INPUT_MOUSE);
        assert(captured[i].mi.dwFlags==static_cast<DWORD>(i<2?MOUSEEVENTF_HWHEEL:MOUSEEVENTF_WHEEL));
        assert(static_cast<LONG>(captured[i].mi.mouseData)==(i%2?-WHEEL_DELTA:WHEEL_DELTA));
    }
    assert(!ParseConfig("Media00E9=Ctrl+WheelRight",wheels,error));
    Config gestures;
    assert(ParseConfig("CID0053=Ctrl+A\nCID0053.Hold=Ctrl+B\n",gestures,error));
    {
        std::lock_guard<std::recursive_mutex> lock(g_inputMutex);
        g_devices[7]=gestures.For("","");
        captured.clear();
    }
    // The hold fires from the input thread's own timer.
    assert(PostButton(7,cidBase+0x53,false) && WaitCaptured(4) && captured[1].ki.wVk=='B');
    assert(PostButton(7,cidBase+0x53,true) && WaitCaptured(4));
    StopInput();
    assert(!g_hook && !g_inputWindow.load() && g_pending.empty());
    g_devices.clear();
    Version version{};
    assert(ParseVersion("1.10.3",version) && version==(Version{1,10,3}) && version>(Version{1,9,99}));
    for (auto bad:{"","1","1.2","1.2.","1..2","1.2.3.4","1.2.x","v1.2.3","1.2.123456"}) assert(!ParseVersion(bad,version));
    assert(CurrentVersion()!=Version{});
    const std::string hash(64,'a'),head="MouseLogiUpdate/1\nversion=2.0.1\n";
    Release release;
    assert(ParseRelease(head+"size=1234\nsha256="+hash+"\n",release));
    assert(release.version==(Version{2,0,1}) && release.size==1234 && release.sha256==hash);
    assert(!ParseRelease(head+"size=1234\nsha256="+hash,release)); // Truncated.
    assert(!ParseRelease(head+"size=0\nsha256="+hash+"\n",release));
    assert(!ParseRelease(head+"size=999999999\nsha256="+hash+"\n",release));
    assert(!ParseRelease(head+"size=-1\nsha256="+hash+"\n",release));
    assert(!ParseRelease(head+"size=1\nsha256="+std::string(64,'g')+"\n",release));
    assert(!ParseRelease("<html>\n",release) && !ParseRelease("",release));
    puts("PASS update versions and release information");
    puts("PASS USB/Bluetooth IDs, generic HID isolation, HID++ merge, scoped consumer keys and deduplication");

    wchar_t dir[MAX_PATH]{}, file[MAX_PATH]{};
    assert(GetTempPathW(MAX_PATH,dir) && GetTempFileNameW(dir,L"mlg",0,file));
    g_configPath=file;
    auto existing=CreateFileW(file,GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);
    assert(existing!=INVALID_HANDLE_VALUE);
    assert(SetFilePointer(existing,1048577,nullptr,FILE_BEGIN)==1048577 && SetEndOfFile(existing));
    CloseHandle(existing);
    assert(!config_file::AppendTemplates(file,"111111111111",{"# CID0053 = Ctrl+A"}));
    WIN32_FILE_ATTRIBUTE_DATA attrs{};
    assert(GetFileAttributesExW(file,GetFileExInfoStandard,&attrs) && attrs.nFileSizeLow==1048577);
    assert(DeleteFileW(file));
    assert(config_file::Save(file,nullptr,"abc"));
    release={{1,0,0},3,"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"};
    HANDLE verified=OpenVerified(file,release);
    assert(verified!=INVALID_HANDLE_VALUE);
    assert(CreateFileW(file,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr)==INVALID_HANDLE_VALUE);
    CloseHandle(verified);
    release.sha256[0]='c';
    assert(OpenVerified(file,release)==INVALID_HANDLE_VALUE);
    release.sha256[0]='b';
    release.size=4;
    assert(OpenVerified(file,release)==INVALID_HANDLE_VALUE);
    assert(DeleteFileW(file));
    assert(config_file::Save(file,nullptr,profiles));
    assert(!config_file::Save(file,nullptr,""));
    assert(!config_file::Save(file,&config.bytes,"bad"));
    std::string data;
    assert(config_file::AppendTemplates(file,"111111111111",{"# CID0053 = Ctrl+Z","# CID0056 = Ctrl+C"}));
    assert(config_file::Read(file,data)==config_file::Result::ok);
    assert(data.find("Ctrl+Z")==data.npos && data.find("# CID0056 = Ctrl+C\n[device:")!=data.npos);
    assert(config_file::AppendTemplates(file,"111111111111",{"# CID0056 = Ctrl+C"}));
    std::string current;
    assert(config_file::Read(file,current)==config_file::Result::ok && data==current);
    assert(SetFileAttributesW(file,FILE_ATTRIBUTE_READONLY));
    assert(!config_file::Save(file,&current,"changed"));
    assert(SetFileAttributesW(file,FILE_ATTRIBUTE_NORMAL));
    assert(config_file::Save(file,&current,kDefaultConfig));
    puts("PASS read failure, read-only, concurrent edits, preserved contents and template deduplication");

    g_trayWindow=CreateTrayWindow(GetModuleHandleW(nullptr));
    assert(g_trayWindow);
    Config notesConfig;
    assert(ParseConfig("MButton.Double=ToggleNotes\n",notesConfig,error));
    auto notesAction=notesConfig.For("","").at(TriggerMButton)[DoubleTap];
    assert(notesAction.toggleNotes && SendShortcut(notesAction));
    MSG notesMessage{};
    assert(PeekMessageW(&notesMessage,g_trayWindow,WM_COMMAND,WM_COMMAND,PM_REMOVE));
    assert(notesMessage.wParam==kToggleNotes);
    g_errorPosted=false;
    ReloadConfig(true);
    assert(g_standard.size()==2);
    auto dialog=CreateDialogParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(ID_SETTINGS),nullptr,SettingsProc,0);
    assert(dialog && g_settings && SendDlgItemMessageW(dialog,ID_RULES,LB_GETCOUNT,0,0)==2);
    assert(Field(dialog,ID_SCOPE)==L"所有程序" && Field(dialog,ID_BUTTON)==uiButtons[0]);
    assert(Field(dialog,ID_MICE).find(L"S118 BT1")!=std::wstring::npos);
    assert(SendDlgItemMessageW(dialog,ID_BUTTON,CB_GETCOUNT,0,0)==TriggerCount);
    SendMessageW(dialog,WM_COMMAND,ID_LEARN,0);
    assert(g_learning && g_mediaListening);
    SendMessageW(dialog,kLearned,mediaBase+0xcd,mediaToken);
    assert(!g_learning && !g_mediaListening && Field(dialog,ID_BUTTON)==L"Media00CD");
    std::string edited;
    assert(ReadEditor(dialog,edited) && edited.find("[mouse:112233AABBCC]")!=edited.npos);
    SendMessageW(dialog,WM_COMMAND,ID_LEARN,0);
    SendMessageW(dialog,WM_TIMER,kLearnTimeout,0);
    assert(!g_learning && !g_mediaListening);
    SendDlgItemMessageW(dialog,ID_SCOPE,CB_SETCURSEL,0,0);
    SendMessageW(dialog,kLearned,TriggerXButton1,0);
    assert(Field(dialog,ID_BUTTON)==uiButtons[0]);
    assert(Field(dialog,ID_KEYS)==uiKeys[0] && Field(dialog,ID_ACTION)==uiActions[0]);
    SendDlgItemMessageW(dialog,ID_BUTTON,CB_SETCURSEL,2,0);
    SendDlgItemMessageW(dialog,ID_KEYS,CB_SETCURSEL,2,0);
    SendMessageW(dialog,WM_COMMAND,IDOK,0);
    assert(g_standard.at(TriggerMButton)[Tap].label=="Ctrl+C");
    SendDlgItemMessageW(dialog,ID_RULES,LB_SETCURSEL,2,0);
    SendMessageW(dialog,WM_COMMAND,ID_RESTORE,0);
    assert(!g_standard.count(TriggerMButton));
    assert(config_file::Save(file,&g_config->bytes,"XButton1=NotAKey"));
    ReloadConfig(false);
    assert(!g_configError.empty() && g_standard.size()==2);
    assert(DeleteFileW(file));
    assert(ParseConfig("X1=Ctrl+A\nX1.Double=Ctrl+B\nX1.Right=Ctrl+C\nX1.Hold=Ctrl+D",config,error));
    g_standard=config.For("","");
    captured.clear();
    for (int i=0;i<2;++i) {
        assert(HandleButton({0,0},false,{0,0}));
        assert(HandleButton({0,0},true,{0,0}));
    }
    assert(captured.size()==4 && captured[1].ki.wVk=='B');
    captured.clear();
    HandleButton({0,0},false,{0,0});
    HandleButton({0,0},true,{90,10});
    assert(captured.size()==4 && captured[1].ki.wVk=='C');
    POINT pt{};
    GetCursorPos(&pt);
    captured.clear();
    HandleButton({0,0},false,pt);
    g_pending.at({0,0}).start-=510;
    HandleButton({0,0},true,pt);
    assert(captured.size()==4 && captured[1].ki.wVk=='D');
    assert(ParseConfig("X1=A\nX2=B\nX1+X2=Win+D",config,error));
    g_standard=config.For("","");
    captured.clear();
    for (int i:{0,1}) assert(HandleButton({0,i},false,pt));
    for (int i:{1,0}) assert(HandleButton({0,i},true,pt));
    assert(captured.size()==4 && captured[1].ki.wVk=='D');
    g_paused=true;
    assert(!HandleButton({0,0},false,pt));
    g_paused=false;
    auto benchStart=std::chrono::steady_clock::now();
    g_standard.clear();
    g_standard[0][Tap]=shortcut;
    for (int i=0;i<100000;++i) {
        captured.clear();
        HandleButton({0,0},false,pt);
        HandleButton({0,0},true,pt);
    }
    auto elapsed=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-benchStart);
    printf("Mock dispatch per click %.3f us (excluding OS and hardware)\n",elapsed.count()/100000);
    puts("PASS native settings dialog, save, remove, invalid reload, double, hold, movement and pause");

    DeviceManager manager(Simulate);
    assert(manager.Start(g_trayWindow));
    assert(ParseConfig("[mouse:111111111111]\nMButton=Ctrl+A\n[mouse:222222222222]\nMButton=Ctrl+B\n",config,error));
    DevicePlan plan{std::make_shared<Config>(config),"",false,false};
    manager.Submit(plan);
    assert(WaitStatus(manager,""));
    assert(WaitStatus(manager,"111111111111"));
    manager.Submit(plan);
    assert(WaitStatus(manager,"222222222222"));
    manager.Stop();
    StopTray();
    puts("PASS offline boot, 5s retry under load, switch A to B and worker shutdown");
    return 0;
}

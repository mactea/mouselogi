#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <richedit.h>
#include <shlobj.h>
#include <thread>
#include <atomic>
#include <memory>
#include "src/NotesResource.h"
#include "src/Notes.h"
#include "src/NotesCos.h"

#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace notes {
HINSTANCE instance;
HWND window,tabs,status,editor,findWindow,addButton;
Store store;
string active;
std::vector<string> order;
std::map<string,HWND> editors;
bool dirty=false;
ULONGLONG saveAt=0,lastActivity=0,closeDeadline=0;
ULONGLONG firstEditAt=0,editRevision=0;
UINT findMessage;

int Scale(int dip)
{
    return MulDiv(dip,GetDpiForWindow(window),96);
}

wstring Text(HWND control)
{
    wstring value(GetWindowTextLengthW(control)+1,0);
    value.resize(GetWindowTextW(control,value.data(),int(value.size())));
    return value;
}

void Status(const wstring& text)
{
    SetWindowTextW(status,text.c_str());
}

// The timer runs once, at the next deadline. Workers post this message when done.
constexpr UINT kWorkerDone=WM_APP+2;
void Schedule();

#include "src/NotesSync.h"

void Layout()
{
    RECT r{};
    GetClientRect(window,&r);
    MoveWindow(tabs,Scale(8),Scale(5),r.right-Scale(103),Scale(28),TRUE);
    MoveWindow(addButton,r.right-Scale(90),Scale(5),Scale(82),Scale(25),TRUE);
    MoveWindow(status,Scale(14),r.bottom-Scale(24),r.right-Scale(28),Scale(21),TRUE);
    if (editor) {
        MoveWindow(editor,0,Scale(41),r.right,r.bottom-Scale(68),TRUE);
        SendMessageW(editor,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(Scale(14),Scale(14)));
    }
}

void Select(const string& id)
{
    if (editor) ShowWindow(editor,SW_HIDE);
    active=id;
    auto& handle=editors[id];
    if (!handle) {
        handle=CreateWindowExW(0,MSFTEDIT_CLASS,L"",
            WS_CHILD|WS_VSCROLL|ES_MULTILINE|ES_AUTOVSCROLL|ES_NOHIDESEL,
            0,0,0,0,window,nullptr,instance,nullptr);
        Require(handle!=nullptr,L"无法创建文本编辑器");
        SendMessageW(handle,EM_SETTEXTMODE,TM_PLAINTEXT|TM_MULTILEVELUNDO,0);
        SendMessageW(handle,EM_EXLIMITTEXT,0,config_file::limit);
        CHARFORMATW format{};
        format.cbSize=sizeof format;
        format.dwMask=CFM_FACE|CFM_SIZE|CFM_BOLD|CFM_ITALIC|CFM_COLOR;
        format.yHeight=215; // 10.75 pt, to bring RichEdit's rendered line height closer to the reference.
        format.dwEffects=CFE_AUTOCOLOR;
        wcscpy_s(format.szFaceName,L"Microsoft YaHei");
        SendMessageW(handle,EM_SETCHARFORMAT,SCF_DEFAULT,LPARAM(&format));
        SendMessageW(handle,EM_SETBKGNDCOLOR,TRUE,0);
        if (!id.empty()) {
            auto& note=store.book.at(id);
            Require(SetWindowTextW(handle,Wide(note.text).c_str())!=0,L"无法载入文本");
        }
        SendMessageW(handle,EM_SETEVENTMASK,0,ENM_CHANGE);
    }
    editor=handle;
    Layout();
    ShowWindow(editor,SW_SHOW);
    SetFocus(editor);
    auto pos=std::find(order.begin(),order.end(),id);
    TabCtrl_SetCurSel(tabs,int(pos-order.begin()));
    SetWindowTextW(window,(id.empty()?L"新笔记 · MouseLogi":Wide(store.book.at(id).title)+L" · MouseLogi").c_str());
}

void Refresh(const string& preferred)
{
    order.erase(std::remove_if(order.begin(),order.end(),[](const string& id) {
        auto it=store.book.find(id);
        return it==store.book.end() || it->second.title.empty();
    }),order.end());
    for (auto& [id,n]:store.book)
        if (!n.title.empty() && std::find(order.begin(),order.end(),id)==order.end()) order.push_back(id);
    if (order.empty()) order.push_back("");
    TabCtrl_DeleteAllItems(tabs);
    int i=0;
    for (auto& id:order) {
        auto title=id.empty()?wstring(L"新笔记"):Wide(store.book.at(id).title);
        TCITEMW item{};
        item.mask=TCIF_TEXT;
        item.pszText=title.data();
        TabCtrl_InsertItem(tabs,i++,&item);
    }
    Select(std::find(order.begin(),order.end(),preferred)==order.end()?order.front():preferred);
}

void ApplyRemote(Book changes)
{
    // Never overwrite a draft typed while the network worker was running.
    if (dirty) return;
    std::vector<string> changed;
    for (auto& [id,n]:store.book) {
        auto it=changes.find(id);
        if (it!=changes.end() && n.version!=it->second.version) changed.push_back(id);
    }
    store.Commit(std::move(changes));
    for (auto& id:changed) {
        if (!editors.count(id)) continue;
        if (editors[id]==editor) editor=nullptr;
        DestroyWindow(editors[id]);
        editors.erase(id);
    }
    Refresh(active);
}

struct LocalSave {
    Store snapshot;
    string id;
    ULONGLONG revision=0;
    wstring error;
    std::atomic<bool> done{false};
    std::thread worker;
};
std::unique_ptr<LocalSave> localSave;

// Call after any change to a deadline below or to the state it depends on.
void Schedule()
{
    constexpr ULONGLONG never=~0ULL;
    const auto now=GetTickCount64();
    ULONGLONG due=closeDeadline?closeDeadline:never;
    if (localSave) { if (localSave->done) due=now; }
    else if (dirty) due=std::min(due,saveAt);
    if (IsWindowEnabled(window)) {
        if (transfer) {
            if (transfer->done && (settings.enabled || transfer->obsolete)) due=now;
        } else if (settings.enabled && (!closeDeadline || firstChange)) due=std::min(due,nextSync);
    }
    if (due==never) { KillTimer(window,1); return; }
    // The floor keeps repeated work no more frequent than ten times a second.
    SetTimer(window,1,UINT(std::max(100ULL,due>now?due-now:0ULL)),nullptr);
}

bool SaveFailed(const wstring& error)
{
    Status(L"未保存 · "+error);
    saveAt=GetTickCount64()+2000;
    Schedule();
    return false;
}

bool QueueSave()
{
    if (!dirty || localSave) return true;
    try {
        auto body=Text(editor);
        auto job=std::make_unique<LocalSave>();
        job->id=active.empty()?NewId():active;
        job->revision=editRevision;
        job->worker=std::thread([task=job.get(),body=std::move(body)] {
            try {
                // The UI only reads the committed store while this draft is dirty.
                task->snapshot=store;
                Book next=task->snapshot.book;
                auto& note=next[task->id];
                Edit(note,task->snapshot.device,note.title.empty()?"新笔记":note.title,Utf8(body));
                task->snapshot.Commit(std::move(next));
            } catch (const wstring& error) {
                task->error=error;
            } catch (const std::exception&) {
                task->error=L"无法完成后台保存";
            }
            task->done=true;
            PostMessageW(window,kWorkerDone,0,0);
        });
        localSave=std::move(job);
        firstEditAt=0;
        return true;
    } catch (const wstring& error) {
        return SaveFailed(error);
    } catch (const std::exception&) {
        return SaveFailed(L"无法启动后台保存");
    }
}

bool FinishSave()
{
    auto job=std::move(localSave);
    job->worker.join();
    if (!job->error.empty()) return SaveFailed(job->error);
    store=std::move(job->snapshot);
    dirty=editRevision!=job->revision;
    if (active.empty()) {
        editors.erase("");
        editors[job->id]=editor;
        Refresh(job->id);
    }
    LocalChange();
    if (dirty) Status(L"正在编辑…");
    return true;
}

bool Save()
{
    // Commands that act on saved data must wait for the latest edit.
    while (dirty) {
        if (!QueueSave() || !FinishSave()) return false;
    }
    return true;
}

INT_PTR CALLBACK NameDialog(HWND dlg,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_INITDIALOG) {
        SetWindowLongPtrW(dlg,DWLP_USER,lp);
        SendDlgItemMessageW(dlg,ID_TITLE_EDIT,EM_SETLIMITTEXT,128,0);
        SetDlgItemTextW(dlg,ID_TITLE_EDIT,reinterpret_cast<wstring*>(lp)->c_str());
        return TRUE;
    }
    if (msg==WM_COMMAND && LOWORD(wp)==IDOK) {
        auto name=Text(GetDlgItem(dlg,ID_TITLE_EDIT));
        if (name.find_first_not_of(L" \t\r\n")==wstring::npos) return TRUE;
        *reinterpret_cast<wstring*>(GetWindowLongPtrW(dlg,DWLP_USER))=name;
        EndDialog(dlg,IDOK);
        return TRUE;
    }
    if (msg==WM_COMMAND && LOWORD(wp)==IDCANCEL) EndDialog(dlg,IDCANCEL);
    return FALSE;
}

void Document(int command)
{
    if (!Save()) return;
    if (command==NOTE_SAVE) { SyncNow(); return; }
    if (command==NOTE_SETTINGS) { Configure(); return; }
    bool create=command==NOTE_NEW || command==NOTE_HISTORY || command==NOTE_IMPORT || active.empty();
    string id=create?NewId():active;
    string title=create?"新笔记":store.book.at(id).title;
    string body=create?"":store.book.at(id).text;
    if (command==NOTE_HISTORY) {
        auto history=store.history;
        Require(!history.empty(),L"当前没有可恢复的本地历史");
        HMENU menu=CreatePopupMenu();
        UINT number=0;
        for (auto& item:history) {
            tm date{};
            localtime_s(&date,&item.saved);
            wchar_t stamp[40]{};
            wcsftime(stamp,40,L"%m-%d %H:%M:%S   ",&date);
            AppendMenuW(menu,MF_STRING,++number,(stamp+Wide(item.title)).c_str());
        }
        POINT pt{10,32};
        ClientToScreen(window,&pt);
        int pick=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,pt.x,pt.y,0,window,nullptr);
        DestroyMenu(menu);
        if (!pick) return;
        auto& snap=history.at(pick-1);
        title=snap.title;
        if (Wide(title).size()<=120) title+="（恢复）";
        body=Read(store.Body(snap.version));
        Wide(body);
    } else if (command==NOTE_IMPORT || command==NOTE_EXPORT) {
        wchar_t path[MAX_PATH]{};
        OPENFILENAMEW file{};
        file.lStructSize=sizeof file;
        file.hwndOwner=window;
        file.lpstrFilter=L"UTF-8 文本\0*.txt\0所有文件\0*.*\0";
        file.lpstrDefExt=L"txt";
        file.lpstrFile=path;
        file.nMaxFile=MAX_PATH;
        file.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_HIDEREADONLY;
        if (command==NOTE_EXPORT) {
            file.Flags|=OFN_OVERWRITEPROMPT;
            if (GetSaveFileNameW(&file)) Write(path,body);
            return;
        }
        file.Flags|=OFN_FILEMUSTEXIST;
        if (!GetOpenFileNameW(&file)) return;
        body=Read(path);
        if (body.compare(0,3,"\xef\xbb\xbf")==0) body.erase(0,3);
        Wide(body);
        title=Utf8(path+file.nFileOffset);
    } else if (command==NOTE_DELETE) {
        if (active.empty() || MessageBoxW(window,L"删除当前笔记？此操作将同步到其他设备。",
            L"云写字板",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES) return;
        title.clear();
        body.clear();
    } else {
        wstring name=Wide(title);
        if (DialogBoxParamW(instance,MAKEINTRESOURCEW(ID_NAME),window,NameDialog,LPARAM(&name))!=IDOK) return;
        title=config_file::Trim(Utf8(name));
        Require(!title.empty(),L"请输入笔记名称");
    }
    Book next=store.book;
    Edit(next[id],store.device,title,body);
    store.Commit(std::move(next));
    if (command==NOTE_DELETE && editors.count(id)) {
        DestroyWindow(editors[id]);
        editor=nullptr;
        editors.erase(id);
    }
    Refresh(id);
    LocalChange();
    SyncNow();
}

void FindReplaceText(FINDREPLACEW& query)
{
    if (query.Flags&FR_DIALOGTERM) { findWindow=nullptr; return; }
    if (!*query.lpstrFindWhat) return;
    FINDTEXTEXW search{};
    search.lpstrText=query.lpstrFindWhat;
    DWORD flags=FR_DOWN|(query.Flags&(FR_MATCHCASE|FR_WHOLEWORD));
    CHARRANGE selection{};
    SendMessageW(editor,EM_EXGETSEL,0,LPARAM(&selection));
    bool all=(query.Flags&FR_REPLACEALL)!=0;
    search.chrg={all?0:selection.cpMin,-1};
    if (query.Flags&FR_FINDNEXT) search.chrg.cpMin=selection.cpMax;
    bool wrapped=false;
    for (;;) {
        if (SendMessageW(editor,EM_FINDTEXTEXW,flags,LPARAM(&search))<0) {
            if (all || wrapped) break;
            search.chrg={0,-1};
            wrapped=true;
            continue;
        }
        SendMessageW(editor,EM_EXSETSEL,0,LPARAM(&search.chrgText));
        if (query.Flags&FR_FINDNEXT) break;
        SendMessageW(editor,EM_REPLACESEL,TRUE,LPARAM(query.lpstrReplaceWith));
        if (!all) break;
        SendMessageW(editor,EM_EXGETSEL,0,LPARAM(&selection));
        search.chrg.cpMin=selection.cpMax;
    }
    SendMessageW(editor,EM_SCROLLCARET,0,0);
}

void Command(int id)
{
    static FINDREPLACEW query{};
    static wchar_t term[256],replacement[256];
    switch (id) {
    case NOTE_UNDO: SendMessageW(editor,EM_UNDO,0,0); break;
    case NOTE_REDO: SendMessageW(editor,EM_REDO,0,0); break;
    case NOTE_CUT: SendMessageW(editor,WM_CUT,0,0); break;
    case NOTE_COPY: SendMessageW(editor,WM_COPY,0,0); break;
    case NOTE_PASTE: SendMessageW(editor,WM_PASTE,0,0); break;
    case NOTE_ALL: SendMessageW(editor,EM_SETSEL,0,-1); break;
    case NOTE_FIND:
        if (!findWindow) {
            query.lStructSize=sizeof query;
            query.hwndOwner=window;
            query.Flags=FR_DOWN|FR_HIDEUPDOWN;
            query.lpstrFindWhat=term;
            query.lpstrReplaceWith=replacement;
            query.wFindWhatLen=query.wReplaceWithLen=256;
            findWindow=ReplaceTextW(&query);
        }
        if (findWindow) SetForegroundWindow(findWindow);
        break;
    case NOTE_TOP: {
        bool top=(GetWindowLongW(window,GWL_EXSTYLE)&WS_EX_TOPMOST)==0;
        SetWindowPos(window,top?HWND_TOPMOST:HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE);
        CheckMenuItem(GetMenu(window),NOTE_TOP,top?MF_CHECKED:MF_UNCHECKED);
        break;
    }
    case NOTE_EXIT: PostMessageW(window,WM_CLOSE,0,0); break;
    default:
        if ((id>=NOTE_NEW && id<=NOTE_SAVE) || id==NOTE_SETTINGS || id==NOTE_HISTORY) Document(id);
    }
}

LRESULT CALLBACK Procedure(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    try {
        if (msg==findMessage && findMessage) { FindReplaceText(*reinterpret_cast<FINDREPLACEW*>(lp)); return 0; }
        switch (msg) {
        case WM_CREATE:
            window=hwnd;
            tabs=CreateWindowW(WC_TABCONTROLW,L"",WS_CHILD|WS_VISIBLE|TCS_FOCUSNEVER,
                0,0,0,0,hwnd,nullptr,instance,nullptr);
            addButton=CreateWindowW(L"BUTTON",L"＋ 新建",WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,
                0,0,0,0,hwnd,HMENU(NOTE_NEW),instance,nullptr);
            SendMessageW(addButton,WM_SETFONT,WPARAM(GetStockObject(DEFAULT_GUI_FONT)),TRUE);
            status=CreateWindowW(L"STATIC",L"仅本地保存",WS_CHILD|WS_VISIBLE|SS_ENDELLIPSIS,
                0,0,0,0,hwnd,nullptr,instance,nullptr);
            SendMessageW(tabs,WM_SETFONT,WPARAM(GetStockObject(DEFAULT_GUI_FONT)),TRUE);
            SendMessageW(status,WM_SETFONT,WPARAM(GetStockObject(DEFAULT_GUI_FONT)),TRUE);
            Refresh(Read(store.root+L"selected",true));
            StartSync();
            Schedule();
            return 0;
        case WM_ENABLE:
            // Sync pauses behind modal dialogs.
            if (wp) Schedule();
            break;
        case WM_POWERBROADCAST:
            if (wp==PBT_APMRESUMEAUTOMATIC) SyncNow();
            break;
        case WM_DPICHANGED: {
            auto& r=*reinterpret_cast<RECT*>(lp);
            SetWindowPos(hwnd,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOACTIVATE);
            Layout();
            return 0;
        }
        case WM_SIZE: if (tabs && wp!=SIZE_MINIMIZED) Layout(); return 0;
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize={MulDiv(420,GetDpiForWindow(hwnd),96),
                                                               MulDiv(270,GetDpiForWindow(hwnd),96)};
            return 0;
        case WM_SETFOCUS: if (editor) SetFocus(editor); return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp)!=WA_INACTIVE) { lastActivity=GetTickCount64(); SyncNow(); }
            else if (editor) QueueSave();
            return 0;
        case WM_NOTIFY:
            if (reinterpret_cast<NMHDR*>(lp)->hwndFrom==tabs) {
                if (reinterpret_cast<NMHDR*>(lp)->code==TCN_SELCHANGING) return !Save();
                if (reinterpret_cast<NMHDR*>(lp)->code==TCN_SELCHANGE) {
                    int i=TabCtrl_GetCurSel(tabs);
                    if (i>=0 && size_t(i)<order.size()) Select(order[i]);
                    SyncNow();
                }
            }
            return 0;
        case WM_COMMAND:
            if (lp && HWND(lp)==editor && HIWORD(wp)==EN_CHANGE) {
                lastActivity=GetTickCount64();
                if (!firstEditAt) firstEditAt=lastActivity;
                saveAt=std::min(lastActivity+350,firstEditAt+3000);
                ++editRevision;
                if (!dirty) Status(L"正在编辑…");
                dirty=true;
                Schedule();
            } else if (!lp || HWND(lp)==addButton) Command(LOWORD(wp));
            return 0;
        case WM_TIMER:
        case kWorkerDone:
            KillTimer(window,1);
            if (localSave && localSave->done) FinishSave();
            if (dirty && !localSave && GetTickCount64()>=saveAt) QueueSave();
            if (IsWindowEnabled(window)) TickSync();
            if (closeDeadline && ((!transfer && !firstChange) || GetTickCount64()>=closeDeadline))
                DestroyWindow(window);
            else Schedule();
            return 0;
        case WM_APP+1:
            closeDeadline=0;
            if (wp && IsWindowVisible(window) && !IsIconic(window)) {
                if (Save()) { SyncNow(); ShowWindow(window,SW_HIDE); }
            } else {
                ShowWindow(window,SW_RESTORE);
                SetForegroundWindow(window);
                SyncNow();
            }
            return 0;
        case WM_QUERYENDSESSION: return Save();
        case WM_CLOSE:
            if (Save()) {
                Write(store.root+L"selected",active);
                if (settings.enabled && (transfer || firstChange)) {
                    ShowWindow(window,SW_HIDE);
                    closeDeadline=GetTickCount64()+4000;
                    if (firstChange) SyncNow();
                    else Schedule();
                } else DestroyWindow(window);
            } else MessageBoxW(window,L"本地保存失败，请先复制未保存的内容。",L"云写字板",MB_ICONERROR);
            return 0;
        case WM_DESTROY:
            if (localSave) {
                localSave->worker.join();
                localSave.reset();
            }
            PostQuitMessage(0);
            return 0;
        }
    } catch (const wstring& error) {
        MessageBoxW(hwnd,error.c_str(),L"云写字板",MB_ICONERROR);
        if (msg==WM_CREATE) return -1;
        if (msg==WM_TIMER || msg==kWorkerDone) Schedule();
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

bool Key(const MSG& msg)
{
    if (msg.message!=WM_KEYDOWN) return false;
    if (msg.wParam==VK_F2) { Command(NOTE_RENAME); return true; }
    if (GetKeyState(VK_CONTROL)>=0 || GetKeyState(VK_MENU)<0) return false;
    bool shift=GetKeyState(VK_SHIFT)<0;
    switch (msg.wParam) {
    case 'N': Command(NOTE_NEW); break;
    case 'S': Command(shift?NOTE_EXPORT:NOTE_SAVE); break;
    case 'F': case 'H': Command(NOTE_FIND); break;
    case 'O': Command(NOTE_IMPORT); break;
    case 'A': Command(NOTE_ALL); break;
    case VK_TAB:
        if (Save() && !order.empty()) {
            size_t i=TabCtrl_GetCurSel(tabs);
            Select(order[(i+(shift?order.size()-1:1))%order.size()]);
            SyncNow();
        }
        break;
    default: return false;
    }
    return true;
}
}

int WINAPI wWinMain(HINSTANCE app,HINSTANCE,PWSTR,int show)
{
    using namespace notes;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const wchar_t* name=L"MouseLogi.Notes";
    HANDLE lock=CreateMutexW(nullptr,FALSE,L"Local\\MouseLogi.Notes");
    if (!lock || GetLastError()==ERROR_ALREADY_EXISTS) {
        if (HWND existing=FindWindowW(name,nullptr)) PostMessageW(existing,WM_APP+1,0,0);
        return 0;
    }
    try {
        instance=app;
        wchar_t path[MAX_PATH]{};
        Require(SUCCEEDED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA,nullptr,0,path)),L"无法定位本地应用目录");
        store.Load(wstring(path)+L"\\MouseLogiNotes");
        InitCommonControls();
        Require(LoadLibraryW(L"Msftedit.dll")!=nullptr,L"无法加载系统编辑器");
        findMessage=RegisterWindowMessageW(FINDMSGSTRINGW);
        WNDCLASSW wc{};
        wc.lpfnWndProc=Procedure;
        wc.hInstance=app;
        wc.hIcon=LoadIconW(app,MAKEINTRESOURCEW(1));
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        wc.hbrBackground=HBRUSH(COLOR_WINDOW+1);
        wc.lpszClassName=name;
        wc.lpszMenuName=MAKEINTRESOURCEW(ID_MENU);
        Require(RegisterClassW(&wc)!=0,L"窗口注册失败");
        if (!CreateWindowW(name,L"MouseLogi 云写字板",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
            CW_USEDEFAULT,CW_USEDEFAULT,MulDiv(810,GetDpiForSystem(),96),MulDiv(550,GetDpiForSystem(),96),
            nullptr,nullptr,app,nullptr)) return 1;
        ShowWindow(window,show);
        MSG msg{};
        while (GetMessageW(&msg,nullptr,0,0)>0) {
            if (findWindow && IsDialogMessageW(findWindow,&msg)) continue;
            if (IsWindowEnabled(window) && Key(msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    } catch (const wstring& error) {
        MessageBoxW(nullptr,error.c_str(),L"云写字板",MB_ICONERROR);
        return 1;
    }
    CloseHandle(lock);
    return 0;
}

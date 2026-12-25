#pragma once
#include "ConfigFile.h"
#include <objbase.h>
#include <charconv>
#include <ctime>
#include <map>
#include <utility>

namespace notes {
using std::string;
using std::wstring;
using Clock = std::map<string, unsigned long long>;

inline void Require(bool ok, const wchar_t* message = L"写字板数据格式错误")
{
    if (!ok) throw wstring(message);
}

inline string Utf8(const wstring& value)
{
    if (value.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,value.data(),int(value.size()),nullptr,0,nullptr,nullptr);
    Require(n>0,L"文本包含无效字符");
    string out(n,0);
    WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,value.data(),int(value.size()),out.data(),n,nullptr,nullptr);
    return out;
}

inline wstring Wide(const string& value)
{
    if (value.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),int(value.size()),nullptr,0);
    Require(n>0 && value.find('\0')==string::npos,L"需要有效的 UTF-8 文本");
    wstring out(n,0);
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),int(value.size()),out.data(),n);
    return out;
}

inline string Hex(const unsigned char* bytes, size_t count)
{
    const char* digits="0123456789abcdef";
    string out;
    for (size_t i=0;i<count;++i) {
        out+=digits[bytes[i]>>4];
        out+=digits[bytes[i]&15];
    }
    return out;
}

inline string NewId()
{
    GUID id{};
    Require(SUCCEEDED(CoCreateGuid(&id)),L"无法生成文件 ID");
    return Hex(reinterpret_cast<unsigned char*>(&id),sizeof id);
}

inline bool ValidId(const string& id)
{
    return id.size()==32 && id.find_first_not_of("0123456789abcdef")==string::npos;
}

inline std::vector<string> Split(const string& text,char delimiter)
{
    std::vector<string> fields;
    size_t start=0;
    for (;;) {
        auto end=text.find(delimiter,start);
        fields.push_back(text.substr(start,end-start));
        if (end==string::npos) return fields;
        start=end+1;
    }
}

struct Note {
    string version;
    Clock clock;
    string title; // An empty title is a deletion, retained for offline replicas.
    string text;
};
using Book=std::map<string,Note>;

inline bool ValidTitle(const string& title)
{
    return !config_file::Trim(title).empty() && title.find_first_of("\r\n\t")==string::npos && Wide(title).size()<=128;
}

inline void Edit(Note& note,const string& device,const string& title,const string& text)
{
    Require(title.empty() || ValidTitle(title),L"请输入 1 到 128 个字符的文件名");
    Require(text.size()<=config_file::limit,L"单篇笔记超过 1 MiB，请拆分后保存");
    note.version=NewId();
    ++note.clock[device];
    note.title=title;
    note.text=text;
}

// Only metadata goes into the device manifest. Bodies are immutable UTF-8 objects.
inline string Manifest(const Book& book)
{
    string out="MouseLogi/1\n";
    for (auto& [id,n]:book) {
        out+=id+"\t"+n.version+"\t";
        for (auto& [device,count]:n.clock) out+=device+":"+std::to_string(count)+",";
        out+="\t"+n.title+"\n";
    }
    Require(out.size()<=config_file::limit,L"同步索引过大");
    return out;
}

inline Book Parse(const string& bytes)
{
    auto lines=Split(bytes,'\n');
    Require(lines.size()>=2 && lines.front()=="MouseLogi/1" && lines.back().empty());
    Book book;
    for (size_t i=1;i+1<lines.size();++i) {
        auto f=Split(lines[i],'\t');
        Require(f.size()==4 && ValidId(f[0]) && ValidId(f[1]) && !book.count(f[0]));
        Require(f[3].empty() || ValidTitle(f[3]));
        Note& n=book[f[0]];
        n.version=f[1];
        n.title=f[3];
        auto entries=Split(f[2],',');
        Require(entries.size()>1 && entries.back().empty());
        entries.pop_back();
        for (auto& entry:entries) {
            auto device=entry.substr(0,32);
            Require(ValidId(device) && entry.size()>33 && entry[32]==':' && !n.clock.count(device));
            auto& count=n.clock[device];
            auto end=entry.data()+entry.size();
            auto result=std::from_chars(entry.data()+33,end,count);
            Require(result.ec==std::errc{} && result.ptr==end && count>0 && count<ULLONG_MAX);
        }
    }
    return book;
}

inline bool Covers(const Clock& a,const Clock& b)
{
    for (auto& [id,count]:b) {
        auto it=a.find(id);
        if (it==a.end() || it->second<count) return false;
    }
    return true;
}

// Merge versions by causality, never by wall clock. Simultaneous edits produce
// the same conflict ID on both machines, even if they sync in opposite order.
inline void Merge(Book& book,const Book& remote)
{
    for (auto& [id,incoming]:remote) {
        auto& current=book[id];
        if (Covers(current.clock,incoming.clock)) continue;
        if (Covers(incoming.clock,current.clock)) {
            current=incoming;
            continue;
        }
        const bool takeIncoming=incoming.title.empty()!=current.title.empty()
            ? incoming.title.empty() : incoming.version>current.version;
        Note other=incoming;
        if (takeIncoming) std::swap(current,other);
        for (auto& [device,count]:other.clock)
            current.clock[device]=(std::max)(current.clock[device],count);
        if (!other.title.empty() && !book.count(other.version) && !remote.count(other.version)) {
            const string suffix="（冲突副本）";
            if (Wide(other.title+suffix).size()<=128) other.title+=suffix;
            else other.title="冲突副本 "+other.version.substr(0,8);
            book.emplace(other.version,other);
        }
    }
}

inline string Read(const wstring& path,bool optional=false)
{
    string bytes;
    auto status=config_file::Read(path,bytes);
    if (optional && status==config_file::Result::missing) return {};
    Require(status==config_file::Result::ok,L"文件读取失败或超过 1 MiB");
    return bytes;
}

inline void Write(const wstring& path,const string& bytes)
{
    string old;
    auto result=config_file::Read(path,old);
    Require(result!=config_file::Result::failed,L"无法读取原文件");
    if (result==config_file::Result::ok && bytes==old) return;
    Require(config_file::Save(path,result==config_file::Result::ok ? &old : nullptr,bytes),
            L"保存失败，请检查磁盘空间和文件权限");
}

struct Snapshot {
    string id,version,title;
    time_t saved;
};

struct Store {
    wstring root;
    string device;
    Book book;
    std::vector<Snapshot> history;

    wstring Body(const string& version) const { return root+Wide(version)+L".txt"; }

    void Load(const wstring& path)
    {
        root=path+L"\\";
        Require(CreateDirectoryW(path.c_str(),nullptr) || GetLastError()==ERROR_ALREADY_EXISTS,L"无法创建笔记目录");
        device=Read(root+L"device",true);
        if (device.empty()) {
            device=NewId();
            Write(root+L"device",device);
        }
        Require(ValidId(device));
        string bytes;
        auto result=config_file::Read(root+L"index",bytes);
        if (result==config_file::Result::missing) return;
        Require(result==config_file::Result::ok,L"无法打开笔记索引");
        auto start=bytes.find("\nHistory/1\n");
        book=Parse(bytes.substr(0,start==string::npos?start:start+1));
        if (start!=string::npos) {
            for (auto& row:Split(bytes.substr(start+11),'\n')) {
                if (row.empty()) continue;
                auto f=Split(row,'\t');
                Require(f.size()==4 && ValidId(f[0]) && ValidId(f[1]) && ValidTitle(f[3]));
                time_t saved{};
                auto end=f[2].data()+f[2].size();
                auto parsed=std::from_chars(f[2].data(),end,saved);
                Require(parsed.ec==std::errc{} && parsed.ptr==end && saved>0);
                history.push_back({f[0],f[1],f[3],saved});
            }
        }
        for (auto& [id,n]:book) if (!n.title.empty()) {
            n.text=Read(Body(n.version));
            Wide(n.text);
        }
    }

    void Commit(Book next)
    {
        auto recent=history;
        std::set<string> obsolete;
        auto now=time(nullptr);
        for (auto& [id,n]:next) {
            auto old=book.find(id);
            if (old!=book.end() && old->second.version==n.version) continue;
            if (!n.title.empty()) Write(Body(n.version),n.text);
            if (old==book.end() || old->second.title.empty()) continue;
            auto& prev=old->second;
            auto last=std::find_if(recent.begin(),recent.end(),[&](const Snapshot& s){return s.id==id;});
            if (n.title.empty() || last==recent.end() || now-last->saved>=60)
                recent.insert(recent.begin(),{id,prev.version,prev.title,now});
            else obsolete.insert(prev.version);
        }
        while (recent.size()>50) {
            obsolete.insert(recent.back().version);
            recent.pop_back();
        }
        string index=Manifest(next)+"History/1\n";
        for (auto& s:recent) {
            index+=s.id+"\t"+s.version+"\t"+std::to_string(s.saved)+"\t"+s.title+"\n";
            obsolete.erase(s.version);
        }
        for (auto& [id,n]:next) obsolete.erase(n.version);
        // Publish the index last. A crash before this rename leaves the prior book readable.
        Write(root+L"index",index);
        book.swap(next);
        history.swap(recent);
        for (auto& version:obsolete) DeleteFileW(Body(version).c_str());
    }
};
}

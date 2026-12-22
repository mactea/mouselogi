#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <set>
#include <algorithm>

namespace config_file {
constexpr size_t limit = 1024 * 1024;
enum class Result { ok, missing, failed };

inline Result Read(const std::wstring& path, std::string& out)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_NOT_FOUND ? Result::missing : Result::failed;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart >= 0 && size.QuadPart <= limit;
    if (ok) {
        std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
        DWORD n = 0;
        ok = bytes.empty() || (ReadFile(file, &bytes[0], static_cast<DWORD>(bytes.size()), &n, nullptr)
                              && n == bytes.size() && bytes.find('\0') == std::string::npos);
        if (ok) out.swap(bytes);
    }
    CloseHandle(file);
    return ok ? Result::ok : Result::failed;
}

// A null baseline means "create only". Never truncate the live file.
inline bool Save(const std::wstring& path, const std::string* baseline, const std::string& bytes)
{
    if (bytes.size() > limit || bytes.find('\0') != std::string::npos) return false;
    const auto tmp = path + L".tmp." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64());
    HANDLE file = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD n = 0;
    bool ok = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &n, nullptr)
              && n == bytes.size() && FlushFileBuffers(file);
    CloseHandle(file);
    std::string current;
    if (ok && baseline)
        ok = Read(path, current) == Result::ok && current == *baseline;
    if (ok) ok = MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH |
                             (baseline ? MOVEFILE_REPLACE_EXISTING : 0)) != FALSE;
    if (!ok) DeleteFileW(tmp.c_str());
    return ok;
}

inline std::string Trim(const std::string& s)
{
    const auto a = s.find_first_not_of(" \t\r\n");
    return a == s.npos ? "" : s.substr(a,s.find_last_not_of(" \t\r\n")-a+1);
}

inline std::string Upper(std::string s)
{
    for (char& c : s) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    return s;
}

inline bool AppendTemplates(const std::wstring& path, const std::string& id,
                            const std::vector<std::string>& lines)
{
    if (id.size()<6 || id.size()>12 || id.find_first_not_of("0123456789ABCDEF") != id.npos) return false;
    std::string old;
    Result state = Read(path,old);
    if (state == Result::failed) return false;
    std::set<std::string> seen;
    bool active = false, found = false;
    size_t pos = old.compare(0,3,"\xEF\xBB\xBF") == 0 ? 3 : 0, insertion = old.size();
    while (pos < old.size()) {
        size_t end = old.find('\n',pos);
        auto line = Upper(Trim(old.substr(pos,end-pos)));
        if (line.size() >= 2 && line.front() == '[' && line.back() == ']') {
            if (active) insertion = pos;
            auto section = Trim(line.substr(1,line.size()-2));
            auto sep = section.find_first_of(":= \t");
            auto prefix = section.substr(0,sep);
            if (prefix == "MOUSE" || prefix == "DEVICE" || prefix == "ID")
                section = Trim(section.substr(sep+1));
            section.erase(std::remove_if(section.begin(),section.end(),
                [](char c){return c==':' || c=='-' || c==' ';}),section.end());
            active = section == id;
            if (active) {found = true; insertion = old.size();}
        } else if (active) {
            if (!line.empty() && line[0]=='#') line = Trim(line.substr(1));
            const auto eq = line.find('=');
            if (eq != line.npos) seen.insert(Trim(line.substr(0,eq)));
        }
        if (end==old.npos) break;
        pos = end+1;
    }
    auto lastBreak=old.rfind('\n',insertion?insertion-1:0);
    const std::string nl = lastBreak != old.npos && (!lastBreak || old[lastBreak-1]!='\r') ? "\n" : "\r\n";
    std::string added, label;
    for (const auto& s:lines) {
        if (s.compare(0,2,"# ") || s.find_first_of("\r\n")!=s.npos) return false;
        auto eq=s.find('=');
        if (eq==s.npos) { label=s+nl; continue; }
        if (seen.insert(Upper(Trim(s.substr(2,eq-2)))).second) added+=label+s+nl;
        label.clear();
    }
    if (added.empty()) return true;
    if (!found) added="[mouse:"+id+"]"+nl+added;
    if (insertion && old[insertion-1]!='\n') added=nl+added;
    return Save(path,state==Result::ok ? &old : nullptr,old.substr(0,insertion)+added+old.substr(insertion));
}
}

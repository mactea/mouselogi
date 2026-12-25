#pragma once
#include "Notes.h"
#include <winhttp.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <ctime>
#include <memory>

namespace notes {
struct Settings {
    bool enabled=false,accelerate=false;
    string bucket,region,access,secret;

    void Validate() const
    {
        const string dns="abcdefghijklmnopqrstuvwxyz0123456789-";
        auto dash=bucket.rfind('-');
        Require(bucket.size()<=63 && dash!=string::npos && dash>0 && dash+1<bucket.size()
                && bucket.find_first_not_of(dns)==string::npos
                && bucket.find_first_not_of("0123456789",dash+1)==string::npos,
                L"存储桶应包含 APPID，如 notes-1250000000");
        Require(!region.empty() && region.size()<=63 && region.find_first_not_of(dns)==string::npos,
                L"地域格式应为 ap-guangzhou 等");
        Require(!access.empty() && !secret.empty() && access.find_first_not_of(
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789")==string::npos &&
            secret.find_first_of(" \t\r\n")==string::npos,L"请检查 SecretId 和 SecretKey");
    }

    string Host() const { return bucket+".cos."+(accelerate?"accelerate":region)+".myqcloud.com"; }

    void SaveTo(const wstring& path) const
    {
        if (enabled) Validate();
        string plain=string(enabled?"1":"0")+"\n"+(accelerate?"1":"0")+"\n"+bucket+"\n"+region+"\n"+access+"\n"+secret;
        DATA_BLOB source{DWORD(plain.size()),reinterpret_cast<BYTE*>(plain.data())},out{};
        Require(CryptProtectData(&source,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out)!=0,
                L"无法保护 COS 凭据");
        string encoded=Hex(out.pbData,out.cbData);
        LocalFree(out.pbData);
        Write(path,encoded);
    }

    void LoadFrom(const wstring& path)
    {
        auto bytes=Read(path,true);
        if (bytes.empty()) return;
        std::vector<BYTE> input(bytes.size()/2);
        DWORD count=DWORD(input.size());
        Require(CryptStringToBinaryA(bytes.data(),DWORD(bytes.size()),CRYPT_STRING_HEXRAW,input.data(),&count,nullptr,nullptr)!=0);
        DATA_BLOB source{count,input.data()},out{};
        Require(CryptUnprotectData(&source,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out)!=0,
                L"无法解密同步设置，请重新配置");
        auto parts=Split(string(reinterpret_cast<char*>(out.pbData),out.cbData),'\n');
        SecureZeroMemory(out.pbData,out.cbData);
        LocalFree(out.pbData);
        Require(parts.size()==6);
        *this={parts[0]=="1",parts[1]=="1",parts[2],parts[3],parts[4],parts[5]};
        if (enabled) Validate();
    }
};

// COS XML API v5 uses the lower-case hexadecimal HMAC as the second signing key.
inline string Sha1(const string& data,const string& key={})
{
    BCRYPT_ALG_HANDLE alg=nullptr;
    Require(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA1_ALGORITHM,nullptr,
        key.empty()?0:BCRYPT_ALG_HANDLE_HMAC_FLAG)>=0,L"无法打开系统签名服务");
    BYTE digest[20];
    auto result=BCryptHash(alg,key.empty()?nullptr:(PUCHAR)key.data(),ULONG(key.size()),
                           (PUCHAR)data.data(),ULONG(data.size()),digest,sizeof digest);
    BCryptCloseAlgorithmProvider(alg,0);
    Require(result>=0,L"COS 请求签名失败");
    return Hex(digest,sizeof digest);
}

inline string Authorization(const Settings& config,const string& method,const string& path,
                            const string& query,const string& parameters,time_t now)
{
    string period=std::to_string(now-60)+";"+std::to_string(now+600);
    string canonical=method+"\n"+path+"\n"+query+"\nhost="+config.Host()+"\n";
    string sign="sha1\n"+period+"\n"+Sha1(canonical)+"\n";
    return "q-sign-algorithm=sha1&q-ak="+config.access+"&q-sign-time="+period+"&q-key-time="+period+
        "&q-header-list=host&q-url-param-list="+parameters+"&q-signature="+Sha1(sign,Sha1(period,config.secret));
}

const string indexes="mouselogi/notes/manifests/";
const string bodies="mouselogi/notes/documents/";
using Tags=std::map<string,string>;

inline string Element(const string& xml,const string& name)
{
    auto start=xml.find("<"+name+">");
    Require(start!=string::npos,L"COS 列表缺少字段");
    start+=name.size()+2;
    auto end=xml.find("</"+name+">",start);
    Require(end!=string::npos,L"COS 列表不完整");
    return xml.substr(start,end-start);
}

inline string Page(const string& xml,Tags& tags)
{
    size_t pos=0;
    while ((pos=xml.find("<Contents>",pos))!=string::npos) {
        auto end=xml.find("</Contents>",pos);
        Require(end!=string::npos,L"COS 列表不完整");
        string row=xml.substr(pos,end-pos);
        pos=end;
        string key=Element(row,"Key");
        if (key.compare(0,indexes.size(),indexes)!=0) continue;
        string id=key.substr(indexes.size(),32);
        if (ValidId(id) && key==indexes+id+".tsv") tags[key]=Element(row,"ETag");
    }
    if (Element(xml,"IsTruncated")=="false") return {};
    auto marker=Element(xml,"NextMarker");
    Require(!marker.empty() && marker.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789/-.")==string::npos);
    return marker;
}

struct InternetCloser {
    void operator()(HINTERNET h) const { WinHttpCloseHandle(h); }
};
using InternetHandle=std::unique_ptr<void,InternetCloser>;

inline bool AccelerationUnavailable(DWORD status,const string& response)
{
    return status==400 && response.find("<Code>BucketAccelerateNotEnabled</Code>")!=string::npos;
}

class Cos {
    Settings config;
    InternetHandle session,connection;

    void Connect()
    {
        connection.reset(WinHttpConnect(session.get(),Wide(config.Host()).c_str(),INTERNET_DEFAULT_HTTPS_PORT,0));
        Require(connection!=nullptr,L"无法连接 COS");
    }

    string Request(const string& method,const string& path,const string& body={},
                   const string& query={},const string& parameters={})
    {
        auto target=Wide(path+(query.empty()?"":"?"+query));
        InternetHandle request(WinHttpOpenRequest(connection.get(),method=="get"?L"GET":L"PUT",
            target.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,
            WINHTTP_FLAG_SECURE|WINHTTP_FLAG_ESCAPE_DISABLE_QUERY));
        DWORD policy=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        Require(request && WinHttpSetOption(request.get(),WINHTTP_OPTION_REDIRECT_POLICY,&policy,sizeof policy),
                L"无法初始化 HTTPS 请求");
        auto header=Wide("Authorization: "+Authorization(config,method,path,query,parameters,time(nullptr))+"\r\n");
        Require(WinHttpSendRequest(request.get(),header.c_str(),DWORD(header.size()),
                    body.empty()?nullptr:(LPVOID)body.data(),DWORD(body.size()),DWORD(body.size()),0)
                && WinHttpReceiveResponse(request.get(),nullptr),L"无法连接 COS，请检查网络和地域");
        DWORD code=0,size=sizeof code;
        Require(WinHttpQueryHeaders(request.get(),WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
                    nullptr,&code,&size,nullptr)!=0,L"无法读取 COS 响应");
        if (code==403) throw wstring(L"COS 403，请检查权限、密钥和系统时间");
        string result;
        for (;;) {
            char buffer[16384];
            DWORD n=0;
            Require(WinHttpReadData(request.get(),buffer,sizeof buffer,&n)!=0,L"COS 传输中断");
            if (!n) break;
            Require(result.size()+n<=config_file::limit,L"COS 数据超过 1 MiB");
            result.append(buffer,n);
        }
        if (code==200) return result;
        // COS rejected the accelerated endpoint before accepting the operation.
        // Sign once more for the regional host, keeping the user's preference.
        if (config.accelerate && AccelerationUnavailable(code,result)) {
            request.reset();
            config.accelerate=false;
            Connect();
            return Request(method,path,body,query,parameters);
        }
        throw wstring(L"COS 请求失败，HTTP ")+std::to_wstring(code);
    }

public:
    explicit Cos(const Settings& settings):config(settings)
    {
        config.Validate();
        session.reset(WinHttpOpen(L"MouseLogiNotes/1",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,nullptr,nullptr,0));
        Require(session && WinHttpSetTimeouts(session.get(),5000,5000,10000,10000),L"无法初始化 WinHTTP");
        Connect();
    }

    bool Accelerated() const { return config.accelerate; }

    Tags List()
    {
        Tags tags;
        string marker;
        do {
            string query,parameters;
            if (!marker.empty()) {
                query="marker=";
                for (char c:marker) {
                    if (c=='/') query+="%2F";
                    else query+=c;
                }
                query+="&";
                parameters="marker;";
            }
            query+="prefix=mouselogi%2Fnotes%2Fmanifests%2F";
            string next=Page(Request("get","/",{},query,parameters+"prefix"),tags);
            Require(next.empty() || next>marker,L"COS 返回了无效分页");
            marker=next;
        } while (!marker.empty());
        return tags;
    }

    string Get(const string& key) { return Request("get","/"+key); }
    void Put(const string& key,const string& bytes) { Request("put","/"+key,bytes); }
};

struct Cache {
    Tags tags;
    std::map<string,Book> manifests;
    // The worker owns this cache exclusively during each exchange. Retain the
    // WinHTTP session between polls so successive transfers can reuse TLS.
    std::unique_ptr<Cos> client;

    Cos& Connection(const Settings& config)
    {
        if (!client || (config.accelerate && !client->Accelerated()))
            client=std::make_unique<Cos>(config);
        return *client;
    }
};

// List once for all devices. Only changed ETags need a GET. Uploading a
// manifest is the commit point: readers never see references to pending PUTs.
template<class Client>
void Sync(Client& cloud,Cache& cache,Book& snapshot,const string& device)
{
    Tags tags=cloud.List();
    string own=indexes+device+".tsv";
    std::set<string> published;
    Book book;
    std::map<string,const string*> local;
    for (auto& [id,n]:snapshot) {
        book[id]={n.version,n.clock,n.title,{}};
        if (!n.title.empty()) local[n.version]=&n.text;
    }
    for (auto& [key,tag]:tags) {
        if (!cache.tags.count(key) || cache.tags.at(key)!=tag) {
            cache.manifests[key]=Parse(cloud.Get(key));
            cache.tags[key]=tag;
        }
        auto& remote=cache.manifests.at(key);
        for (auto& [id,n]:remote) published.insert(n.version);
        Merge(book,remote);
    }
    for (auto& [id,n]:book) {
        if (n.title.empty()) continue;
        string key=bodies+n.version+".txt";
        // A merged clock may replace a note with metadata for its existing
        // version, or move that version to a conflict copy with another ID.
        auto body=local.find(n.version);
        if (body!=local.end()) n.text=*body->second;
        else {
            Require(published.count(n.version)!=0,L"找不到笔记正文");
            n.text=cloud.Get(key);
            Wide(n.text);
        }
        if (!published.count(n.version)) cloud.Put(key,n.text);
    }
    auto manifest=Manifest(book);
    if (!book.empty() && (!tags.count(own) || Manifest(cache.manifests.at(own))!=manifest)) {
        cloud.Put(own,manifest);
        cache.tags.erase(own);
    }
    book.swap(snapshot);
}
}

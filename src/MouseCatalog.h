#pragma once
#include <windows.h>
#include <cfgmgr32.h>
#include <objbase.h>
#include <initguid.h>
#include <devpkey.h>
#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>
#pragma comment(lib,"cfgmgr32.lib")

namespace catalog {
struct Mouse {
    std::wstring path, name, battery, container;
    std::string id;
    DWORD buttons=0;
    bool external=false;
};

inline std::wstring Upper(std::wstring s)
{
    for (auto& c:s) c=static_cast<wchar_t>(towupper(c));
    return s;
}

inline std::wstring Path(HANDLE device)
{
    UINT n=0;
    if (GetRawInputDeviceInfoW(device,RIDI_DEVICENAME,nullptr,&n)==UINT(-1) || !n) return {};
    std::vector<wchar_t> text(n+1);
    if (GetRawInputDeviceInfoW(device,RIDI_DEVICENAME,text.data(),&n)==UINT(-1)) return {};
    return text.data();
}

inline std::wstring Instance(std::wstring path)
{
    if (path.size()>=4 && path[3]==L'\\') path.erase(0,4);
    auto end=path.rfind(L"#{");
    if (end!=path.npos) path.resize(end);
    std::replace(path.begin(),path.end(),L'#',L'\\');
    return Upper(path);
}

inline std::string BluetoothId(const std::wstring& instance)
{
    auto rev=instance.find(L"_REV&");
    if (rev==instance.npos) return {};
    auto at=instance.find(L'_',rev+5);
    if (at==instance.npos || instance.size()<at+13) return {};
    auto value=instance.substr(at+1,12);
    if (value.find_first_not_of(L"0123456789ABCDEF")!=value.npos) return {};
    std::string result;
    for (auto c:value) result.push_back(static_cast<char>(c));
    return result;
}

// A stable local label for devices without a Bluetooth address. Never use it to
// decide whether a device understands Logitech commands.
inline std::string LocalId(const std::wstring& name)
{
    unsigned long long hash=14695981039346656037ULL;
    for (auto c:name) hash=(hash^c)*1099511628211ULL;
    char label[13]{};
    sprintf_s(label,"%012llX",hash&0xffffffffffffULL);
    return label;
}

inline std::wstring Text(DEVINST node,const DEVPROPKEY& key)
{
    wchar_t buffer[512]{};
    DEVPROPTYPE type=0;
    ULONG n=sizeof(buffer);
    if (CM_Get_DevNode_PropertyW(node,&key,&type,reinterpret_cast<PBYTE>(buffer),&n,0)!=CR_SUCCESS ||
        type!=DEVPROP_TYPE_STRING) return {};
    buffer[ARRAYSIZE(buffer)-1]=0;
    return buffer;
}

inline std::wstring Battery(DEVINST node)
{
    // Some Bluetooth drivers expose a cached percentage. No GATT writes or vendor requests.
    static const DEVPROPKEY key={{0x104ea319,0x6ee2,0x4701,{0xbd,0x47,0x8d,0xdb,0xf4,0x25,0xbb,0xe5}},2};
    BYTE value=0;
    ULONG n=sizeof(value);
    DEVPROPTYPE type=0;
    if (CM_Get_DevNode_PropertyW(node,&key,&type,&value,&n,0)==CR_SUCCESS &&
        type==DEVPROP_TYPE_BYTE && value<=100) return std::to_wstring(value)+L"%";
    return {};
}

inline Mouse Describe(const std::wstring& path)
{
    Mouse m;
    m.path=path;
    auto id=Instance(path);
    m.id=BluetoothId(id);
    m.external=!m.id.empty() || id.find(L"VID_")!=id.npos || id.find(L"VID&")!=id.npos;
    DEVINST node{};
    std::wstring fallback, product;
    if (CM_Locate_DevNodeW(&node,&id[0],CM_LOCATE_DEVNODE_NORMAL)==CR_SUCCESS) {
        GUID group{};
        ULONG size=sizeof(group);
        DEVPROPTYPE type=0;
        if (CM_Get_DevNode_PropertyW(node,&DEVPKEY_Device_ContainerId,&type,
             reinterpret_cast<PBYTE>(&group),&size,0)==CR_SUCCESS && type==DEVPROP_TYPE_GUID &&
             (group.Data1 || group.Data2 || group.Data3)) {
            wchar_t text[40]{};
            if (StringFromGUID2(group,text,ARRAYSIZE(text))) m.container=text;
        }
        fallback=Text(node,DEVPKEY_Device_DeviceDesc);
        for (int depth=0;depth<6;++depth) {
            wchar_t current[512]{};
            if (CM_Get_Device_IDW(node,current,ARRAYSIZE(current),0)!=CR_SUCCESS) break;
            auto instance=Upper(current);
            bool ble=instance.find(L"BTHLE\\")==0 || instance.find(L"BTHENUM\\")==0;
            bool usb=instance.find(L"USB\\VID_")==0;
            if (depth && !ble && !usb && instance.find(L"BTHLEDEVICE\\")!=0 && instance.find(L"HID\\")!=0) break;
            if (m.battery.empty()) m.battery=Battery(node);
            auto friendly=Text(node,DEVPKEY_Device_FriendlyName);
            if (!friendly.empty() && (!depth || ble || usb)) m.name=friendly;
            if (usb) product=Text(node,DEVPKEY_Device_BusReportedDeviceDesc);
            if (ble) {
                DEVINST child{};
                if (m.battery.empty() && CM_Get_Child(&child,node,0)==CR_SUCCESS) {
                    do {m.battery=Battery(child);}
                    while (m.battery.empty() && CM_Get_Sibling(&child,child,0)==CR_SUCCESS);
                }
                break;
            }
            if (usb && instance.find(L"&MI_")==instance.npos) break;
            DEVINST parent{};
            if (CM_Get_Parent(&parent,node,0)!=CR_SUCCESS) break;
            node=parent;
        }
    }
    if (m.id.empty()) m.id=LocalId(m.container.empty()?id:m.container);
    if (!product.empty()) m.name=product;
    if (m.name.empty()) m.name=fallback;
    if (id.find(L"HID\\ELAN")==0) m.name=L"ELAN 内置指针设备";
    if (m.name.empty() || m.name==L"HID-compliant mouse" || m.name==L"HID-compliant device")
        m.name=m.external?L"标准鼠标":L"系统指针设备";
    return m;
}

inline std::vector<RAWINPUTDEVICELIST> RawDevices()
{
    for (int attempt=0;attempt<3;++attempt) {
        UINT n=0;
        if (GetRawInputDeviceList(nullptr,&n,sizeof(RAWINPUTDEVICELIST))!=0 || !n) break;
        std::vector<RAWINPUTDEVICELIST> items(n);
        UINT count=GetRawInputDeviceList(items.data(),&n,sizeof(RAWINPUTDEVICELIST));
        if (count!=UINT(-1)) {items.resize(count); return items;}
        if (GetLastError()!=ERROR_INSUFFICIENT_BUFFER) break;
    }
    return {};
}

inline std::vector<Mouse> Enumerate()
{
    std::vector<Mouse> result;
    for (auto entry:RawDevices()) {
        if (entry.dwType!=RIM_TYPEMOUSE) continue;
        auto path=Path(entry.hDevice);
        if (path.empty()) continue;
        auto info=Describe(path);
        RID_DEVICE_INFO raw{};
        raw.cbSize=sizeof(raw);
        UINT bytes=sizeof(raw);
        if (GetRawInputDeviceInfoW(entry.hDevice,RIDI_DEVICEINFO,&raw,&bytes)!=UINT(-1))
            info.buttons=raw.mouse.dwNumberOfButtons;
        if (std::none_of(result.begin(),result.end(),[&](const Mouse& m){return m.id==info.id;}))
            result.push_back(std::move(info));
    }
    std::stable_sort(result.begin(),result.end(),[](const Mouse& a,const Mouse& b){return a.external>b.external;});
    return result;
}
}
#pragma comment(lib,"ole32.lib")

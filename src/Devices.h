#pragma once
    struct HidDevice
    {
        std::wstring path, name, battery;
        bool hidpp=false;
        std::string deviceId;
        USHORT vendorId = 0;
        USHORT productId = 0;
        USAGE usagePage = 0;
        USAGE usage = 0;
        USHORT inputReportLength = 0;
        USHORT outputReportLength = 0;
    };

    struct HidppBasics
    {
        BYTE deviceIndex = 0;
        BYTE featureSetIndex = 0;
        BYTE specialKeysIndex = 0;
    };

    std::string NarrowAscii(const std::wstring& value)
    {
        std::string result;
        for (size_t i = 0; i < value.size(); ++i)
        {
            wchar_t ch = value[i];
            if (ch <= 0x7F)
            {
                result.push_back(static_cast<char>(ch));
            }
        }
        return result;
    }

    std::wstring ToLowerAscii(const std::wstring& value)
    {
        std::wstring result(value);
        for (size_t i = 0; i < result.size(); ++i)
        {
            if (result[i] >= L'A' && result[i] <= L'Z')
            {
                result[i] = static_cast<wchar_t>(result[i] - L'A' + L'a');
            }
        }
        return result;
    }

    std::string ExtractDeviceIdFromPath(const std::wstring& path)
    {
        std::wstring lower = ToLowerAscii(path);
        size_t marker = lower.find(L"_dev_vid&");
        if (marker == std::wstring::npos)
        {
            return std::string();
        }

        size_t rev = lower.find(L"_rev&", marker);
        if (rev == std::wstring::npos)
        {
            return std::string();
        }

        size_t idStart = lower.find(L"_", rev + 5);
        if (idStart == std::wstring::npos || idStart + 1 >= lower.size())
        {
            return std::string();
        }
        ++idStart;

        size_t idEnd = lower.find_first_of(L"&#\\", idStart);
        std::wstring rawId = path.substr(idStart, idEnd == std::wstring::npos ? std::wstring::npos : idEnd - idStart);
        std::string deviceId = NormalizeDeviceId(NarrowAscii(rawId));
        if (deviceId.size() < 6)
        {
            return std::string();
        }
        return deviceId;
    }

    bool FillHidDeviceInfo(const std::wstring& path, HidDevice* device)
    {
        HANDLE handle = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (handle == INVALID_HANDLE_VALUE)
        {
            return false;
        }

        HIDD_ATTRIBUTES attributes = {};
        attributes.Size = sizeof(attributes);
        if (HidD_GetAttributes(handle, &attributes))
        {
            device->vendorId = attributes.VendorID;
            device->productId = attributes.ProductID;
        }

        PHIDP_PREPARSED_DATA preparsedData = NULL;
        if (HidD_GetPreparsedData(handle, &preparsedData))
        {
            HIDP_CAPS caps = {};
            if (HidP_GetCaps(preparsedData, &caps) == HIDP_STATUS_SUCCESS)
            {
                device->usagePage = caps.UsagePage;
                device->usage = caps.Usage;
                device->inputReportLength = caps.InputReportByteLength;
                device->outputReportLength = caps.OutputReportByteLength;
            }
            HidD_FreePreparsedData(preparsedData);
        }

        CloseHandle(handle);
        return true;
    }

    bool FindHidppDevices(std::vector<HidDevice>* devices)
    {
        GUID hidGuid = {};
        HidD_GetHidGuid(&hidGuid);

        HDEVINFO deviceInfoSet = SetupDiGetClassDevsW(&hidGuid, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
        if (deviceInfoSet == INVALID_HANDLE_VALUE)
        {
            return false;
        }

        for (DWORD index = 0;; ++index)
        {
            SP_DEVICE_INTERFACE_DATA interfaceData = {};
            interfaceData.cbSize = sizeof(interfaceData);
            if (!SetupDiEnumDeviceInterfaces(deviceInfoSet, NULL, &hidGuid, index, &interfaceData))
            {
                break;
            }

            DWORD requiredSize = 0;
            SetupDiGetDeviceInterfaceDetailW(deviceInfoSet, &interfaceData, NULL, 0, &requiredSize, NULL);
            if (requiredSize == 0)
            {
                continue;
            }

            std::vector<BYTE> detailBuffer(requiredSize);
            PSP_DEVICE_INTERFACE_DETAIL_DATA_W detail = reinterpret_cast<PSP_DEVICE_INTERFACE_DETAIL_DATA_W>(detailBuffer.data());
            detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
            if (!SetupDiGetDeviceInterfaceDetailW(deviceInfoSet, &interfaceData, detail, requiredSize, NULL, NULL))
            {
                continue;
            }

            HidDevice device;
            device.path = detail->DevicePath;
            // Skip other vendors before opening the interface for HID++ identification.
            auto path=catalog::Upper(device.path);
            auto vendor=path.find(L"VID_");
            if (vendor!=path.npos && path.compare(vendor+4,4,L"046D")!=0) continue;
            auto bluetooth=path.find(L"_DEV_VID&");
            if (bluetooth!=path.npos && path.compare(bluetooth+11,4,L"046D")!=0) continue;
            if (!FillHidDeviceInfo(device.path, &device))
            {
                continue;
            }

            if (device.vendorId == 0x046D &&
                device.usagePage == 0xFF43 &&
                device.usage == 0x0202 &&
                device.inputReportLength >= 20 &&
                device.outputReportLength >= 20)
            {
                device.hidpp=true;
                device.deviceId = ExtractDeviceIdFromPath(device.path);
                devices->push_back(device);
            }
        }

        SetupDiDestroyDeviceInfoList(deviceInfoSet);
        return !devices->empty();
    }


    // A mouse can expose several HID collections. Only the independently verified
    // Logitech interface may be opened for HID++ requests, never the standard mouse path.
    std::vector<HidDevice> MergeMice(const std::vector<catalog::Mouse>& mice, std::vector<HidDevice> extensions)
    {
        std::vector<HidDevice> result;
        for (auto& mouse:mice) {
            auto found=std::find_if(extensions.begin(),extensions.end(),[&](const HidDevice& device){
                return !mouse.id.empty() && device.deviceId==mouse.id && device.hidpp;
            });
            HidDevice item;
            if (found!=extensions.end()) {
                item=*found;
                extensions.erase(found);
            } else item.path=mouse.path;
            item.deviceId=mouse.id;
            item.name=mouse.name;
            item.battery=mouse.battery;
            result.push_back(std::move(item));
        }
        for (auto& item:extensions) if (item.hidpp) result.push_back(std::move(item));
        return result;
    }

    bool FindAllMice(std::vector<HidDevice>* devices)
    {
        auto mice=catalog::Enumerate();
        std::vector<HidDevice> logitech;
        FindHidppDevices(&logitech);
        for (auto& d:logitech) {
            auto identity=catalog::Describe(d.path);
            if (d.deviceId.empty()) d.deviceId=identity.id;
            d.name=identity.name;
            d.battery=identity.battery;
        }
        *devices=MergeMice(mice,std::move(logitech));
        return !devices->empty();
    }

    std::string PreferredId(const Config& cfg,const std::vector<HidDevice>& devices)
    {
        for (auto& id:cfg.ids) for (auto& device:devices) if (device.deviceId==id) return id;
        return devices.empty() ? "" : devices.front().deviceId;
    }

    struct DeviceState {
        std::string id;
        unsigned token=0;
        std::set<USHORT> requested, active;
        std::wstring battery, name;
        bool hidpp=false;
    };
    struct DeviceSnapshot {
        std::string primary;
        std::vector<DeviceState> devices;
        bool failed=false, queried=false;
    };

    const UINT kDevicesChanged=WM_APP+3, kCidEvent=WM_APP+4;
    struct DevicePlan {
        std::shared_ptr<const Config> config;
        std::string app;
        bool paused=false, checkBattery=false, reconnect=false;
    };

    // The UI sends plans and receives snapshots. Only the device manager owns sessions.

    struct DeviceBus {
        std::mutex mutex;
        DevicePlan plan;
        DeviceSnapshot status;
        HANDLE update=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        HANDLE stop=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        HWND target=nullptr;
        ~DeviceBus() { if (update) CloseHandle(update); if (stop) CloseHandle(stop); }
        bool Stopping() const {return WaitForSingleObject(stop,0)==WAIT_OBJECT_0;}
        void Publish(DeviceSnapshot next) {
            {
                std::lock_guard<std::mutex> lock(mutex);
                status=std::move(next);
            }
            PostMessageW(target,kDevicesChanged,0,0);
        }
    };

    class DeviceSession
    {
        DeviceBus& bus;
        HidDevice device;
        HidppBasics basics;
        HANDLE handle=INVALID_HANDLE_VALUE;
        HANDLE cancel=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        HANDLE ready=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        std::thread reader;
        std::atomic<bool> disconnected{false};
        bool restoring=false;

        bool HidppRequest(BYTE index,BYTE feature,BYTE function,const std::vector<BYTE>& params,std::vector<BYTE>* response)
        {
            if (!restoring && bus.Stopping()) return false;
            return hid_io::Request(handle,device.inputReportLength,device.outputReportLength,
                                   index,feature,function,params,response);
        }
        bool HidppIsError(const std::vector<BYTE>& response)
        {
            return response.size() >= 7 && response[2] == 0xFF;
        }

        bool HidppRequestParams(BYTE deviceIndex, BYTE featureIndex, BYTE functionId, const std::vector<BYTE>& params, std::vector<BYTE>* resultParams)
        {
            std::vector<BYTE> response;
            if (!HidppRequest(deviceIndex, featureIndex, functionId, params, &response) || HidppIsError(response) || response.size() <= 4)
            {
                return false;
            }

            resultParams->assign(response.begin() + 4, response.end());
            return true;
        }

        bool TryRootGetFeature(BYTE deviceIndex, USHORT featureId, BYTE* featureIndex)
        {
            std::vector<BYTE> params;
            params.push_back(static_cast<BYTE>((featureId >> 8) & 0xFF));
            params.push_back(static_cast<BYTE>(featureId & 0xFF));

            std::vector<BYTE> response;
            if (!HidppRequest(deviceIndex, 0x00, 0x00, params, &response) || HidppIsError(response) || response.size() < 5)
            {
                return false;
            }

            *featureIndex = response[4];
            return *featureIndex != 0;
        }

        bool InitializeHidppBasics()
        {
            const BYTE candidates[] = { 0xFF, 0x01, 0x00, 0x02, 0x03, 0x04, 0x05, 0x06 };
            for (size_t i = 0; i < sizeof(candidates) && !bus.Stopping(); ++i)
            {
                BYTE featureSetIndex = 0;
                if (TryRootGetFeature(candidates[i], 0x0001, &featureSetIndex))
                {
                    basics.deviceIndex = candidates[i];
                    basics.featureSetIndex = featureSetIndex;
                    break;
                }
            }

            if (basics.featureSetIndex == 0)
            {
                return false;
            }

            if (state.requested.empty()) return true;
            BYTE specialKeysIndex = 0;
            if (!TryRootGetFeature(basics.deviceIndex, 0x1B04, &specialKeysIndex))
            {
                return false;
            }

            basics.specialKeysIndex = specialKeysIndex;
            return true;
        }

        bool SetCidReporting(USHORT cid, bool divert)
        {
            BYTE reporting = 0x02; // dvalid
            if (divert)
            {
                reporting |= 0x01;
            }

            std::vector<BYTE> params;
            params.push_back(static_cast<BYTE>((cid >> 8) & 0xFF));
            params.push_back(static_cast<BYTE>(cid & 0xFF));
            params.push_back(reporting);
            params.push_back(0x00);
            params.push_back(0x00);

            std::vector<BYTE> result;
            return HidppRequestParams(basics.deviceIndex, basics.specialKeysIndex, 0x03, params, &result);
        }


        // HID++ feature/function IDs: see Solaar hidpp20.py get_battery_unified and get_battery_status.
        void Battery()
        {
            for (USHORT id : {USHORT(0x1004),USHORT(0x1000)}) {
                BYTE feature=0;
                std::vector<BYTE> data;
                if (!TryRootGetFeature(basics.deviceIndex,id,&feature) ||
                    !HidppRequestParams(basics.deviceIndex,feature,id==0x1004 ? 1 : 0,{},&data)) continue;
                if (data[0]>0 && data[0]<=100) state.battery=std::to_wstring(data[0])+L"%";
                else if (id==0x1004 && data.size()>=2) {
                    if (data[1]==8) state.battery=L"充足";
                    if (data[1]==4) state.battery=L"正常";
                    if (data[1]==2 || data[1]==1) state.battery=L"偏低";
                }
                if (!state.battery.empty()) return;
            }
        }

        void ReadLoop()
        {
            std::vector<BYTE> data(device.inputReportLength);
            std::set<USHORT> previous;
            HANDLE waits[]={cancel,ready};
            while (WaitForSingleObject(cancel,0)==WAIT_TIMEOUT) {
                OVERLAPPED io{};
                io.hEvent=ready;
                ResetEvent(ready);
                DWORD n=0;
                if (!ReadFile(handle,data.data(),static_cast<DWORD>(data.size()),&n,&io)) {
                    if (GetLastError()!=ERROR_IO_PENDING) break;
                    auto result=WaitForMultipleObjects(2,waits,FALSE,INFINITE);
                    if (result!=WAIT_OBJECT_0+1) {
                        hid_io::CancelAndWait(handle,&io);
                        if (result==WAIT_OBJECT_0) return;
                        break;
                    }
                    if (!GetOverlappedResult(handle,&io,&n,FALSE)) break;
                }
                if (!n) break;
                if (!hid_io::Notification(data,n,basics.deviceIndex,basics.specialKeysIndex)) continue;
                std::set<USHORT> down;
                for (DWORD i=4;i+1<n && i<12;i+=2) {
                    USHORT cid=static_cast<USHORT>((data[i]<<8)|data[i+1]);
                    if (state.active.count(cid)) down.insert(cid);
                }
                for (auto cid:previous) if (!down.count(cid))
                    PostMessageW(bus.target,kCidEvent,state.token,MAKELPARAM(cid,1));
                for (auto cid:down) if (!previous.count(cid))
                    PostMessageW(bus.target,kCidEvent,state.token,MAKELPARAM(cid,0));
                previous.swap(down);
            }
        }

    public:
        DeviceState state;
        DeviceSession(DeviceBus& b, const HidDevice& d, const DeviceState& s):bus(b),device(d),state(s){}
        bool Lost() const {return disconnected.load();}
        bool Open(bool query)
        {
            if (!device.hidpp || device.vendorId!=0x046D || device.usagePage!=0xFF43 ||
                device.usage!=0x0202 || !cancel || !ready) return false;
            handle=CreateFileW(device.path.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                               nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,nullptr);
            if (handle==INVALID_HANDLE_VALUE || !InitializeHidppBasics()) return false;
            if (query) Battery();
            if (state.requested.empty()) return true;
            for (USHORT cid:state.requested) {
                if (bus.Stopping()) return false;
                state.active.insert(cid);
                if (!SetCidReporting(cid,true)) {
                    // A lost acknowledgement may follow a successful change on the mouse.
                    if (bus.Stopping()) return false;
                    SetCidReporting(cid,false);
                    state.active.erase(cid);
                }
            }
            if (state.active.empty()) return false;
            reader=std::thread([this] {
                try { ReadLoop(); } catch (...) { AppendLog("reader failed"); }
                disconnected.store(true);
                if (WaitForSingleObject(cancel,0)!=WAIT_OBJECT_0) SetEvent(bus.update);
            });
            return true;
        }
        ~DeviceSession()
        {
            if (cancel) SetEvent(cancel);
            if (reader.joinable()) reader.join();
            if (handle!=INVALID_HANDLE_VALUE) {
                restoring=true;
                for (USHORT cid:state.active) {
                    try {
                        if (!SetCidReporting(cid,false)) AppendLog("cannot restore CID "+std::to_string(cid));
                    } catch (...) { AppendLog("restore exception"); }
                }
                CloseHandle(handle);
            }
            if (cancel) CloseHandle(cancel);
            if (ready) CloseHandle(ready);
        }
    };

    class DeviceManager
    {
        using Enumerate = bool (*)(std::vector<HidDevice>*);
        Enumerate enumerate;
        DeviceBus bus;
        std::thread worker;
        std::map<std::wstring,std::unique_ptr<DeviceSession>> sessions;
        unsigned serial=0;

        bool Refresh(const DevicePlan& plan)
        {
            DeviceSnapshot status;
            std::vector<HidDevice> devices;
            auto& cfg=*plan.config;
            bool needed=!plan.paused && (!cfg.ids.empty() || (cfg.hasCid && !Cids(cfg.For("",plan.app)).empty()));
            bool query=plan.checkBattery && !plan.paused;
            status.queried=query;
            enumerate(&devices);
            bool retry=needed && devices.empty();
            std::map<std::wstring,std::set<USHORT>> desired;
            for (auto& d:devices)
                if (d.hidpp && !plan.paused) desired[d.path]=Cids(cfg.For(d.deviceId,plan.app));
            for (auto it=sessions.begin();it!=sessions.end();) {
                auto found=desired.find(it->first);
                auto& s=*it->second;
                if (found==desired.end() || s.Lost() || found->second!=s.state.requested ||
                    query || plan.reconnect)
                    it=sessions.erase(it);
                else ++it;
            }
            std::vector<HidDevice> online;
            for (auto& d:devices) {
                if (bus.Stopping()) return false;
                DeviceState state;
                state.id=d.deviceId;
                state.name=d.name;
                state.hidpp=d.hidpp;
                state.battery=d.battery;
                state.requested=desired[d.path];
                if (d.hidpp && !plan.paused && (!state.requested.empty() || query)) {
                    auto found=sessions.find(d.path);
                    if (found==sessions.end()) {
                        state.token=++serial;
                        auto session=std::make_unique<DeviceSession>(bus,d,state);
                        if (session->Open(query || !state.requested.empty())) {
                            state=session->state;
                            if (!state.requested.empty()) sessions.emplace(d.path,std::move(session));
                        }
                    } else state=found->second->state;
                }
                if (!state.requested.empty() && state.active.empty()) retry=true;
                online.push_back(d);
                status.devices.push_back(std::move(state));
            }
            status.primary=PreferredId(cfg,online);
            if (!plan.paused && cfg.hasCid && !Cids(cfg.For("",plan.app)).empty() &&
                std::none_of(devices.begin(),devices.end(),[](const HidDevice& d){return d.hidpp;}))
                retry=true;
            if (needed && !cfg.ids.empty() && std::none_of(online.begin(),online.end(),[&](const HidDevice& d){
                return std::find(cfg.ids.begin(),cfg.ids.end(),d.deviceId)!=cfg.ids.end();
            })) retry=true;
            status.failed=retry;
            bus.Publish(std::move(status));
            return retry;
        }
        void Run()
        {
            HANDLE waits[]={bus.stop,bus.update};
            DWORD delay=INFINITE;
            for (;;) {
                auto result=WaitForMultipleObjects(2,waits,FALSE,delay);
                if (result==WAIT_OBJECT_0 || result==WAIT_FAILED) break;
                DevicePlan plan;
                {
                    std::lock_guard<std::mutex> lock(bus.mutex);
                    plan=bus.plan;
                    bus.plan.checkBattery=false;
                    bus.plan.reconnect=false;
                }
                if (!plan.config) continue;
                try {
                    delay=Refresh(plan) ? 5000 : INFINITE;
                } catch (...) {
                    sessions.clear();
                    DeviceSnapshot status;
                    status.failed=true;
                    bus.Publish(std::move(status));
                    delay=5000;
                }
            }
            sessions.clear();
        }
    public:
        explicit DeviceManager(Enumerate source=FindAllMice):enumerate(source){}
        bool Start(HWND target)
        {
            if (!bus.update || !bus.stop) return false;
            bus.target=target;
            worker=std::thread(&DeviceManager::Run,this);
            return true;
        }
        void Submit(DevicePlan plan)
        {
            std::lock_guard<std::mutex> lock(bus.mutex);
            plan.checkBattery |= bus.plan.checkBattery;
            plan.reconnect |= bus.plan.reconnect;
            bus.plan=std::move(plan);
            SetEvent(bus.update);
        }
        DeviceSnapshot Snapshot()
        {
            std::lock_guard<std::mutex> lock(bus.mutex);
            return bus.status;
        }
        void Stop()
        {
            if (worker.joinable()) { SetEvent(bus.stop); worker.join(); }
        }
        ~DeviceManager() { Stop(); }
    };

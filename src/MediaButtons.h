#pragma once
    // Register only Consumer Control. Never register the keyboard input collection.
    // Windows may also perform the original media action. Dispatch only explicitly
    // configured usages from collections belonging to an enumerated mouse.
    constexpr unsigned mediaToken=0x40000000;
    struct ConsumerInput {
        unsigned token=0;
        std::vector<BYTE> descriptor;
        std::map<BYTE,std::set<USAGE>> down;
    };
    std::map<HANDLE,ConsumerInput> g_consumers;
    bool g_mediaListening=false;

    void StopMedia()
    {
        if (g_mediaListening) {
            RAWINPUTDEVICE remove{0x0C,1,RIDEV_REMOVE,nullptr};
            RegisterRawInputDevices(&remove,1,sizeof(remove));
            g_mediaListening=false;
        }
        g_consumers.clear();
    }

    unsigned MediaSource(const std::string& id)
    {
        for (size_t i=0;i<g_status.devices.size();++i)
            if (!id.empty() && g_status.devices[i].id==id)
                return mediaToken+static_cast<unsigned>(i);
        return 0;
    }

    bool MediaEnabled() { return g_learning || (g_config->hasMedia && !g_paused); }

    void AddMediaProfiles(std::map<unsigned,Profile>& devices)
    {
        for (auto& device:g_status.devices) {
            auto token=MediaSource(device.id);
            if (token) devices[token]=g_config->For(device.id,g_app);
        }
    }

    void UpdateMedia()
    {
        if (!MediaEnabled()) {
            StopMedia();
            return;
        }
        if (!g_mediaListening) {
            RAWINPUTDEVICE input{0x0C,1,RIDEV_INPUTSINK|RIDEV_DEVNOTIFY,g_trayWindow};
            g_mediaListening=RegisterRawInputDevices(&input,1,sizeof(input))!=FALSE;
        }
        std::lock_guard<std::recursive_mutex> lock(g_inputMutex);
        AddMediaProfiles(g_devices);
    }

    ConsumerInput ReadConsumer(HANDLE handle)
    {
        ConsumerInput result;
        RID_DEVICE_INFO info{};
        UINT n=info.cbSize=sizeof(info);
        if (GetRawInputDeviceInfoW(handle,RIDI_DEVICEINFO,&info,&n)==UINT(-1) ||
            info.dwType!=RIM_TYPEHID || info.hid.usUsagePage!=0x0C || info.hid.usUsage!=1) return {};
        auto path=catalog::Path(handle);
        if (path.empty()) return {};
        result.token=MediaSource(catalog::Describe(path).id);
        if (!result.token) return {};
        n=0;
        if (GetRawInputDeviceInfoW(handle,RIDI_PREPARSEDDATA,nullptr,&n)==UINT(-1) || !n || n>1024*1024)
            return {};
        result.descriptor.resize(n);
        if (GetRawInputDeviceInfoW(handle,RIDI_PREPARSEDDATA,result.descriptor.data(),&n)==UINT(-1))
            return {};
        return result;
    }

    void MediaChange(ConsumerInput& device,BYTE reportId,const std::set<USAGE>& current)
    {
        auto& previous=device.down[reportId];
        for (auto key:previous) if (!current.count(key))
            PostButton(device.token,mediaBase+key,true);
        for (auto key:current) if (key && !previous.count(key) && !Learn(mediaBase+key,device.token))
            PostButton(device.token,mediaBase+key,false);
        previous=current;
    }

    void ProcessMedia(HRAWINPUT input)
    {
        UINT n=0;
        if (!g_mediaListening || GetRawInputData(input,RID_INPUT,nullptr,&n,sizeof(RAWINPUTHEADER))!=0 ||
            n<sizeof(RAWINPUTHEADER)+8 || n>1024*1024) return;
        std::vector<BYTE> bytes(n);
        if (GetRawInputData(input,RID_INPUT,bytes.data(),&n,sizeof(RAWINPUTHEADER))!=bytes.size()) return;
        auto* raw=reinterpret_cast<RAWINPUT*>(bytes.data());
        if (raw->header.dwType!=RIM_TYPEHID) return;
        auto handle=raw->header.hDevice;
        if (!g_consumers.count(handle)) g_consumers.emplace(handle,ReadConsumer(handle));
        auto& device=g_consumers.at(handle);
        if (!device.token) return;
        auto& hid=raw->data.hid;
        auto offset=static_cast<size_t>(hid.bRawData-bytes.data());
        if (!hid.dwSizeHid || offset>bytes.size() || hid.dwCount>(bytes.size()-offset)/hid.dwSizeHid) return;
        auto desc=reinterpret_cast<PHIDP_PREPARSED_DATA>(device.descriptor.data());
        for (DWORD i=0;i<hid.dwCount;++i) {
            auto* report=hid.bRawData+i*hid.dwSizeHid;
            USAGE usage[128]{};
            ULONG count=ARRAYSIZE(usage);
            if (HidP_GetUsages(HidP_Input,0x0C,0,usage,&count,desc,
                              reinterpret_cast<PCHAR>(report),hid.dwSizeHid)==HIDP_STATUS_SUCCESS)
                MediaChange(device,report[0],std::set<USAGE>(usage,usage+count));
        }
    }

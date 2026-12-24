#pragma once
    constexpr DWORD kTemperatureIntervalMs = 5000;
    std::mutex g_temperatureMutex;
    std::wstring g_temperatureShort;          // compact line for the tray tooltip
    std::vector<std::wstring> g_temperatureLines; // per-sensor detail lines for the menu
    HANDLE g_temperatureStopEvent = NULL;
    std::thread g_temperatureThread;

    // --- Temperature sensors (read on a background thread; see TemperatureThreadProc) ---
    // CPU/system via ACPI thermal zone (WMI), GPU via NVML, SSD via NVMe health log.
    // None of these need the WinRing0 kernel driver (blocked here by Memory Integrity),
    // but ACPI and NVMe queries require the process to run elevated.
    struct TemperatureReading
    {
        std::wstring label;
        double celsius;
    };

    void ReadAcpiThermalZones(std::vector<TemperatureReading>* out)
    {
        IWbemLocator* locator = NULL;
        if (FAILED(CoCreateInstance(CLSID_WbemLocator, 0, CLSCTX_INPROC_SERVER,
                                    IID_IWbemLocator, reinterpret_cast<void**>(&locator))))
        {
            return;
        }

        IWbemServices* services = NULL;
        if (FAILED(locator->ConnectServer(_bstr_t(L"ROOT\\WMI"), NULL, NULL, NULL,
                                          0, NULL, NULL, &services)))
        {
            locator->Release();
            return;
        }

        CoSetProxyBlanket(services, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL,
                          RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);

        IEnumWbemClassObject* enumerator = NULL;
        if (SUCCEEDED(services->ExecQuery(
                _bstr_t(L"WQL"),
                _bstr_t(L"SELECT InstanceName, CurrentTemperature FROM MSAcpi_ThermalZoneTemperature"),
                WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, NULL, &enumerator)) &&
            enumerator != NULL)
        {
            for (;;)
            {
                IWbemClassObject* obj = NULL;
                ULONG returned = 0;
                if (enumerator->Next(WBEM_INFINITE, 1, &obj, &returned) != S_OK || returned == 0)
                {
                    break;
                }

                VARIANT temp;
                VariantInit(&temp);
                double celsius = 0.0;
                bool haveTemp = false;
                if (SUCCEEDED(obj->Get(L"CurrentTemperature", 0, &temp, NULL, NULL)) &&
                    SUCCEEDED(VariantChangeType(&temp, &temp, 0, VT_R8)))
                {
                    celsius = temp.dblVal / 10.0 - 273.15;
                    haveTemp = true;
                }
                VariantClear(&temp);

                VARIANT name;
                VariantInit(&name);
                std::wstring label = L"ThermalZone";
                if (SUCCEEDED(obj->Get(L"InstanceName", 0, &name, NULL, NULL)) &&
                    name.vt == VT_BSTR && name.bstrVal != NULL)
                {
                    label = name.bstrVal;
                }
                VariantClear(&name);

                if (haveTemp)
                {
                    TemperatureReading reading;
                    reading.label = label;
                    reading.celsius = celsius;
                    out->push_back(reading);
                }
                obj->Release();
            }
            enumerator->Release();
        }

        services->Release();
        locator->Release();
    }

    typedef int (*nvmlInit_t)(void);
    typedef int (*nvmlShutdown_t)(void);
    typedef int (*nvmlDeviceGetCount_t)(unsigned int*);
    typedef int (*nvmlDeviceGetHandleByIndex_t)(unsigned int, void**);
    typedef int (*nvmlDeviceGetTemperature_t)(void*, int, unsigned int*);
    typedef int (*nvmlDeviceGetName_t)(void*, char*, unsigned int);

    void ReadNvidiaGpu(std::vector<TemperatureReading>* out)
    {
        HMODULE nvml = LoadLibraryW(L"nvml.dll");
        if (nvml == NULL)
        {
            nvml = LoadLibraryW(L"C:\\Program Files\\NVIDIA Corporation\\NVSMI\\nvml.dll");
        }
        if (nvml == NULL)
        {
            return;
        }

        nvmlInit_t init = reinterpret_cast<nvmlInit_t>(GetProcAddress(nvml, "nvmlInit_v2"));
        nvmlShutdown_t shutdown = reinterpret_cast<nvmlShutdown_t>(GetProcAddress(nvml, "nvmlShutdown"));
        nvmlDeviceGetCount_t getCount = reinterpret_cast<nvmlDeviceGetCount_t>(GetProcAddress(nvml, "nvmlDeviceGetCount_v2"));
        nvmlDeviceGetHandleByIndex_t getHandle = reinterpret_cast<nvmlDeviceGetHandleByIndex_t>(GetProcAddress(nvml, "nvmlDeviceGetHandleByIndex_v2"));
        nvmlDeviceGetTemperature_t getTemp = reinterpret_cast<nvmlDeviceGetTemperature_t>(GetProcAddress(nvml, "nvmlDeviceGetTemperature"));
        nvmlDeviceGetName_t getName = reinterpret_cast<nvmlDeviceGetName_t>(GetProcAddress(nvml, "nvmlDeviceGetName"));

        if (init && shutdown && getCount && getHandle && getTemp && init() == 0)
        {
            unsigned int count = 0;
            if (getCount(&count) == 0)
            {
                for (unsigned int i = 0; i < count; ++i)
                {
                    void* device = NULL;
                    if (getHandle(i, &device) != 0)
                    {
                        continue;
                    }

                    unsigned int tempC = 0;
                    if (getTemp(device, 0 /*NVML_TEMPERATURE_GPU*/, &tempC) != 0)
                    {
                        continue;
                    }

                    std::wstring label = L"GPU";
                    char nameBuf[96] = {};
                    if (getName && getName(device, nameBuf, sizeof(nameBuf)) == 0)
                    {
                        wchar_t wide[96] = {};
                        MultiByteToWideChar(CP_UTF8, 0, nameBuf, -1, wide, ARRAYSIZE(wide));
                        label = wide;
                    }

                    TemperatureReading reading;
                    reading.label = label;
                    reading.celsius = static_cast<double>(tempC);
                    out->push_back(reading);
                }
            }
            shutdown();
        }

        FreeLibrary(nvml);
    }

    void ReadNvmeDrives(std::vector<TemperatureReading>* out)
    {
        for (int drive = 0; drive < 16; ++drive)
        {
            wchar_t path[32];
            swprintf_s(path, L"\\\\.\\PhysicalDrive%d", drive);
            HANDLE handle = CreateFileW(path, GENERIC_READ | GENERIC_WRITE,
                                        FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                        OPEN_EXISTING, 0, NULL);
            if (handle == INVALID_HANDLE_VALUE)
            {
                continue;
            }

            const ULONG logSize = 512;
            const ULONG bufferSize = sizeof(STORAGE_PROPERTY_QUERY) +
                                     sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA) + logSize;
            std::vector<BYTE> buffer(bufferSize, 0);

            STORAGE_PROPERTY_QUERY* query = reinterpret_cast<STORAGE_PROPERTY_QUERY*>(buffer.data());
            query->PropertyId = StorageDeviceProtocolSpecificProperty;
            query->QueryType = PropertyStandardQuery;

            STORAGE_PROTOCOL_SPECIFIC_DATA* protocol =
                reinterpret_cast<STORAGE_PROTOCOL_SPECIFIC_DATA*>(query->AdditionalParameters);
            protocol->ProtocolType = ProtocolTypeNvme;
            protocol->DataType = NVMeDataTypeLogPage;
            protocol->ProtocolDataRequestValue = 0x02; // SMART / Health Information log
            protocol->ProtocolDataRequestSubValue = 0;
            protocol->ProtocolDataOffset = sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA);
            protocol->ProtocolDataLength = logSize;

            DWORD returned = 0;
            BOOL ok = DeviceIoControl(handle, IOCTL_STORAGE_QUERY_PROPERTY,
                                      buffer.data(), bufferSize,
                                      buffer.data(), bufferSize, &returned, NULL);
            if (ok)
            {
                const BYTE* log = reinterpret_cast<const BYTE*>(protocol) + protocol->ProtocolDataOffset;
                // NVMe Health log: bytes 1-2 = Composite Temperature in Kelvin (LE)
                unsigned int kelvin = static_cast<unsigned int>(log[1]) |
                                      (static_cast<unsigned int>(log[2]) << 8);
                if (kelvin > 0)
                {
                    TemperatureReading reading;
                    wchar_t label[32];
                    swprintf_s(label, L"PhysicalDrive%d", drive);
                    reading.label = label;
                    reading.celsius = static_cast<double>(kelvin) - 273.15;
                    out->push_back(reading);
                }
            }

            CloseHandle(handle);
        }
    }

    void AppendTemperatureLines(const wchar_t* category,
                                const std::vector<TemperatureReading>& readings,
                                std::vector<std::wstring>* lines)
    {
        for (size_t i = 0; i < readings.size(); ++i)
        {
            wchar_t buffer[192];
            swprintf_s(buffer, L"%s %s: %.1f °C", category, readings[i].label.c_str(), readings[i].celsius);
            lines->push_back(buffer);
        }
    }

    // Read every sensor once and publish a compact tooltip string plus per-sensor
    // detail lines into the shared cache under the lock.
    void RefreshTemperatures()
    {
        std::vector<TemperatureReading> cpu, gpu, ssd;
        ReadAcpiThermalZones(&cpu);
        ReadNvidiaGpu(&gpu);
        ReadNvmeDrives(&ssd);

        std::wstring shortText;
        wchar_t buffer[32];
        if (!cpu.empty())
        {
            swprintf_s(buffer, L"CPU %.0f°", cpu[0].celsius);
            shortText += buffer;
        }
        if (!gpu.empty())
        {
            swprintf_s(buffer, L"%sGPU %.0f°", shortText.empty() ? L"" : L" ", gpu[0].celsius);
            shortText += buffer;
        }
        if (!ssd.empty())
        {
            swprintf_s(buffer, L"%sSSD %.0f°", shortText.empty() ? L"" : L" ", ssd[0].celsius);
            shortText += buffer;
        }

        std::vector<std::wstring> lines;
        AppendTemperatureLines(L"CPU", cpu, &lines);
        AppendTemperatureLines(L"GPU", gpu, &lines);
        AppendTemperatureLines(L"SSD", ssd, &lines);

        std::lock_guard<std::mutex> guard(g_temperatureMutex);
        g_temperatureShort.swap(shortText);
        g_temperatureLines.swap(lines);
    }

    void TemperatureThreadProc()
    {
        HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
        bool comInit = SUCCEEDED(hr);
        CoInitializeSecurity(NULL, -1, NULL, NULL, RPC_C_AUTHN_LEVEL_DEFAULT,
                             RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE, NULL);

        for (;;)
        {
            RefreshTemperatures();
            PostMessageW(g_trayWindow, WM_APP + 19, 0, 0);
            // Return idle pages (startup transients + the COM/NVML churn from this
            // read) to the OS so the tray app keeps a small working set. Trimmed
            // pages go to the standby list, so the low-level mouse hook only takes
            // cheap soft faults — well within its timeout budget.
            SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
            if (g_temperatureStopEvent == NULL ||
                WaitForSingleObject(g_temperatureStopEvent, kTemperatureIntervalMs) == WAIT_OBJECT_0)
            {
                break;
            }
        }

        if (comInit)
        {
            CoUninitialize();
        }
    }

    void StartTemperatureMonitor()
    {
        g_temperatureStopEvent = CreateEventW(NULL, TRUE, FALSE, NULL); // manual-reset
        g_temperatureThread = std::thread(TemperatureThreadProc);
    }

    void StopTemperatureMonitor()
    {
        if (g_temperatureStopEvent != NULL)
        {
            SetEvent(g_temperatureStopEvent);
        }
        if (g_temperatureThread.joinable())
        {
            g_temperatureThread.join();
        }
        if (g_temperatureStopEvent != NULL)
        {
            CloseHandle(g_temperatureStopEvent);
            g_temperatureStopEvent = NULL;
        }
    }

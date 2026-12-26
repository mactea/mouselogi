#pragma once
    // Sensors are read once at startup and then only while someone looks at the tray
    // icon. Connections stay open between reads and are released after a quiet spell.
    constexpr DWORD kTemperatureIntervalMs = 5000;
    constexpr DWORD kTemperatureReleaseMs = 30000;
    const UINT kTemperatureChanged = WM_APP + 19;
    std::mutex g_temperatureMutex;
    std::wstring g_temperatureShort;          // compact line for the tray tooltip
    std::vector<std::wstring> g_temperatureLines; // per-sensor detail lines for the menu
    HANDLE g_temperatureStopEvent = NULL;
    HANDLE g_temperatureRequest = NULL; // auto-reset, wakes the worker
    HANDLE g_temperatureReady = NULL;   // manual-reset, set when the cache is current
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

    using Microsoft::WRL::ComPtr;

    typedef int (*nvmlInit_t)(void);
    typedef int (*nvmlShutdown_t)(void);
    typedef int (*nvmlDeviceGetCount_t)(unsigned int*);
    typedef int (*nvmlDeviceGetHandleByIndex_t)(unsigned int, void**);
    typedef int (*nvmlDeviceGetTemperature_t)(void*, int, unsigned int*);
    typedef int (*nvmlDeviceGetName_t)(void*, char*, unsigned int);

    // Used only by the temperature thread.
    struct TemperatureSensors
    {
        ComPtr<IWbemServices> services;
        HMODULE nvml = NULL;
        nvmlShutdown_t shutdown = NULL;
        nvmlDeviceGetCount_t getCount = NULL;
        nvmlDeviceGetHandleByIndex_t getHandle = NULL;
        nvmlDeviceGetTemperature_t getTemp = NULL;
        nvmlDeviceGetName_t getName = NULL;
        std::vector<int> drives;
        bool isOpen = false;

        TemperatureSensors() = default;
        TemperatureSensors(const TemperatureSensors&) = delete;
        TemperatureSensors& operator=(const TemperatureSensors&) = delete;
        ~TemperatureSensors() { Close(); }

        void Open()
        {
            if (!isOpen)
            {
                isOpen = true;
                OpenNvml();
                for (int drive = 0; drive < 16; ++drive)
                {
                    drives.push_back(drive);
                }
            }
            if (!services)
            {
                OpenWmi(); // also reconnects after a failed query
            }
        }

        void Close()
        {
            services.Reset();
            if (shutdown)
            {
                shutdown();
            }
            shutdown = NULL;
            if (nvml)
            {
                FreeLibrary(nvml);
            }
            nvml = NULL;
            drives.clear();
            isOpen = false;
        }

    private:
        void OpenWmi()
        {
            ComPtr<IWbemLocator> locator;
            if (FAILED(CoCreateInstance(CLSID_WbemLocator, 0, CLSCTX_INPROC_SERVER,
                                        IID_IWbemLocator, reinterpret_cast<void**>(locator.GetAddressOf()))))
            {
                return;
            }
            if (FAILED(locator->ConnectServer(_bstr_t(L"ROOT\\WMI"), NULL, NULL, NULL,
                                              0, NULL, NULL, services.GetAddressOf())))
            {
                return;
            }
            CoSetProxyBlanket(services.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL,
                              RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);
        }

        void OpenNvml()
        {
            nvml = LoadLibraryW(L"nvml.dll");
            if (nvml == NULL)
            {
                nvml = LoadLibraryW(L"C:\\Program Files\\NVIDIA Corporation\\NVSMI\\nvml.dll");
            }
            if (nvml == NULL)
            {
                return;
            }

            nvmlInit_t init = reinterpret_cast<nvmlInit_t>(GetProcAddress(nvml, "nvmlInit_v2"));
            nvmlShutdown_t stop = reinterpret_cast<nvmlShutdown_t>(GetProcAddress(nvml, "nvmlShutdown"));
            getCount = reinterpret_cast<nvmlDeviceGetCount_t>(GetProcAddress(nvml, "nvmlDeviceGetCount_v2"));
            getHandle = reinterpret_cast<nvmlDeviceGetHandleByIndex_t>(GetProcAddress(nvml, "nvmlDeviceGetHandleByIndex_v2"));
            getTemp = reinterpret_cast<nvmlDeviceGetTemperature_t>(GetProcAddress(nvml, "nvmlDeviceGetTemperature"));
            getName = reinterpret_cast<nvmlDeviceGetName_t>(GetProcAddress(nvml, "nvmlDeviceGetName"));
            // A non-null shutdown marks NVML as initialized.
            if (init && stop && getCount && getHandle && getTemp && init() == 0)
            {
                shutdown = stop;
            }
        }
    };

    void ReadAcpiThermalZones(TemperatureSensors& sensors, std::vector<TemperatureReading>* out)
    {
        if (!sensors.services)
        {
            return;
        }

        IEnumWbemClassObject* enumerator = NULL;
        HRESULT result = WBEM_S_FALSE;
        if (SUCCEEDED(sensors.services->ExecQuery(
                _bstr_t(L"WQL"),
                _bstr_t(L"SELECT InstanceName, CurrentTemperature FROM MSAcpi_ThermalZoneTemperature"),
                WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, NULL, &enumerator)) &&
            enumerator != NULL)
        {
            for (;;)
            {
                IWbemClassObject* obj = NULL;
                ULONG returned = 0;
                // Bounded, so an unresponsive WMI service cannot hang shutdown.
                result = enumerator->Next(2000, 1, &obj, &returned);
                if (result != S_OK || returned == 0)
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
        else
        {
            result = E_FAIL;
        }
        if (FAILED(result))
        {
            sensors.services.Reset();
        }
    }

    void ReadNvidiaGpu(TemperatureSensors& sensors, std::vector<TemperatureReading>* out)
    {
        if (!sensors.shutdown)
        {
            return;
        }

        unsigned int count = 0;
        if (sensors.getCount(&count) == 0)
        {
            for (unsigned int i = 0; i < count; ++i)
            {
                void* device = NULL;
                if (sensors.getHandle(i, &device) != 0)
                {
                    continue;
                }

                unsigned int tempC = 0;
                if (sensors.getTemp(device, 0 /*NVML_TEMPERATURE_GPU*/, &tempC) != 0)
                {
                    continue;
                }

                std::wstring label = L"GPU";
                char nameBuf[96] = {};
                if (sensors.getName && sensors.getName(device, nameBuf, sizeof(nameBuf)) == 0)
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
    }

    void ReadNvmeDrives(TemperatureSensors& sensors, std::vector<TemperatureReading>* out)
    {
        std::vector<int> found;
        for (int drive : sensors.drives)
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
                    found.push_back(drive);
                }
            }

            CloseHandle(handle);
        }
        // Skip absent and non-NVMe drives until the sensors are reopened.
        sensors.drives.swap(found);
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
    // Returns whether the tooltip text changed.
    bool RefreshTemperatures(TemperatureSensors& sensors)
    {
        sensors.Open();
        std::vector<TemperatureReading> cpu, gpu, ssd;
        ReadAcpiThermalZones(sensors, &cpu);
        ReadNvidiaGpu(sensors, &gpu);
        ReadNvmeDrives(sensors, &ssd);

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
        return g_temperatureShort != shortText;
    }

    void TemperatureThreadProc()
    {
        HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
        bool comInit = SUCCEEDED(hr);
        CoInitializeSecurity(NULL, -1, NULL, NULL, RPC_C_AUTHN_LEVEL_DEFAULT,
                             RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE, NULL);

        {
            TemperatureSensors sensors; // released before CoUninitialize
            HANDLE waits[] = { g_temperatureStopEvent, g_temperatureRequest };
            DWORD result = WAIT_OBJECT_0 + 1;
            while (result == WAIT_OBJECT_0 + 1)
            {
                if (RefreshTemperatures(sensors))
                {
                    PostMessageW(g_trayWindow, kTemperatureChanged, 0, 0);
                }
                SetEvent(g_temperatureReady);
                result = WaitForMultipleObjects(2, waits, FALSE, kTemperatureReleaseMs);
                if (result == WAIT_TIMEOUT)
                {
                    sensors.Close();
                    result = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                }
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
        g_temperatureRequest = CreateEventW(NULL, FALSE, FALSE, NULL);
        g_temperatureReady = CreateEventW(NULL, TRUE, FALSE, NULL);
        if (g_temperatureStopEvent && g_temperatureRequest && g_temperatureReady)
        {
            g_temperatureThread = std::thread(TemperatureThreadProc);
        }
    }

    // UI thread only. Cheap enough to call on every mouse move over the tray icon.
    void RequestTemperatures()
    {
        static ULONGLONG last = 0;
        const ULONGLONG now = GetTickCount64();
        if (!g_temperatureThread.joinable() || (last != 0 && now - last < kTemperatureIntervalMs))
        {
            return;
        }
        last = now;
        ResetEvent(g_temperatureReady);
        SetEvent(g_temperatureRequest);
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
        for (HANDLE* event : { &g_temperatureStopEvent, &g_temperatureRequest, &g_temperatureReady })
        {
            if (*event != NULL)
            {
                CloseHandle(*event);
                *event = NULL;
            }
        }
    }

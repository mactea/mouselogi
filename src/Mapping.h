#pragma once
// Binding IDs reserve 0..6 for the Windows mouse buttons and 65536+ for Logitech CIDs.
    enum Trigger
    {
        TriggerXButton1 = 0,
        TriggerXButton2,
        TriggerMButton,
        TriggerWheelUp,
        TriggerWheelDown,
        TriggerWheelLeft,
        TriggerWheelRight,
        TriggerSidePair,
        TriggerCount
    };

    struct Shortcut
    {
        std::vector<WORD> modifiers;
        std::vector<WORD> keys;
        std::vector<INPUT> inputs;
        std::string label;
        bool toggleNotes = false;
        bool empty() const { return !toggleNotes && inputs.empty(); }
    };
    std::string Trim(const std::string& value)
    {
        size_t start = 0;
        while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start])) != 0)
        {
            ++start;
        }

        size_t end = value.size();
        while (end > start && std::isspace(static_cast<unsigned char>(value[end - 1])) != 0)
        {
            --end;
        }

        return value.substr(start, end - start);
    }

    std::string NormalizeSectionName(const std::string& value)
    {
        std::string result;
        for (size_t i = 0; i < value.size(); ++i)
        {
            unsigned char ch = static_cast<unsigned char>(value[i]);
            if (std::isspace(ch) != 0 || ch == '-' || ch == '_')
            {
                continue;
            }
            result.push_back(static_cast<char>(std::toupper(ch)));
        }
        return result;
    }

    std::string NormalizeDeviceId(const std::string& value)
    {
        std::string upperValue(value);
        for (size_t i = 0; i < upperValue.size(); ++i)
        {
            upperValue[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(upperValue[i])));
        }

        size_t devIndex = upperValue.find("DEV");
        if (devIndex != std::string::npos)
        {
            std::string fromDev;
            for (size_t i = devIndex + 3; i < upperValue.size(); ++i)
            {
                unsigned char ch = static_cast<unsigned char>(upperValue[i]);
                if (std::isxdigit(ch) != 0)
                {
                    fromDev.push_back(static_cast<char>(ch));
                    if (fromDev.size() == 12)
                    {
                        return fromDev;
                    }
                }
                else if (!fromDev.empty())
                {
                    fromDev.clear();
                }
            }
        }

        std::string result;
        for (size_t i = 0; i < upperValue.size(); ++i)
        {
            unsigned char ch = static_cast<unsigned char>(upperValue[i]);
            if (std::isxdigit(ch) == 0)
            {
                continue;
            }
            result.push_back(static_cast<char>(ch));
        }

        if (result.size() > 12)
        {
            result = result.substr(result.size() - 12);
        }
        return result;
    }

    bool IsGlobalSectionName(const std::string& name)
    {
        std::string normalized = NormalizeSectionName(name);
        return normalized == "GLOBAL" || normalized == "DEFAULT" || normalized == "ALL";
    }

    bool TryParseDeviceSectionId(const std::string& sectionName, std::string* deviceId)
    {
        std::string name = Trim(sectionName);
        if (name.empty() || IsGlobalSectionName(name))
        {
            return false;
        }

        std::string target = name;
        size_t separator = name.find_first_of(":=");
        if (separator != std::string::npos)
        {
            std::string prefix = NormalizeSectionName(name.substr(0, separator));
            if (prefix == "MOUSE" || prefix == "DEVICE" || prefix == "ID")
            {
                target = name.substr(separator + 1);
            }
        }
        else
        {
            size_t firstSpace = name.find_first_of(" \t");
            if (firstSpace != std::string::npos)
            {
                std::string prefix = NormalizeSectionName(name.substr(0, firstSpace));
                if (prefix == "MOUSE" || prefix == "DEVICE" || prefix == "ID")
                {
                    target = name.substr(firstSpace + 1);
                }
            }
        }

        if (target.find_first_not_of("abcdefABCDEF0123456789-: \t_")!=target.npos) return false;
        std::string normalized = NormalizeDeviceId(target);
        if (normalized.size() < 6)
        {
            return false;
        }

        *deviceId = normalized;
        return true;
    }

    bool TryParseSectionHeader(const std::string& line, std::string* sectionName)
    {
        if (line.size() < 2 || line[0] != '[' || line[line.size() - 1] != ']')
        {
            return false;
        }

        *sectionName = Trim(line.substr(1, line.size() - 2));
        return true;
    }

    std::string NormalizeToken(const std::string& value)
    {
        std::string result;
        for (size_t i = 0; i < value.size(); ++i)
        {
            unsigned char ch = static_cast<unsigned char>(value[i]);
            if (std::isspace(ch) != 0 || ch == '-' || ch == '_')
            {
                continue;
            }
            result.push_back(static_cast<char>(std::toupper(ch)));
        }
        return result;
    }

    std::vector<std::string> SplitShortcut(const std::string& text)
    {
        std::vector<std::string> parts;
        size_t start = 0;
        while (start <= text.size())
        {
            size_t pos = text.find('+', start);
            if (pos == std::string::npos)
            {
                parts.push_back(Trim(text.substr(start)));
                break;
            }

            parts.push_back(Trim(text.substr(start, pos - start)));
            start = pos + 1;
        }
        return parts;
    }

    bool TryParseTrigger(const std::string& text, Trigger* trigger)
    {
        const std::string token = NormalizeToken(text);

        if (token=="XBUTTON1+XBUTTON2" || token=="XBUTTON2+XBUTTON1" || token=="X1+X2" || token=="X2+X1") {
            *trigger=TriggerSidePair;
            return true;
        }
        if (token == "X1" || token == "XBUTTON1" || token == "BACK" || token == "THUMBBACK")
        {
            *trigger = TriggerXButton1;
            return true;
        }
        if (token == "X2" || token == "XBUTTON2" || token == "FORWARD" || token == "THUMBFORWARD")
        {
            *trigger = TriggerXButton2;
            return true;
        }
        if (token == "MBUTTON" || token == "MIDDLE" || token == "MIDDLEBUTTON")
        {
            *trigger = TriggerMButton;
            return true;
        }
        if (token == "WHEELUP")
        {
            *trigger = TriggerWheelUp;
            return true;
        }
        if (token == "WHEELDOWN")
        {
            *trigger = TriggerWheelDown;
            return true;
        }
        if (token == "WHEELLEFT" || token == "HWHEELLEFT")
        {
            *trigger = TriggerWheelLeft;
            return true;
        }
        if (token == "WHEELRIGHT" || token == "HWHEELRIGHT")
        {
            *trigger = TriggerWheelRight;
            return true;
        }

        return false;
    }

    bool TryParseHexUshort(const std::string& token, USHORT* value)
    {
        if (token.empty() || token.size() > 4)
        {
            return false;
        }

        unsigned int parsed = 0;
        for (size_t i = 0; i < token.size(); ++i)
        {
            char ch = token[i];
            unsigned int nibble = 0;
            if (ch >= '0' && ch <= '9')
            {
                nibble = static_cast<unsigned int>(ch - '0');
            }
            else if (ch >= 'A' && ch <= 'F')
            {
                nibble = static_cast<unsigned int>(ch - 'A' + 10);
            }
            else
            {
                return false;
            }
            parsed = (parsed << 4) | nibble;
        }

        *value = static_cast<USHORT>(parsed);
        return true;
    }

    bool TryParseHidppCid(const std::string& text, USHORT* cid)
    {
        std::string token = NormalizeToken(text);

        if (token == "LOGIBACK")
        {
            *cid = 0x0053;
            return true;
        }
        if (token == "LOGIFORWARD")
        {
            *cid = 0x0056;
            return true;
        }
        if (token == "LOGIGESTURE" || token == "GESTURE")
        {
            *cid = 0x00C3;
            return true;
        }

        const char* prefixes[] = { "CID", "HID", "LOGI", "C" };
        for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); ++i)
        {
            const std::string prefix(prefixes[i]);
            if (token.rfind(prefix, 0) == 0)
            {
                return TryParseHexUshort(token.substr(prefix.size()), cid);
            }
        }

        return false;
    }

    bool TryParseModifier(const std::string& token, WORD* key)
    {
        if (token == "CTRL" || token == "CONTROL")
        {
            *key = VK_CONTROL;
            return true;
        }
        if (token == "SHIFT")
        {
            *key = VK_SHIFT;
            return true;
        }
        if (token == "ALT" || token == "MENU")
        {
            *key = VK_MENU;
            return true;
        }
        if (token == "RIGHTALT" || token == "RALT" || token == "ALTGR")
        {
            *key = VK_RMENU;
            return true;
        }
        if (token == "LEFTALT" || token == "LALT")
        {
            *key = VK_LMENU;
            return true;
        }
        if (token == "WIN" || token == "WINDOWS" || token == "CMD" || token == "COMMAND")
        {
            *key = VK_LWIN;
            return true;
        }
        return false;
    }

    bool TryNamedKey(const std::string& token, WORD* key)
    {
        struct NamedKey
        {
            const char* name;
            WORD key;
        };

        static const NamedKey keys[] = {
            {"BACKSPACE", VK_BACK},
            {"BACK", VK_BACK},
            {"TAB", VK_TAB},
            {"ENTER", VK_RETURN},
            {"RETURN", VK_RETURN},
            {"ESC", VK_ESCAPE},
            {"ESCAPE", VK_ESCAPE},
            {"SPACE", VK_SPACE},
            {"PAGEUP", VK_PRIOR},
            {"PGUP", VK_PRIOR},
            {"PAGEDOWN", VK_NEXT},
            {"PGDN", VK_NEXT},
            {"END", VK_END},
            {"HOME", VK_HOME},
            {"LEFT", VK_LEFT},
            {"UP", VK_UP},
            {"RIGHT", VK_RIGHT},
            {"DOWN", VK_DOWN},
            {"INSERT", VK_INSERT},
            {"INS", VK_INSERT},
            {"DELETE", VK_DELETE},
            {"DEL", VK_DELETE},
            {"PLUS", VK_OEM_PLUS},
            {"MINUS", VK_OEM_MINUS},
            {"COMMA", VK_OEM_COMMA},
            {"PERIOD", VK_OEM_PERIOD},
            {"SLASH", VK_OEM_2},
            {"SEMICOLON", VK_OEM_1},
            {"QUOTE", VK_OEM_7},
            {"BACKTICK", VK_OEM_3},
            {"LBRACKET", VK_OEM_4},
            {"RBRACKET", VK_OEM_6},
            {"BACKSLASH", VK_OEM_5},
        };

        for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i)
        {
            if (token == keys[i].name)
            {
                *key = keys[i].key;
                return true;
            }
        }
        return false;
    }

    bool TryParseKey(const std::string& token, WORD* key)
    {
        if (token.size() == 1)
        {
            char ch = token[0];
            if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9'))
            {
                *key = static_cast<WORD>(ch);
                return true;
            }
        }

        if (token.size() >= 2 && token[0] == 'F')
        {
            int value = 0;
            for (size_t i = 1; i < token.size(); ++i)
            {
                if (token[i] < '0' || token[i] > '9')
                {
                    value = 0;
                    break;
                }
                if (value > 24) return false;
                value = (value * 10) + (token[i] - '0');
            }

            if (value >= 1 && value <= 24)
            {
                *key = static_cast<WORD>(VK_F1 + value - 1);
                return true;
            }
        }

        return TryNamedKey(token, key);
    }

    void AddUnique(std::vector<WORD>* keys, WORD key)
    {
        if (std::find(keys->begin(), keys->end(), key) == keys->end())
        {
            keys->push_back(key);
        }
    }

    bool IsExtendedKey(WORD key)
    {
        switch (key)
        {
            case VK_PRIOR:
            case VK_NEXT:
            case VK_END:
            case VK_HOME:
            case VK_LEFT:
            case VK_UP:
            case VK_RIGHT:
            case VK_DOWN:
            case VK_INSERT:
            case VK_DELETE:
            case VK_LWIN:
            case VK_RWIN:
            case VK_RMENU:
            case VK_RCONTROL:
                return true;
            default:
                return false;
        }
    }

    void AddKeyInput(std::vector<INPUT>* inputs, WORD key, bool keyUp)
    {
        INPUT input = {};
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = key;
        input.ki.dwFlags = (keyUp ? KEYEVENTF_KEYUP : 0) | (IsExtendedKey(key) ? KEYEVENTF_EXTENDEDKEY : 0);
        inputs->push_back(input);
    }

    bool TryParseShortcut(const std::string& text, Shortcut* shortcut)
    {
        Shortcut parsed;
        if (NormalizeToken(text) == "TOGGLENOTES")
        {
            parsed.label = "ToggleNotes";
            parsed.toggleNotes = true;
            *shortcut = std::move(parsed);
            return true;
        }
        Trigger wheel;
        if (TryParseTrigger(text, &wheel) && wheel >= TriggerWheelUp && wheel <= TriggerWheelRight)
        {
            const bool positive = wheel == TriggerWheelUp || wheel == TriggerWheelRight;
            INPUT input = {};
            input.type = INPUT_MOUSE;
            input.mi.dwFlags = wheel <= TriggerWheelDown ? MOUSEEVENTF_WHEEL : MOUSEEVENTF_HWHEEL;
            input.mi.mouseData = static_cast<DWORD>(positive ? WHEEL_DELTA : -WHEEL_DELTA);
            parsed.inputs.push_back(input);
            parsed.label = Trim(text);
            *shortcut = std::move(parsed);
            return true;
        }

        std::vector<std::string> parts = SplitShortcut(text);

        for (size_t i = 0; i < parts.size(); ++i)
        {
            const std::string token = NormalizeToken(parts[i]);
            if (token.empty())
            {
                return false;
            }

            WORD key = 0;
            if (TryParseModifier(token, &key))
            {
                AddUnique(&parsed.modifiers, key);
                continue;
            }

            if (TryParseKey(token, &key))
            {
                parsed.keys.push_back(key);
                continue;
            }

            return false;
        }

        if (parsed.modifiers.empty() && parsed.keys.empty())
        {
            return false;
        }

        if (parsed.keys.size() + parsed.modifiers.size() > 16) return false;
        parsed.label = Trim(text);
        for (WORD key : parsed.modifiers) AddKeyInput(&parsed.inputs, key, false);
        for (WORD key : parsed.keys) AddKeyInput(&parsed.inputs, key, false);
        for (auto it=parsed.keys.rbegin(); it!=parsed.keys.rend(); ++it) AddKeyInput(&parsed.inputs,*it,true);
        for (auto it=parsed.modifiers.rbegin(); it!=parsed.modifiers.rend(); ++it) AddKeyInput(&parsed.inputs,*it,true);
        *shortcut = std::move(parsed);
        return true;
    }


    constexpr int mediaBase = 0x20000;
    constexpr int cidBase = 65536;
    enum Action { Tap, Hold, DoubleTap, MoveLeft, MoveRight, MoveUp, MoveDown, ActionCount };
    const char* const actionNames[] = {"","Hold","Double","Left","Right","Up","Down"};
    const char* const buttonNames[] = {"XButton1","XButton2","MButton","WheelUp","WheelDown","WheelLeft","WheelRight","XButton1+XButton2"};
    using Bindings = std::array<Shortcut,ActionCount>;
    using Profile = std::map<int,Bindings>;
    struct Rule {
        std::string device, app;
        int button;
        Action action;
        Shortcut shortcut;
        size_t start, length;
    };
    struct Config {
        std::string bytes;
        std::vector<Rule> rules;
        std::vector<std::string> ids;
        bool hasCid=false, hasApps=false, hasMedia=false;
        Profile For(const std::string& device, const std::string& app) const
        {
            Profile result;
            // Application overrides are applied after the base rules, independent of file position.
            for (bool specific : {false,true}) {
                if (specific && app.empty()) break;
                for (const auto& rule:rules) {
                    if (specific ? rule.app!=app : !rule.app.empty()) continue;
                    if (!rule.device.empty() && rule.device!=device) continue;
                    result[rule.button][rule.action]=rule.shortcut;
                }
            }
            for (auto it=result.begin(); it!=result.end();) {
                if (std::none_of(it->second.begin(),it->second.end(),[](const Shortcut& s){return !s.empty();}))
                    it=result.erase(it);
                else ++it;
            }
            return result;
        }
    };

    bool ParseButton(std::string name, int& button, Action& action)
    {
        size_t dot=name.find('.');
        action=Tap;
        if (dot!=name.npos) {
            auto suffix=NormalizeToken(name.substr(dot+1));
            int i=1;
            while (i<ActionCount && NormalizeToken(actionNames[i])!=suffix) ++i;
            if (i==ActionCount) return false;
            action=static_cast<Action>(i);
            name.resize(dot);
        }
        Trigger trigger;
        USHORT cid;
        if (TryParseTrigger(name,&trigger)) {
            button=trigger;
            return trigger<TriggerWheelUp || action==Tap;
        }
        auto token=NormalizeToken(name);
        if (token.find("MEDIA")==0) {
            if (!TryParseHexUshort(token.substr(5),&cid) || !cid) return false;
            button=mediaBase+cid;
            return true;
        }
        if (!TryParseHidppCid(name,&cid) || !cid) return false;
        button=cidBase+cid;
        return true;
    }

    bool ParseConfig(const std::string& bytes, Config& out, std::wstring& error)
    {
        Config candidate;
        candidate.bytes=bytes;
        std::string device,app;
        size_t lineNumber=0, pos=bytes.compare(0,3,"\xEF\xBB\xBF")==0 ? 3 : 0;
        while (pos<bytes.size()) {
            auto start=pos, end=bytes.find_first_of("\r\n",pos);
            auto line=Trim(bytes.substr(pos,end-pos));
            pos=end==bytes.npos ? bytes.size() : end+1;
            if (pos<bytes.size() && bytes[end]=='\r' && bytes[pos]=='\n') ++pos;
            ++lineNumber;
            if (line.empty() || line[0]=='#' || line[0]==';') continue;
            const auto fail=[&](const wchar_t* why){
                error=L"配置第 "+std::to_wstring(lineNumber)+L" 行"+why;
                return false;
            };
            std::string section;
            if (TryParseSectionHeader(line,&section)) {
                app.clear();
                device.clear();
                if (IsGlobalSectionName(section)) continue;
                if (config_file::Upper(section).find("APP:")==0) {
                    app=config_file::Upper(Trim(section.substr(4)));
                    if (app.size()<5 || app.substr(app.size()-4)!=".EXE" || app.find_first_of("\\/[]:")!=app.npos)
                        return fail(L"需要应用名称，例如 chrome.exe");
                    candidate.hasApps=true;
                } else if (!TryParseDeviceSectionId(section,&device))
                    return fail(L"的分组名称无法识别");
                continue;
            }
            auto eq=line.find('=');
            Rule rule{device,app,0,Tap,{},start,(end==bytes.npos?bytes.size():end)-start};
            if (eq==line.npos || !ParseButton(line.substr(0,eq),rule.button,rule.action))
                return fail(L"的鼠标按键无法识别");
            auto rhs=Trim(line.substr(eq+1));
            if (NormalizeToken(rhs)!="OFF" && !TryParseShortcut(rhs,&rule.shortcut))
                return fail(L"的快捷键无法识别");
            if (rule.button>=mediaBase) candidate.hasMedia=true;
            else if (rule.button>=cidBase) candidate.hasCid=true;
            if (!device.empty() && std::find(candidate.ids.begin(),candidate.ids.end(),device)==candidate.ids.end())
                candidate.ids.push_back(device);
            candidate.rules.push_back(std::move(rule));
        }
        out=std::move(candidate);
        error.clear();
        return true;
    }

    std::string EditRule(const Config& cfg, const std::string& section, const std::string& name, const std::string& value)
    {
        std::string bytes=cfg.bytes;
        const std::string entry=name+" = "+value;
        std::string device,app;
        if (section.find("app:")==0) app=config_file::Upper(section.substr(4));
        else if (section.find("mouse:")==0) device=section.substr(6);
        int button=0;
        Action action=Tap;
        if (!ParseButton(name,button,action)) return bytes;
        for (auto it=cfg.rules.rbegin();it!=cfg.rules.rend();++it)
            if (it->device==device && it->app==app && it->button==button && it->action==action)
                return bytes.replace(it->start,it->length,entry);
        auto nl=bytes.find("\r\n")==bytes.npos ? "\n" : "\r\n";
        return bytes+nl+"["+section+"]"+nl+entry+nl;
    }

    std::set<USHORT> Cids(const Profile& profile)
    {
        std::set<USHORT> result;
        for (auto& entry:profile)
            if (entry.first>=cidBase && entry.first<mediaBase) result.insert(static_cast<USHORT>(entry.first-cidBase));
        return result;
    }

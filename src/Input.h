#pragma once
    constexpr UINT_PTR kClickTimer=21;
    constexpr UINT kLearned=WM_APP+7;
    constexpr UINT_PTR kLearnTimeout=28;
    // Guards the profiles and press state below, which the UI and input threads share.
    // Recursive because SendInput can re-enter the hook on the same thread.
    std::recursive_mutex g_inputMutex;
    std::atomic<bool> g_learning{false};
    bool g_learnedDown[3]={};
    std::atomic<HWND> g_settings{nullptr};

    bool Learn(int button, unsigned source=0)
    {
        if (!g_learning || !g_settings || GetForegroundWindow()!=g_settings) return false;
        if (!g_learning.exchange(false)) return false;
        if (PostMessageW(g_settings,kLearned,button,source)) return true;
        g_learning=true;
        return false;
    }
    using ButtonId=std::pair<unsigned,int>;
    struct PendingPress {
        POINT origin{};
        ULONGLONG start=0, due=0;
        bool second=false, handled=false;
    };
    std::map<ButtonId,PendingPress> g_pending;
    bool g_suppressed[3]={};
    bool g_sideDown[2]={};
    bool g_paired=false;
    int g_wheel[2]={};
    Profile g_standard;
    std::map<unsigned,Profile> g_devices;
    std::atomic<bool> g_paused{false};
    const UINT kSendError=WM_APP+5;
    std::atomic<bool> g_errorPosted{false};

    // SendInput can accept only a prefix. Release precisely the keys left down by it.
    bool SendShortcut(const Shortcut& shortcut)
    {
        if (shortcut.toggleNotes) return PostMessageW(g_trayWindow,WM_COMMAND,kToggleNotes,0)!=FALSE;
        if (shortcut.empty()) return false;
        UINT count=static_cast<UINT>(shortcut.inputs.size());
        auto data=const_cast<INPUT*>(shortcut.inputs.data());
        UINT sent=SendInput(count,data,sizeof(INPUT));
        if (sent!=count && !g_errorPosted)
            g_errorPosted=PostMessageW(g_trayWindow,kSendError,0,0)!=FALSE;
        if (sent && sent<count) {
            UINT pending=(std::min)(sent,count-sent);
            SendInput(pending,data+count-pending,sizeof(INPUT));
        }
        return sent!=0;
    }

    int WheelSteps(int& partial,int delta)
    {
        if ((delta>0 && partial<0) || (delta<0 && partial>0)) partial=0;
        partial+=delta;
        int count=abs(partial/WHEEL_DELTA);
        partial%=WHEEL_DELTA;
        return count;
    }

    const Bindings* Lookup(ButtonId key)
    {
        const Profile* profile=&g_standard;
        if (key.first) {
            auto device=g_devices.find(key.first);
            if (device==g_devices.end()) return nullptr;
            profile=&device->second;
        }
        auto it=profile->find(key.second);
        return it==profile->end()? nullptr : &it->second;
    }

    void ClearPresses()
    {
        // A timer left running finds nothing pending and stops itself.
        std::lock_guard<std::recursive_mutex> lock(g_inputMutex);
        g_pending.clear();
        g_sideDown[0]=g_sideDown[1]=g_paired=false;
        g_wheel[0]=g_wheel[1]=0;
    }

    Action Direction(POINT from,POINT to)
    {
        LONG x=to.x-from.x,y=to.y-from.y;
        if ((std::max)(abs(x),abs(y))<45) return Tap;
        if (abs(x)>abs(y)) return x<0?MoveLeft:MoveRight;
        return y<0?MoveUp:MoveDown;
    }

    void ProcessTimers()
    {
        ULONGLONG now=GetTickCount64(), next=0;
        for (auto it=g_pending.begin();it!=g_pending.end();) {
            auto& press=it->second;
            auto* b=Lookup(it->first);
            if (!b) { it=g_pending.erase(it); continue; }
            if (press.due && now>=press.due) {
                SendShortcut((*b)[Tap]);
                it=g_pending.erase(it);
                continue;
            }
            ULONGLONG due=press.due;
            if (!due && !press.handled && !(*b)[Hold].empty()) {
                due=press.start+500;
                if (now>=due) {
                    POINT current{};
                    GetCursorPos(&current);
                    auto dir=Direction(press.origin,current);
                    if (dir==Tap || (*b)[dir].empty()) {
                        SendShortcut((*b)[Hold]);
                        press.handled=true;
                    }
                    due=0;
                }
            }
            if (due && (!next || due<next)) next=due;
            ++it;
        }
        KillTimer(g_inputWindow,kClickTimer);
        if (next) SetTimer(g_inputWindow,kClickTimer,(std::max)(1u,static_cast<UINT>(hid_io::Remaining(next,now))),nullptr);
    }

    bool HandleButton(ButtonId key,bool up,POINT pt)
    {
        if (g_paused) return false;
        bool pairEnabled=!key.first && key.second<=TriggerXButton2 && g_standard.count(TriggerSidePair);
        if (pairEnabled) {
            int side=key.second;
            g_sideDown[side]=!up;
            if (!up && g_sideDown[1-side]) {
                g_pending.erase({0,1-side});
                g_paired=true;
                SendShortcut(g_standard.at(TriggerSidePair)[Tap]);
                return true;
            }
            if (up && g_paired) {
                if (!g_sideDown[1-side]) g_paired=false;
                return true;
            }
        }
        auto* bindings=Lookup(key);
        if (!bindings) return pairEnabled;
        auto& b=*bindings;
        bool delayed=pairEnabled || std::any_of(b.begin()+1,b.end(),[](const Shortcut& s){return !s.empty();});
        if (!delayed) return up || SendShortcut(b[Tap]);
        auto now=GetTickCount64();
        auto it=g_pending.find(key);
        if (!up) {
            bool second=it!=g_pending.end() && it->second.due && now<=it->second.due;
            if (!second && it!=g_pending.end() && it->second.due) SendShortcut(b[Tap]);
            g_pending[key]={pt,now,0,second,false};
        } else if (it!=g_pending.end() && !it->second.due) {
            auto& press=it->second;
            auto dir=Direction(press.origin,pt);
            if (!press.handled) {
                if (dir!=Tap && !b[dir].empty()) SendShortcut(b[dir]);
                else if (now-press.start>=500 && !b[Hold].empty()) SendShortcut(b[Hold]);
                else if (press.second) SendShortcut(b[DoubleTap]);
                else if (!b[DoubleTap].empty()) press.due=now+300;
                else SendShortcut(b[Tap]);
            }
            if (!press.due) g_pending.erase(it);
        }
        ProcessTimers();
        return true;
    }

    bool TryMessageToTrigger(WPARAM message, const MSLLHOOKSTRUCT* data, Trigger* trigger, bool* isRelease)
    {
        *isRelease = false;

        switch (message)
        {
            case WM_MBUTTONDOWN:
                *trigger = TriggerMButton;
                return true;
            case WM_MBUTTONUP:
                *trigger = TriggerMButton;
                *isRelease = true;
                return true;
            case WM_XBUTTONDOWN:
            case WM_XBUTTONUP:
            {
                WORD xButton = HIWORD(data->mouseData);
                if (xButton == XBUTTON1)
                {
                    *trigger = TriggerXButton1;
                }
                else if (xButton == XBUTTON2)
                {
                    *trigger = TriggerXButton2;
                }
                else
                {
                    return false;
                }

                *isRelease = (message == WM_XBUTTONUP);
                return true;
            }
            case WM_MOUSEWHEEL:
            {
                SHORT delta = static_cast<SHORT>(HIWORD(data->mouseData));
                *trigger = delta > 0 ? TriggerWheelUp : TriggerWheelDown;
                return true;
            }
            case WM_MOUSEHWHEEL:
            {
                SHORT delta = static_cast<SHORT>(HIWORD(data->mouseData));
                *trigger = delta > 0 ? TriggerWheelRight : TriggerWheelLeft;
                return true;
            }
            default:
                return false;
        }
    }


    LRESULT CALLBACK MouseHookProc(int code,WPARAM message,LPARAM param)
    {
        if (code==HC_ACTION && message!=WM_MOUSEMOVE) {
            const auto* mouse=reinterpret_cast<const MSLLHOOKSTRUCT*>(param);
            Trigger trigger;
            bool up=false;
            if (!(mouse->flags&LLMHF_INJECTED) && TryMessageToTrigger(message,mouse,&trigger,&up)) {
                std::lock_guard<std::recursive_mutex> lock(g_inputMutex);
                if (trigger<TriggerWheelUp && up && g_learnedDown[trigger]) {
                    g_learnedDown[trigger]=false;
                    return 1;
                }
                if (!up && Learn(trigger)) {
                    if (trigger<TriggerWheelUp) g_learnedDown[trigger]=true;
                    return 1;
                }
                if (trigger<TriggerWheelUp) {
                    if (up) {
                        if (g_suppressed[trigger]) {
                            g_suppressed[trigger]=false;
                            HandleButton({0,trigger},true,mouse->pt);
                            return 1;
                        }
                    } else if (HandleButton({0,trigger},false,mouse->pt)) {
                        g_suppressed[trigger]=true;
                        return 1;
                    }
                } else if (!g_paused) {
                    auto* b=Lookup({0,trigger});
                    int delta=static_cast<SHORT>(HIWORD(mouse->mouseData));
                    int& partial=g_wheel[message==WM_MOUSEHWHEEL ? 1 : 0];
                    if (!b || !delta) partial=0;
                    else {
                        int steps=WheelSteps(partial,delta);
                        if (steps==0) return 1;
                        for (int i=0;i<steps;++i) {
                            if (!SendShortcut((*b)[Tap])) {
                                if (i==0) return CallNextHookEx(g_hook,code,message,param);
                                break;
                            }
                        }
                        return 1;
                    }
                }
            }
        }
        return CallNextHookEx(g_hook,code,message,param);
    }

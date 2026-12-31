// Checks on a real device whether MouseLogi can hook mouse buttons and send shortcuts system-wide.
#include <chrono>
#include <cstdint>
#include <dlfcn.h>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>
#include <multimodalinput/oh_input_manager.h>
#include "napi/native_api.h"

namespace {
constexpr int32_t kUnsupported = 801;
constexpr int32_t kParameterError = 401;
constexpr int32_t kAuthorizing = 3900005;
constexpr int32_t kAlreadyAuthorized = 3900007;
constexpr int32_t kStatusAuthorized = 2;

// The hook arrived in API 26.1.0. It is resolved at run time so the app also builds with older SDKs.
constexpr int32_t kEventMouse = 1;
constexpr int32_t kEventAxis = 3;
constexpr uint64_t kMask = (1ULL << kEventMouse) | (1ULL << kEventAxis);
using OnEventFn = const void* (*)(void* handler, const void* event);
using OnDisabledFn = void (*)(void* handler);

void* Symbol(const char* name)
{
    static void* lib = dlopen("libohinput.so", RTLD_NOW);
    return lib ? dlsym(lib, name) : nullptr;
}

struct HookApi {
    int32_t (*create)(uint64_t, OnEventFn, OnDisabledFn, void**);
    int32_t (*enable)(void*, bool);
    void (*destroy)(void*);
    int32_t (*getType)(const void*, int32_t*);
    int32_t (*asMouse)(const void*, const Input_MouseEvent**);
    int32_t (*asAxis)(const void*, const Input_AxisEvent**);
    int32_t (*axisWindow)(const Input_AxisEvent*, int32_t*);
    int32_t (*mouseWindow)(const Input_MouseEvent*);
    bool Ready() const { return create && enable && destroy && getType && asMouse && asAxis; }
};

const HookApi& Api()
{
    static const HookApi api = {
        reinterpret_cast<decltype(HookApi::create)>(Symbol("OH_Input_EventHandler_Create")),
        reinterpret_cast<decltype(HookApi::enable)>(Symbol("OH_Input_EventHandler_Enable")),
        reinterpret_cast<decltype(HookApi::destroy)>(Symbol("OH_Input_EventHandler_Destroy")),
        reinterpret_cast<decltype(HookApi::getType)>(Symbol("OH_Input_Event_GetType")),
        reinterpret_cast<decltype(HookApi::asMouse)>(Symbol("OH_Input_Event_AsMouseEvent")),
        reinterpret_cast<decltype(HookApi::asAxis)>(Symbol("OH_Input_Event_AsAxisEvent")),
        reinterpret_cast<decltype(HookApi::axisWindow)>(Symbol("OH_Input_GetAxisEventWindowId")),
        reinterpret_cast<decltype(HookApi::mouseWindow)>(Symbol("OH_Input_GetMouseEventWindowId")),
    };
    return api;
}

struct Input {
    int32_t kind;
    int32_t button;
    int32_t windowId;
};
enum Kind { kDown, kUp, kWheel, kDisabled };

void* g_handler = nullptr;
napi_threadsafe_function g_listener = nullptr;  // Kept until the process ends, so late events stay safe.

void Post(int32_t kind, int32_t button, int32_t windowId)
{
    Input* input = new Input{ kind, button, windowId };
    if (napi_call_threadsafe_function(g_listener, input, napi_tsfn_nonblocking) != napi_ok) delete input;
}

void Deliver(napi_env env, napi_value callback, void*, void* data)
{
    Input* input = static_cast<Input*>(data);
    if (env && callback) {
        napi_value args[3];
        napi_value self = nullptr;
        napi_get_undefined(env, &self);
        napi_create_int32(env, input->kind, &args[0]);
        napi_create_int32(env, input->button, &args[1]);
        napi_create_int32(env, input->windowId, &args[2]);
        napi_call_function(env, self, callback, 3, args, nullptr);
    }
    delete input;
}

// The system waits for this callback and disables a slow hook, so it only queues a message.
// Returning the event passes it on, returning null swallows it.
const void* OnEvent(void*, const void* event)
{
    const HookApi& api = Api();
    int32_t type = 0;
    if (api.getType(event, &type) != 0) return event;
    if (type == kEventAxis) {
        const Input_AxisEvent* axis = nullptr;
        int32_t windowId = -1;
        if (api.asAxis(event, &axis) == 0 && axis && api.axisWindow) api.axisWindow(axis, &windowId);
        Post(kWheel, -1, windowId);
        return event;
    }
    const Input_MouseEvent* mouse = nullptr;
    if (type != kEventMouse || api.asMouse(event, &mouse) != 0 || !mouse) return event;
    const int32_t action = OH_Input_GetMouseEventAction(mouse);
    if (action != MOUSE_ACTION_BUTTON_DOWN && action != MOUSE_ACTION_BUTTON_UP) return event;
    const int32_t button = OH_Input_GetMouseEventButton(mouse);
    if (button == MOUSE_BUTTON_LEFT || button == MOUSE_BUTTON_RIGHT) return event;
    Post(action == MOUSE_ACTION_BUTTON_DOWN ? kDown : kUp, button, api.mouseWindow ? api.mouseWindow(mouse) : -1);
    return button == MOUSE_BUTTON_BACK || button == MOUSE_BUTTON_FORWARD ? nullptr : event;
}

void OnDisabled(void*)
{
    Post(kDisabled, -1, -1);
}

int32_t StopHook()
{
    if (!g_handler) return 0;
    const int32_t result = Api().enable(g_handler, false);
    Api().destroy(g_handler);
    g_handler = nullptr;
    return result;
}

int32_t StartHook()
{
    if (!Api().Ready()) return kUnsupported;
    StopHook();
    int32_t result = Api().create(kMask, OnEvent, OnDisabled, &g_handler);
    if (result != 0) {
        g_handler = nullptr;
        return result;
    }
    result = Api().enable(g_handler, true);
    if (result != 0) StopHook();
    return result;
}

int32_t EnsureAuthorized()
{
    using Authorize = void (*)(int32_t);
    static auto request = reinterpret_cast<int32_t (*)(Authorize)>(Symbol("OH_Input_RequestInjection"));
    static auto query = reinterpret_cast<int32_t (*)(int32_t*)>(Symbol("OH_Input_QueryAuthorizedStatus"));
    if (!request || !query) return kUnsupported;
    int32_t status = 0;
    if (query(&status) == 0 && status == kStatusAuthorized) return 0;
    const int32_t result = request([](int32_t) {});
    if (result == kAlreadyAuthorized) return 0;
    return result == 0 ? kAuthorizing : result;
}

int32_t Inject(int32_t code, int32_t action)
{
    Input_KeyEvent* event = OH_Input_CreateKeyEvent();
    if (!event) return -1;
    OH_Input_SetKeyEventKeyCode(event, code);
    OH_Input_SetKeyEventAction(event, action);
    const int32_t result = OH_Input_InjectKeyEvent(event);
    OH_Input_DestroyKeyEvent(&event);
    return result;
}

void PressAndRelease(const std::vector<int32_t>& codes)
{
    static std::mutex mutex;
    std::lock_guard<std::mutex> lock(mutex);
    const auto pause = [] { std::this_thread::sleep_for(std::chrono::milliseconds(20)); };
    size_t pressed = 0;
    while (pressed < codes.size() && Inject(codes[pressed], KEY_ACTION_DOWN) == 0) {
        ++pressed;
        pause();
    }
    // Always release what went down, also after a failure.
    while (pressed > 0) {
        Inject(codes[--pressed], KEY_ACTION_UP);
        pause();
    }
}

napi_value Number(napi_env env, int32_t value)
{
    napi_value result = nullptr;
    napi_create_int32(env, value, &result);
    return result;
}

napi_value HasHook(napi_env env, napi_callback_info)
{
    napi_value result = nullptr;
    napi_get_boolean(env, Api().Ready(), &result);
    return result;
}

napi_value Start(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value callback = nullptr;
    napi_valuetype type = napi_undefined;
    if (napi_get_cb_info(env, info, &argc, &callback, nullptr, nullptr) != napi_ok || argc != 1 ||
        napi_typeof(env, callback, &type) != napi_ok || type != napi_function) {
        return Number(env, kParameterError);
    }
    if (!g_listener) {
        napi_value name = nullptr;
        napi_create_string_utf8(env, "probe", NAPI_AUTO_LENGTH, &name);
        if (napi_create_threadsafe_function(env, callback, nullptr, name, 0, 1, nullptr, nullptr, nullptr, Deliver,
            &g_listener) != napi_ok) {
            g_listener = nullptr;
            return Number(env, -1);
        }
    }
    return Number(env, StartHook());
}

napi_value Stop(napi_env env, napi_callback_info)
{
    return Number(env, StopHook());
}

napi_value Send(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value list = nullptr;
    uint32_t length = 0;
    if (napi_get_cb_info(env, info, &argc, &list, nullptr, nullptr) != napi_ok || argc != 1 ||
        napi_get_array_length(env, list, &length) != napi_ok || length > 16) {
        return Number(env, kParameterError);
    }
    std::vector<int32_t> codes(length);
    for (uint32_t i = 0; i < length; ++i) {
        napi_value item = nullptr;
        if (napi_get_element(env, list, i, &item) != napi_ok ||
            napi_get_value_int32(env, item, &codes[i]) != napi_ok) {
            return Number(env, kParameterError);
        }
    }
    const int32_t result = EnsureAuthorized();
    if (result == 0 && !codes.empty()) {
        std::thread([codes = std::move(codes)] { PressAndRelease(codes); }).detach();
    }
    return Number(env, result);
}

napi_value Init(napi_env env, napi_value exports)
{
    napi_property_descriptor functions[] = {
        { "hasHook", nullptr, HasHook, nullptr, nullptr, nullptr, napi_default, nullptr },
        { "start", nullptr, Start, nullptr, nullptr, nullptr, napi_default, nullptr },
        { "stop", nullptr, Stop, nullptr, nullptr, nullptr, napi_default, nullptr },
        { "send", nullptr, Send, nullptr, nullptr, nullptr, napi_default, nullptr },
    };
    napi_define_properties(env, exports, sizeof(functions) / sizeof(functions[0]), functions);
    return exports;
}

napi_module probeModule = { 1, 0, nullptr, Init, "probe", nullptr, { nullptr } };
}

extern "C" __attribute__((constructor)) void RegisterProbeModule()
{
    napi_module_register(&probeModule);
}

// Sends keyboard shortcuts to the focused window through the HarmonyOS input injection API.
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
// The authorization API arrived in API 20 and is resolved at run time, so the app still starts on API 12.
using Authorize = void (*)(int32_t);
using RequestFn = int32_t (*)(Authorize);
using QueryFn = int32_t (*)(int32_t*);
constexpr int32_t kStatusAuthorized = 2;
constexpr int32_t kUnsupported = 801;
constexpr int32_t kParameterError = 401;
constexpr int32_t kAuthorizing = 3900005;
constexpr int32_t kAlreadyAuthorized = 3900007;

int32_t EnsureAuthorized()
{
    static void* lib = dlopen("libohinput.so", RTLD_NOW);
    static auto request = lib ? reinterpret_cast<RequestFn>(dlsym(lib, "OH_Input_RequestInjection")) : nullptr;
    static auto query = lib ? reinterpret_cast<QueryFn>(dlsym(lib, "OH_Input_QueryAuthorizedStatus")) : nullptr;
    if (!request || !query) return kUnsupported;
    int32_t status = 0;
    if (query(&status) == 0 && status == kStatusAuthorized) return 0;
    int32_t result = request([](int32_t) {});
    if (result == kAlreadyAuthorized) return 0;
    return result == 0 ? kAuthorizing : result;
}

int32_t Inject(int32_t code, int32_t action)
{
    Input_KeyEvent* event = OH_Input_CreateKeyEvent();
    if (!event) return -1;
    OH_Input_SetKeyEventKeyCode(event, code);
    OH_Input_SetKeyEventAction(event, action);
    int32_t result = OH_Input_InjectKeyEvent(event);
    OH_Input_DestroyKeyEvent(&event);
    return result;
}

// Spaces the key events like a real key press, one shortcut at a time and off the UI thread.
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

int32_t SendKeys(std::vector<int32_t> codes)
{
    int32_t result = EnsureAuthorized();
    if (result == 0 && !codes.empty()) std::thread([codes = std::move(codes)] { PressAndRelease(codes); }).detach();
    return result;
}

// send(codes: number[]): number
napi_value Send(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value list = nullptr;
    uint32_t length = 0;
    int32_t result = kParameterError;
    if (napi_get_cb_info(env, info, &argc, &list, nullptr, nullptr) == napi_ok && argc == 1 &&
        napi_get_array_length(env, list, &length) == napi_ok && length <= 16) {
        std::vector<int32_t> codes(length);
        bool valid = true;
        for (uint32_t i = 0; i < length && valid; ++i) {
            napi_value item = nullptr;
            valid = napi_get_element(env, list, i, &item) == napi_ok &&
                napi_get_value_int32(env, item, &codes[i]) == napi_ok;
        }
        if (valid) result = SendKeys(std::move(codes));
    }
    napi_value value = nullptr;
    napi_create_int32(env, result, &value);
    return value;
}

napi_value Init(napi_env env, napi_value exports)
{
    napi_property_descriptor send = { "send", nullptr, Send, nullptr, nullptr, nullptr, napi_default, nullptr };
    napi_define_properties(env, exports, 1, &send);
    return exports;
}

napi_module keysModule = { 1, 0, nullptr, Init, "keys", nullptr, { nullptr } };
}

extern "C" __attribute__((constructor)) void RegisterKeysModule()
{
    napi_module_register(&keysModule);
}

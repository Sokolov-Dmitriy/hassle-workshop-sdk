#include "rh_workshop_sdk.h"
#include "sample_logic.hpp"

namespace {
const WsHostV1* g_host = nullptr;

void OnPingCmd(const char*, void*) {
    if (!g_host) return;
    WsSessionInfo si{};
    si.struct_size = sizeof(si);
    g_host->session_info(g_host, &si);
    const std::string msg = "[Hello] " + wsplugin::FormatGreeting(si.nickname, si.server);
    g_host->chat_post(g_host, msg.c_str());
}
} // namespace

extern "C" __declspec(dllexport) uint32_t WorkshopPluginInit(const WsHostV1* host) {
    if (!host || host->sdk_abi < WS_SDK_ABI || host->struct_size < sizeof(WsHostV1)) {
        return WS_ERR_UNSUPPORTED;
    }
    g_host = host;
    host->log(host, WS_LOG_INFO, "Hello Workshop initialized");
    host->command_register(host, "ping", OnPingCmd, nullptr);
    return WS_OK;
}

extern "C" __declspec(dllexport) void WorkshopPluginShutdown(void) {
    g_host = nullptr;
}

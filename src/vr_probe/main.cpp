#include "vr_session.h"
#include "vr_texture_bridge.h"
#include <iostream>

int main() {
    wchar_t path[32768]{};
    GetModuleFileNameW(nullptr, path, 32768);
    pal4::inject::VrSession session;
    std::string error;
    if (!session.Initialize(std::filesystem::path(path).parent_path() / L"openvr_api.dll",
                            &error)) {
        std::cerr << error << '\n';
        return 1;
    }
    pal4::inject::VrTextureBridge bridge;
    if (session.Diagnostic()) {
        std::cerr << "Disable PAL4_VR_DIAGNOSTIC for a real headset probe\n";
        return 4;
    }
    if (!bridge.Initialize(session.AdapterIndex(), &error) || !session.WaitFrame(true, &error)) {
        std::cerr << error << '\n';
        return 2;
    }
    if (!session.Submit(bridge.Texture(pal4::inject::VrTextureBridge::black),
                        bridge.Texture(pal4::inject::VrTextureBridge::black), &error)) {
        std::cerr << error << '\n';
        return 3;
    }
    std::cout << "SteamVR connected: " << session.DeviceName()
              << "; DXGI adapter=" << session.AdapterIndex()
              << "; tracked pose and stereo Submit succeeded\n";
    session.Shutdown();
    bridge.Shutdown();
}

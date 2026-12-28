#include "player_volume.h"
#include "../Scenario/play_options.h"
#include <cmath>

#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

using namespace std;

// Only adjust audio sessions belonging to this process, never the endpoint.
bool manageVolume = false;
int sessionPending = 0;
bool updateVolume()
{
    using Microsoft::WRL::ComPtr;
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<IMMDevice> device;
    ComPtr<IAudioSessionManager2> sessions;
    ComPtr<IAudioSessionEnumerator> list;
    int count = 0;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))) ||
        FAILED(devices->GetDefaultAudioEndpoint(eRender, eMultimedia, &device)) ||
        FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, &sessions)) ||
        FAILED(sessions->GetSessionEnumerator(&list)) || FAILED(list->GetCount(&count)))
        return false;
    auto apply = [](ISimpleAudioVolume *v) {
        float level = 0;
        BOOL muted = FALSE;
        return SUCCEEDED(v->SetMasterVolume(prefs.volume / 100.f, nullptr)) &&
               SUCCEEDED(v->SetMute(prefs.mute, nullptr)) && SUCCEEDED(v->GetMasterVolume(&level)) &&
               SUCCEEDED(v->GetMute(&muted)) && abs(level - prefs.volume / 100.f) < 0.001f && bool(muted) == prefs.mute;
    };
    bool applied = false;
    for (int i = 0; i < count; ++i)
    {
        ComPtr<IAudioSessionControl> control;
        ComPtr<IAudioSessionControl2> owner;
        ComPtr<ISimpleAudioVolume> volume;
        DWORD pid = 0;
        if (SUCCEEDED(list->GetSession(i, &control)) && SUCCEEDED(control.As(&owner)) &&
            owner->GetProcessId(&pid) == S_OK && pid == GetCurrentProcessId() && SUCCEEDED(control.As(&volume)))
        {
            applied |= apply(volume.Get());
        }
    }
    if (applied)
        return true;
    // GUID_NULL and zero flags select the process-local default session.
    ComPtr<ISimpleAudioVolume> local;
    return SUCCEEDED(sessions->GetSimpleAudioVolume(nullptr, 0, &local)) && apply(local.Get());
}

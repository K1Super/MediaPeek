#include "playback/audio/audio_output.h"

#include <windows.h>

#include <mmdeviceapi.h>
#include <wrl/client.h>

namespace mediapeek {

bool HasAudioOutputDevice() {
    using Microsoft::WRL::ComPtr;
    ComPtr<IMMDeviceEnumerator> enumerator;
    const HRESULT created =
        CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                         IID_PPV_ARGS(&enumerator));
    if (FAILED(created)) {
        // 无法判定时不把播放失败误报成没有设备。
        return true;
    }
    ComPtr<IMMDevice> device;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)) &&
        device != nullptr) {
        return true;
    }
    ComPtr<IMMDeviceCollection> collection;
    if (FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &collection)) ||
        collection == nullptr) {
        return false;
    }
    UINT count = 0;
    if (FAILED(collection->GetCount(&count))) {
        return false;
    }
    return count > 0;
}

}  // namespace mediapeek

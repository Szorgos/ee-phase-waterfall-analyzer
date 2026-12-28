/**
 * @file video_gpu_win.cpp
 * @brief A videókártyák és a képességeik (lásd video_gpu_win.hpp).
 */
#include "video_gpu_win.hpp"

#include <initguid.h>

#include <d3d11.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace aq_video {

namespace {
// Az AV1 fő profilja; a fordító fejlécében még nincs benne
constexpr GUID kAv1Profile0{ 0xb8be4ccb, 0xcf53, 0x46ba, { 0x8d, 0x59, 0xd6, 0xb8, 0xa6, 0xda, 0x5d, 0x2a } };

struct Need { GUID profile; DXGI_FORMAT format; };
bool needOf(const std::string& codec, Need& n) {
    if (codec == "h264") n = { D3D11_DECODER_PROFILE_H264_VLD_NOFGT, DXGI_FORMAT_NV12 };
    else if (codec == "hevc") n = { D3D11_DECODER_PROFILE_HEVC_VLD_MAIN10, DXGI_FORMAT_P010 };
    else if (codec == "vp9") n = { D3D11_DECODER_PROFILE_VP9_VLD_10BIT_PROFILE2, DXGI_FORMAT_P010 };
    else if (codec == "av1") n = { kAv1Profile0, DXGI_FORMAT_P010 };
    else if (codec == "mpeg2video") n = { D3D11_DECODER_PROFILE_MPEG2_VLD, DXGI_FORMAT_NV12 };
    else if (codec == "vc1" || codec == "wmv3") n = { D3D11_DECODER_PROFILE_VC1_VLD, DXGI_FORMAT_NV12 };
    else return false;
    return true;
}
} // namespace

std::vector<GpuInfo> videoCards(HMONITOR monitor) {
    std::vector<GpuInfo> v;
    ComPtr<IDXGIFactory1> f;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&f)))) return v;
    ComPtr<IDXGIAdapter1> a;
    for (UINT i = 0; f->EnumAdapters1(i, a.ReleaseAndGetAddressOf()) == S_OK; ++i) {
        DXGI_ADAPTER_DESC1 d{};
        if (FAILED(a->GetDesc1(&d)) || (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
        GpuInfo g;
        g.id = d.AdapterLuid;
        ComPtr<IDXGIOutput> o;
        for (UINT k = 0; a->EnumOutputs(k, o.ReleaseAndGetAddressOf()) == S_OK; ++k) {
            DXGI_OUTPUT_DESC od{};
            if (SUCCEEDED(o->GetDesc(&od)) && od.Monitor == monitor) g.card.display = true;
        }
        v.push_back(std::move(g));
    }
    bool shown = false;
    for (const GpuInfo& g : v) shown = shown || g.card.display;
    if (!shown && !v.empty()) v.front().card.display = true;   // távoli asztal: a rendszer elsője
    if (ComPtr<IDXGIFactory6> f6; v.size() > 1 && SUCCEEDED(f.As(&f6)))
        if (ComPtr<IDXGIAdapter1> low; f6->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_MINIMUM_POWER, IID_PPV_ARGS(&low)) == S_OK) {
            DXGI_ADAPTER_DESC1 d{};
            low->GetDesc1(&d);
            for (GpuInfo& g : v) g.card.lowPower = sameGpu(g.id, d.AdapterLuid);
        }
    return v;
}

bool gpuDecodes(const LUID& id, const std::string& codec, int width, int height) {
    Need n;
    if (!needOf(codec, n) || width <= 0 || height <= 0) return false;
    ComPtr<IDXGIFactory4> f;
    ComPtr<IDXGIAdapter> a;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11VideoDevice> video;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&f))) || FAILED(f->EnumAdapterByLuid(id, IID_PPV_ARGS(&a))) ||
        FAILED(D3D11CreateDevice(a.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, nullptr)) ||
        FAILED(dev.As(&video)))
        return false;
    BOOL ok = FALSE;
    if (FAILED(video->CheckVideoDecoderFormat(&n.profile, n.format, &ok)) || !ok) return false;
    D3D11_VIDEO_DECODER_DESC d{};
    d.Guid = n.profile;
    d.SampleWidth = static_cast<UINT>(width);
    d.SampleHeight = static_cast<UINT>(height);
    d.OutputFormat = n.format;
    UINT count = 0;
    return SUCCEEDED(video->GetVideoDecoderConfigCount(&d, &count)) && count > 0;
}

bool onBattery() {
    SYSTEM_POWER_STATUS s{};
    return GetSystemPowerStatus(&s) && s.ACLineStatus == 0;
}

} // namespace aq_video

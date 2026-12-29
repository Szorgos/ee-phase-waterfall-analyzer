/**
 * @file video_platform_win.cpp
 * @brief A kis képek és a pillanatkép windowsos része (lásd video_platform.hpp): WIC, az ablak szálának üzenetsora.
 */
#include "video_platform_win.hpp"
#include "../common/video_place.hpp"

#include <mmdeviceapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <vector>

#include "video_film.hpp"

using Microsoft::WRL::ComPtr;

namespace aq_video::platform {

namespace {

/** A képkódoló a hívó szálon; a kis képek szála maga nem kezdi el a COM-ot, ezért itt egyszer. */
ComPtr<IWICImagingFactory> factory() {
    struct Com { HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED); ~Com() { if (SUCCEEDED(hr)) CoUninitialize(); } };
    thread_local const Com com;   // az ablak szálán már más módban fut: ott ez hatástalan
    ComPtr<IWICImagingFactory> f;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f));
    return f;
}

std::string encodeJpeg(IWICImagingFactory* f, IWICBitmapSource* src) {
    ComPtr<IStream> out;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> bag;
    ComPtr<IWICBitmapSource> bgr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &out)) || FAILED(f->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &enc)) ||
        FAILED(enc->Initialize(out.Get(), WICBitmapEncoderNoCache)) || FAILED(enc->CreateNewFrame(&frame, &bag)))
        return {};
    PROPBAG2 opt{};
    wchar_t name[] = L"ImageQuality";
    opt.pstrName = name;
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_R4;
    v.fltVal = 0.78f;
    if (bag) bag->Write(1, &opt, &v);
    if (FAILED(frame->Initialize(bag.Get())) || FAILED(WICConvertBitmapSource(GUID_WICPixelFormat24bppBGR, src, &bgr)) ||
        FAILED(frame->WriteSource(bgr.Get(), nullptr)) || FAILED(frame->Commit()) || FAILED(enc->Commit()))
        return {};
    STATSTG st{};
    if (FAILED(out->Stat(&st, STATFLAG_NONAME))) return {};
    std::string s(static_cast<size_t>(st.cbSize.QuadPart), '\0');
    ULONG got = 0;
    if (FAILED(out->Seek({}, STREAM_SEEK_SET, nullptr)) || FAILED(out->Read(s.data(), static_cast<ULONG>(s.size()), &got)) || got != s.size()) return {};
    return s;
}

ComPtr<IWICBitmapSource> decode(IWICImagingFactory* f, const std::filesystem::path& file) {
    ComPtr<IWICBitmapDecoder> dec;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(f->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) || FAILED(dec->GetFrame(0, &frame)))
        return nullptr;
    return frame;
}

std::atomic<HWND> g_target{ nullptr };
std::filesystem::path g_data;

} // namespace

std::filesystem::path knownFolder(const GUID& id) {
    PWSTR p = nullptr;
    if (FAILED(SHGetKnownFolderPath(id, 0, nullptr, &p)) || !p) return {};
    std::filesystem::path r = p;
    CoTaskMemFree(p);
    return r;
}

std::string defaultOutputName() {
    // PKEY_Device_FriendlyName
    static constexpr PROPERTYKEY kName{ { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };
    ComPtr<IMMDeviceEnumerator> all;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&all)))) return {};
    std::wstring id, name;
    for (const ERole role : { eConsole, eMultimedia }) {
        ComPtr<IMMDevice> dev;
        LPWSTR w = nullptr;
        if (FAILED(all->GetDefaultAudioEndpoint(eRender, role, &dev)) || !dev || FAILED(dev->GetId(&w)) || !w) return {};
        const std::wstring now = w;
        CoTaskMemFree(w);
        if (role != eConsole) return now == id ? u8Text(std::filesystem::path(name)) : std::string();
        id = now;
        ComPtr<IPropertyStore> props;
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && SUCCEEDED(props->GetValue(kName, &v)) && v.vt == VT_LPWSTR) name = v.pwszVal;
        PropVariantClear(&v);
        if (name.empty()) return {};
    }
    return {};
}

std::filesystem::path dataDir() { return g_data.empty() ? knownFolder(FOLDERID_LocalAppData) / L"Aqulify" : g_data; }
void setDataDir(const std::filesystem::path& dir) { g_data = dir; }
std::filesystem::path sharedVideoDir() {
    const std::filesystem::path base = g_data.empty() ? knownFolder(FOLDERID_ProgramFiles) : std::filesystem::path();
    return base.empty() ? base : base / ee_analyzer::win::kVideoSubdir;
}
std::pair<std::filesystem::path, bool> shotDir() {
    if (!g_data.empty()) return { g_data, false };
    const std::filesystem::path pics = knownFolder(FOLDERID_Pictures);
    return { pics.empty() ? knownFolder(FOLDERID_Profile) : pics, !pics.empty() };
}
std::filesystem::path thumbDir() { return dataDir() / L"video-kepek"; }
bool makePrivateDir(const std::filesystem::path& dir) {   // a LocalAppData jogai öröklődnek: más felhasználó nem éri el
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return std::filesystem::is_directory(dir, ec);
}

std::string jpegFromRgb(const unsigned char* rgb, int w, int h) {
    const auto f = factory();
    ComPtr<IWICBitmap> bmp;
    if (!f || w <= 0 || h <= 0 ||
        FAILED(f->CreateBitmapFromMemory(static_cast<UINT>(w), static_cast<UINT>(h), GUID_WICPixelFormat24bppRGB, static_cast<UINT>(w) * 3,
                                         static_cast<UINT>(w) * 3 * static_cast<UINT>(h), const_cast<BYTE*>(rgb), &bmp)))
        return {};
    return encodeJpeg(f.Get(), bmp.Get());
}

std::string jpegFromFile(const std::string& file, int side) {
    const auto f = factory();
    const auto src = f ? decode(f.Get(), u8Path(file)) : nullptr;
    UINT w = 0, h = 0;
    ComPtr<IWICBitmapScaler> scaled;
    if (!src || FAILED(src->GetSize(&w, &h)) || !w || !h || FAILED(f->CreateBitmapScaler(&scaled))) return {};
    const double k = static_cast<double>(side) / std::max(w, h);
    const auto fit = [&](UINT v) { return std::max(1u, static_cast<UINT>(v * k + 0.5)); };
    if (FAILED(scaled->Initialize(src.Get(), fit(w), fit(h), WICBitmapInterpolationModeFant))) return {};
    return encodeJpeg(f.Get(), scaled.Get());
}

void backgroundThread() { SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST); }

void setPostWindow(HWND hwnd) { g_target.store(hwnd); }
void runPosted(LPARAM lp) {
    const std::unique_ptr<std::function<void()>> f(reinterpret_cast<std::function<void()>*>(lp));
    if (f) (*f)();
}
void dropPosted(LPARAM lp) { delete reinterpret_cast<std::function<void()>*>(lp); }
void post(std::function<void()> fn) {
    auto* f = new std::function<void()>(std::move(fn));
    const HWND h = g_target.load();
    if (!h || !PostMessageW(h, kPostedMessage, 0, reinterpret_cast<LPARAM>(f))) delete f;
}

bool copyImage(HWND owner, const std::filesystem::path& file) {
    const auto f = factory();
    const auto src = f ? decode(f.Get(), file) : nullptr;
    ComPtr<IWICBitmapSource> bgra;
    UINT w = 0, h = 0;
    if (!src || FAILED(WICConvertBitmapSource(GUID_WICPixelFormat32bppBGRA, src.Get(), &bgra)) || FAILED(bgra->GetSize(&w, &h)) || !w || !h ||
        static_cast<uint64_t>(w) * h > 200'000'000)
        return false;
    const size_t bytes = static_cast<size_t>(w) * h * 4;
    const HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + bytes);
    if (!mem) return false;
    auto* head = static_cast<BITMAPINFOHEADER*>(GlobalLock(mem));
    *head = {};
    head->biSize = sizeof *head;
    head->biWidth = static_cast<LONG>(w);
    head->biHeight = static_cast<LONG>(h);   // alulról fölfelé: a CF_DIB-et minden program így várja
    head->biPlanes = 1;
    head->biBitCount = 32;
    head->biSizeImage = static_cast<DWORD>(bytes);
    BYTE* px = reinterpret_cast<BYTE*>(head + 1);
    bool ok = true;
    for (UINT y = 0; ok && y < h; ++y) {
        const WICRect row{ 0, static_cast<INT>(h - 1 - y), static_cast<INT>(w), 1 };
        ok = SUCCEEDED(bgra->CopyPixels(&row, w * 4, w * 4, px + static_cast<size_t>(y) * w * 4));
    }
    GlobalUnlock(mem);
    ok = ok && OpenClipboard(owner);
    if (ok) {
        EmptyClipboard();
        ok = SetClipboardData(CF_DIB, mem) != nullptr;
        CloseClipboard();
    }
    if (!ok) GlobalFree(mem);   // siker esetén a rendszeré
    return ok;
}

} // namespace aq_video::platform
// DivaPVSeek 悬浮层离线预览：WARP 设备 + 隐藏窗口交换链，按指定状态绘制一帧并保存 PNG（SSH 会话可用）。
// 离屏截图只用于检查布局与文案，不代表实机通过。
// 用法：OverlayPreview --output x.png [--background 截图.png] [--state jump|select|pinned|pinned-select|cancel|notarget|nopoints]
//       [--elapsed 秒] [--language zh-CN|en|ja] [--theme pearl|classic] [--size 1920x1080]
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wincodec.h>

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include <imgui.h>

#include "i18n.h"
#include "overlay.h"

using namespace pvseek;

namespace {
template <typename T> void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

// 用 WIC 读 PNG 为 BGRA 像素并缩放到目标尺寸。
bool LoadImageScaled(const std::wstring& path, UINT w, UINT h, std::vector<uint8_t>& out) {
    IWICImagingFactory* f = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) return false;
    IWICBitmapDecoder* dec = nullptr; IWICBitmapFrameDecode* frame = nullptr; IWICBitmapScaler* sc = nullptr; IWICFormatConverter* cv = nullptr;
    bool ok = SUCCEEDED(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &dec)) &&
              SUCCEEDED(dec->GetFrame(0, &frame)) && SUCCEEDED(f->CreateBitmapScaler(&sc)) &&
              SUCCEEDED(sc->Initialize(frame, w, h, WICBitmapInterpolationModeFant)) && SUCCEEDED(f->CreateFormatConverter(&cv)) &&
              SUCCEEDED(cv->Initialize(sc, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
    if (ok) { out.resize(size_t(w) * h * 4); ok = SUCCEEDED(cv->CopyPixels(nullptr, w * 4, UINT(out.size()), out.data())); }
    SafeRelease(cv); SafeRelease(sc); SafeRelease(frame); SafeRelease(dec); SafeRelease(f);
    return ok;
}

// 把 BGRA 像素保存为 PNG。
bool SavePng(const std::wstring& path, UINT w, UINT h, const uint8_t* px, UINT pitch) {
    IWICImagingFactory* f = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) return false;
    IWICStream* st = nullptr; IWICBitmapEncoder* enc = nullptr; IWICBitmapFrameEncode* fr = nullptr;
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    bool ok = SUCCEEDED(f->CreateStream(&st)) && SUCCEEDED(st->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
              SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) && SUCCEEDED(enc->Initialize(st, WICBitmapEncoderNoCache)) &&
              SUCCEEDED(enc->CreateNewFrame(&fr, nullptr)) && SUCCEEDED(fr->Initialize(nullptr)) && SUCCEEDED(fr->SetSize(w, h)) &&
              SUCCEEDED(fr->SetPixelFormat(&fmt)) && SUCCEEDED(fr->WritePixels(h, pitch, pitch * h, const_cast<BYTE*>(px))) &&
              SUCCEEDED(fr->Commit()) && SUCCEEDED(enc->Commit());
    SafeRelease(fr); SafeRelease(enc); SafeRelease(st); SafeRelease(f);
    return ok;
}
// 最小交换链替身：只提供 GetDesc 与 GetBuffer（Session 0 中无法创建真实交换链）。
class FakeSwapChain final : public IDXGISwapChain {
public:
    FakeSwapChain(ID3D11Texture2D* tex, HWND hwnd, UINT w, UINT h) : tex_(tex), hwnd_(hwnd), w_(w), h_(h) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** p) override { *p = nullptr; return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetParent(REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Present(UINT, UINT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetBuffer(UINT, REFIID riid, void** p) override { return tex_->QueryInterface(riid, p); }
    HRESULT STDMETHODCALLTYPE SetFullscreenState(BOOL, IDXGIOutput*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetFullscreenState(BOOL*, IDXGIOutput**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetDesc(DXGI_SWAP_CHAIN_DESC* d) override {
        *d = {};
        d->BufferCount = 1; d->BufferDesc.Width = w_; d->BufferDesc.Height = h_; d->BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d->OutputWindow = hwnd_; d->SampleDesc.Count = 1; d->Windowed = TRUE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ResizeBuffers(UINT, UINT, UINT, DXGI_FORMAT, UINT) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ResizeTarget(const DXGI_MODE_DESC*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetContainingOutput(IDXGIOutput**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetFrameStatistics(DXGI_FRAME_STATISTICS*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetLastPresentCount(UINT*) override { return E_NOTIMPL; }
private:
    ID3D11Texture2D* tex_; HWND hwnd_; UINT w_, h_;
};
}  // namespace

int wmain(int argc, wchar_t** argv) {
    std::wstring output, background, state = L"jump", language = L"zh-CN", theme = L"pearl";
    float elapsed = 0.6f;
    UINT width = 1920, height = 1080;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::wstring k = argv[i], v = argv[i + 1];
        if (k == L"--output") output = v;
        else if (k == L"--background") background = v;
        else if (k == L"--state") state = v;
        else if (k == L"--elapsed") elapsed = std::stof(v);
        else if (k == L"--language") language = v;
        else if (k == L"--theme") theme = v;
        else if (k == L"--size") swscanf_s(v.c_str(), L"%ux%u", &width, &height);
    }
    if (output.empty()) { std::printf("缺少 --output\n"); return 2; }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const std::filesystem::path home = std::filesystem::path(output).parent_path();
    diva::InitLocale(home, std::string(language.begin(), language.end()));

    WNDCLASSW wc{}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"PvSeekPreview";
    RegisterClassW(&wc);
    RECT r{0, 0, LONG(width), LONG(height)};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowW(wc.lpszClassName, L"PvSeekPreview", WS_OVERLAPPEDWINDOW, 0, 0, r.right - r.left, r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
    ID3D11Device* dev = nullptr; ID3D11DeviceContext* ctx = nullptr;
    const HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
    if (FAILED(hr) || !hwnd) {
        std::printf("创建 WARP 设备或窗口失败（hr=0x%08lX，窗口=%p）\n", static_cast<unsigned long>(hr), static_cast<void*>(hwnd));
        return 1;
    }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = width; td.Height = height; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ID3D11Texture2D* backTex = nullptr;
    dev->CreateTexture2D(&td, nullptr, &backTex);
    FakeSwapChain fake(backTex, hwnd, width, height);
    IDXGISwapChain* chain = &fake;
    OverlaySettings os;
    os.theme = std::string(theme.begin(), theme.end());
    os.colorOutput = "sdr";
    OverlayInit(home, home, os, [](const std::string& line) { std::printf("%s\n", line.c_str()); });
    OverlayD3DInit(chain, dev, ctx);

    // 背景：截图或纯色
    ID3D11Texture2D* back = backTex;
    std::vector<uint8_t> bg;
    if (!background.empty() && LoadImageScaled(background, width, height, bg)) {
        for (size_t i = 0; i < bg.size(); i += 4) std::swap(bg[i], bg[i + 2]);  // BGRA → RGBA
        ctx->UpdateSubresource(back, 0, nullptr, bg.data(), width * 4, 0);
    } else {
        ID3D11RenderTargetView* rtv = nullptr;
        dev->CreateRenderTargetView(back, nullptr, &rtv);
        const float c[4] = {0.35f, 0.45f, 0.55f, 1};
        ctx->ClearRenderTargetView(rtv, c);
        SafeRelease(rtv);
    }

    const int64_t S = 1'000'000'000;
    std::vector<Anchor> anchors = {{0, AnchorKind::Start, 0}};
    for (int64_t t : {7633, 9583, 11667, 17333, 23333, 31583, 42750, 52500, 64167, 77933, 90200, 105100, 128000, 150000, 176000, 199000})
        anchors.push_back({t * 1'000'000, AnchorKind::Motion, 0});
    OverlayModel m;
    m.active = true;
    m.endNs = 215 * S;
    m.anchors = &anchors;
    m.toastSerial = 1;
    m.previewElapsed = elapsed;
    if (state == L"pinned" || state == L"pinned-select" || state == L"shown") {
        // 固定显示 + 鼠标悬停在时间轴约 45% 处；shown 为播放中手动显示
        m.nowNs = 81'061'000'000; m.pinned = true; m.paused = state != L"shown";
        m.previewMouseX = 0.45f;
        if (state == L"pinned-select") { m.selecting = true; m.selectedNs = 128 * S; m.toastCommand = SeekCommand::External; }
    } else if (state == L"select") {
        m.nowNs = 81'061'000'000; m.selecting = true; m.selectedNs = 64'167'000'000; m.toastCommand = SeekCommand::PrevChapter;
    } else if (state == L"cancel") {
        m.nowNs = 81'061'000'000; m.toastKind = ToastKind::Cancelled;
    } else if (state == L"notarget") {
        m.nowNs = 205 * S; m.toastKind = ToastKind::NoTarget; m.toastCommand = SeekCommand::NextChapter;
    } else if (state == L"nopoints") {
        m.nowNs = 30 * S; m.toastKind = ToastKind::NoPoints; m.toastCommand = SeekCommand::NextChapter; anchors.resize(1);
    } else {
        m.nowNs = 77'933'000'000; m.toastKind = ToastKind::Jump; m.toastCommand = SeekCommand::PrevChapter;
        m.toastFromNs = 81'061'000'000; m.toastToNs = 77'933'000'000;
    }
    OverlayFrame(chain, m);

    D3D11_TEXTURE2D_DESC d{};
    back->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
    ID3D11Texture2D* staging = nullptr;
    dev->CreateTexture2D(&d, nullptr, &staging);
    ctx->CopyResource(staging, back);
    D3D11_MAPPED_SUBRESOURCE map{};
    bool saved = false;
    if (SUCCEEDED(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &map))) {
        std::vector<uint8_t> px(size_t(width) * height * 4);
        for (UINT y = 0; y < height; ++y) {
            const uint8_t* src = static_cast<const uint8_t*>(map.pData) + size_t(y) * map.RowPitch;
            uint8_t* dst = px.data() + size_t(y) * width * 4;
            for (UINT x = 0; x < width; ++x) { dst[x * 4] = src[x * 4 + 2]; dst[x * 4 + 1] = src[x * 4 + 1]; dst[x * 4 + 2] = src[x * 4]; dst[x * 4 + 3] = 255; }
        }
        ctx->Unmap(staging, 0);
        saved = SavePng(output, width, height, px.data(), width * 4);
    }
    std::wprintf(L"%hs：%ls\n", saved ? "已保存" : "保存失败", output.c_str());
    return saved ? 0 : 1;
}

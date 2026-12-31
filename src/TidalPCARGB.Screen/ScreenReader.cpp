#include "ScreenReader.h"

#include <algorithm>
#include <array>
#include <utility>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

namespace tidal {

namespace {

using Microsoft::WRL::ComPtr;

constexpr UINT kWaitMs = 100;
constexpr UINT kMinSmallWidth = 4 * ScreenColors::kColumns; // Several pixels for each cell

// The main screen always starts at 0, 0.
ComPtr<IDXGIOutput> FindMainScreen(ComPtr<IDXGIAdapter1>& adapter)
{
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(::CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return {};
    for (UINT a = 0; factory->EnumAdapters1(a, adapter.ReleaseAndGetAddressOf()) == S_OK; ++a) {
        ComPtr<IDXGIOutput> output;
        for (UINT o = 0; adapter->EnumOutputs(o, output.ReleaseAndGetAddressOf()) == S_OK; ++o) {
            DXGI_OUTPUT_DESC desc{};
            if (SUCCEEDED(output->GetDesc(&desc)) && desc.AttachedToDesktop && desc.DesktopCoordinates.left == 0 &&
                desc.DesktopCoordinates.top == 0) {
                return output;
            }
        }
    }
    return {};
}

} // namespace

bool ScreenReader::Open()
{
    ComPtr<IDXGIAdapter1> adapter;
    const ComPtr<IDXGIOutput> output = FindMainScreen(adapter);
    if (!output) return false;
    if (FAILED(::D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
                                   device_.ReleaseAndGetAddressOf(), nullptr, context_.ReleaseAndGetAddressOf()))) {
        return false;
    }
    // Asks for normal colors, so that Windows converts those of an HDR screen.
    constexpr DXGI_FORMAT kFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
    ComPtr<IDXGIOutput5> newer;
    ComPtr<IDXGIOutput1> older;
    HRESULT result = output.As(&newer);
    if (SUCCEEDED(result)) result = newer->DuplicateOutput1(device_.Get(), 0, 1, &kFormat, screen_.ReleaseAndGetAddressOf());
    if (FAILED(result) && SUCCEEDED(output.As(&older))) {
        result = older->DuplicateOutput(device_.Get(), screen_.ReleaseAndGetAddressOf());
    }
    if (FAILED(result)) return false;
    DXGI_OUTDUPL_DESC desc{};
    screen_->GetDesc(&desc);
    rotation_ = desc.Rotation;
    steps_.Reset();
    return true;
}

ScreenReader::Result ScreenReader::Read(ScreenColors& colors)
{
    if (!screen_ && !Open()) {
        screen_.Reset();
        return Result::Failed;
    }
    DXGI_OUTDUPL_FRAME_INFO info{};
    ComPtr<IDXGIResource> resource;
    const HRESULT result = screen_->AcquireNextFrame(kWaitMs, &info, &resource);
    if (result == DXGI_ERROR_WAIT_TIMEOUT) return Result::Same;
    if (FAILED(result)) {
        screen_.Reset();
        return Result::Failed;
    }
    bool shrunk = false;
    const bool changed = info.LastPresentTime.QuadPart != 0; // Otherwise only the mouse has moved.
    ComPtr<ID3D11Texture2D> picture;
    if (changed && SUCCEEDED(resource.As(&picture))) shrunk = Shrink(picture.Get());
    screen_->ReleaseFrame();
    if (!changed) return Result::Same;
    if (shrunk && Average(colors)) return Result::New;
    screen_.Reset();
    return Result::Failed;
}

bool ScreenReader::Shrink(ID3D11Texture2D* picture)
{
    D3D11_TEXTURE2D_DESC desc{};
    picture->GetDesc(&desc);
    D3D11_TEXTURE2D_DESC have{};
    if (steps_) steps_->GetDesc(&have);
    if (have.Width != desc.Width || have.Height != desc.Height || have.Format != desc.Format) {
        if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM) return false;
        D3D11_TEXTURE2D_DESC all{.Width = desc.Width, .Height = desc.Height, .MipLevels = 0, .ArraySize = 1, .Format = desc.Format,
                                 .SampleDesc = {.Count = 1}, .Usage = D3D11_USAGE_DEFAULT,
                                 .BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET,
                                 .MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS};
        if (FAILED(device_->CreateTexture2D(&all, nullptr, steps_.ReleaseAndGetAddressOf())) ||
            FAILED(device_->CreateShaderResourceView(steps_.Get(), nullptr, stepsView_.ReleaseAndGetAddressOf()))) {
            return false;
        }
        smallStep_ = 0;
        while (std::min(desc.Width, desc.Height) >> (smallStep_ + 1) >= kMinSmallWidth / 2) ++smallStep_;
        const D3D11_TEXTURE2D_DESC tiny{.Width = desc.Width >> smallStep_, .Height = desc.Height >> smallStep_, .MipLevels = 1,
                                         .ArraySize = 1, .Format = desc.Format, .SampleDesc = {.Count = 1},
                                         .Usage = D3D11_USAGE_STAGING, .CPUAccessFlags = D3D11_CPU_ACCESS_READ};
        if (FAILED(device_->CreateTexture2D(&tiny, nullptr, small_.ReleaseAndGetAddressOf()))) return false;
    }
    context_->CopySubresourceRegion(steps_.Get(), 0, 0, 0, 0, picture, 0, nullptr);
    context_->GenerateMips(stepsView_.Get());
    context_->CopySubresourceRegion(small_.Get(), 0, 0, 0, 0, steps_.Get(), smallStep_, nullptr);
    return true;
}

bool ScreenReader::Average(ScreenColors& colors)
{
    D3D11_TEXTURE2D_DESC desc{};
    small_->GetDesc(&desc);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context_->Map(small_.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return false;

    struct Sum {
        uint32_t r = 0;
        uint32_t g = 0;
        uint32_t b = 0;
        uint32_t count = 0;
    };
    std::array<Sum, ScreenColors::kCount> sums{};
    for (UINT y = 0; y < desc.Height; ++y) {
        const auto* pixel = static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch;
        for (UINT x = 0; x < desc.Width; ++x, pixel += 4) {
            // The picture comes as the screen is built, also when the user has turned the screen.
            double across = (x + 0.5) / desc.Width;
            double down = (y + 0.5) / desc.Height;
            if (rotation_ == DXGI_MODE_ROTATION_ROTATE90) {
                across = 1 - std::exchange(down, across);
            } else if (rotation_ == DXGI_MODE_ROTATION_ROTATE180) {
                across = 1 - across;
                down = 1 - down;
            } else if (rotation_ == DXGI_MODE_ROTATION_ROTATE270) {
                down = 1 - std::exchange(across, down);
            }
            const auto column = static_cast<size_t>(across * ScreenColors::kColumns);
            const auto row = static_cast<size_t>(down * ScreenColors::kRows);
            Sum& sum = sums[row * ScreenColors::kColumns + column];
            sum.b += pixel[0];
            sum.g += pixel[1];
            sum.r += pixel[2];
            ++sum.count;
        }
    }
    context_->Unmap(small_.Get(), 0);
    for (size_t i = 0; i < sums.size(); ++i) {
        const Sum& sum = sums[i];
        if (sum.count == 0) return false;
        colors.cells[i] = {static_cast<uint8_t>(sum.r / sum.count), static_cast<uint8_t>(sum.g / sum.count),
                           static_cast<uint8_t>(sum.b / sum.count)};
    }
    return true;
}

} // namespace tidal

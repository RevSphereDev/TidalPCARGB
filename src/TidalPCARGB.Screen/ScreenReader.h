#pragma once
#include "engine/Signals.h"

#include <windows.h>

#include <d3d11.h>
#include <dxgi1_5.h>
#include <wrl/client.h>

#include <optional>
#include <string>

namespace tidal {

// Reads the average colors of the main screen. The graphics card shrinks the picture, and only a tiny copy of it ever
// gets into normal memory. Nothing is stored.
class ScreenReader {
public:
    enum class Result { Same, New, Failed };

    // Waits a moment for a change on the screen. After Failed, the next call starts again from the beginning. That is
    // normal while the PC is locked, or when Windows asks for permission.
    Result Read(ScreenColors& colors);

private:
    bool Open();
    bool Shrink(ID3D11Texture2D* picture);
    bool Average(ScreenColors& colors);

    template <class T>
    using Com = Microsoft::WRL::ComPtr<T>;

    Com<ID3D11Device> device_;
    Com<ID3D11DeviceContext> context_;
    Com<IDXGIOutputDuplication> screen_;
    DXGI_MODE_ROTATION rotation_ = DXGI_MODE_ROTATION_IDENTITY;
    Com<ID3D11Texture2D> steps_; // The picture in all sizes, each half as large as the one before
    Com<ID3D11ShaderResourceView> stepsView_;
    Com<ID3D11Texture2D> small_; // One of these sizes, readable for the processor
    UINT smallStep_ = 0;
};

} // namespace tidal

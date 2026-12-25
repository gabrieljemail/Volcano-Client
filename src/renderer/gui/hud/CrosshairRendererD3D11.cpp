// The Direct3D 11 half of CrosshairRenderer, apart because the Windows headers clash with Application.hpp.
#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <imgui_impl_dx11.h>
#include "CrosshairRenderer.hpp"
#include "Logger.hpp"

namespace Volcano::GUI {

void CrosshairRenderer::BeginInvertD3D11(void* renderState)
{
    auto* context = static_cast<ImGui_ImplDX11_RenderState*>(renderState);
    if (invertBlend == nullptr && !invertFailed)
    {
        D3D11_BLEND_DESC blend{};
        blend.RenderTarget[0].BlendEnable = TRUE;
        blend.RenderTarget[0].SrcBlend = D3D11_BLEND_INV_DEST_COLOR;
        blend.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_COLOR;
        blend.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
        blend.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        invertFailed = FAILED(context->Device->CreateBlendState(&blend, &invertBlend));
        if (invertFailed) Log::Error("Crosshair: could not create the inverted blend state");
    }
    if (invertBlend == nullptr) return;
    const float factor[4] = {};
    context->DeviceContext->OMSetBlendState(invertBlend, factor, 0xFFFFFFFF);
}

void CrosshairRenderer::ReleaseD3D11()
{
    if (invertBlend == nullptr) return;
    invertBlend->Release();
    invertBlend = nullptr;
}

} // namespace Volcano::GUI

#endif

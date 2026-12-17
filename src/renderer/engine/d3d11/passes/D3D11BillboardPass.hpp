#pragma once
#ifndef VOLCANO_ENGINE_D3D11_BILLBOARD_PASS_H
#define VOLCANO_ENGINE_D3D11_BILLBOARD_PASS_H

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <cstdint>
#include <d3d11.h>
#include <wrl/client.h>
#include "../../RenderPass.hpp"
#include "../../../misc/BillboardScene.hpp"
#include "../../../TextureManager.hpp"

namespace Volcano::Engine::D3D11 {

// Direct3D 11 twin of the Vulkan BillboardPass: Billboards(), one instance of a camera-facing quad per billboard,
// turned by its constraint and sampled from the billboard atlas (D3D11RenderEngine::GetBillboardAtlas) as a 2D array.
// Blended and depth-tested, not depth-writing. Setting: Graphics.Particles.
class D3D11BillboardPass : public RenderPass {
public:
    static constexpr const char* NAME = "Billboards";
    static constexpr const char* VERTEX_SHADER = "billboard.vert";
    static constexpr const char* FRAGMENT_SHADER = "billboard.frag";

    D3D11BillboardPass() = delete;
    D3D11BillboardPass(ID3D11Device* d3dDevice, ID3D11DeviceContext* d3dContext)
        : RenderPass(NAME), device(d3dDevice), context(d3dContext) {}

    // Submit billboards for this frame before the frame records. The pass clears them once drawn.
    BillboardScene& Billboards() { return scene; }

    void Create(const ShaderLibrary& shaders) override;
    void Record(FrameContext& frame) override;
    void Destroy() override;
    void ReloadTextures(const ShaderLibrary& shaders) override;

private:
    // Matches billboard.vert's Push block (cbuffer b0).
    struct Push {
        float viewProj[16];
        float right[4];
        float up[4];
    };

    bool UploadAtlas(const TextureArray& atlas);

    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    bool atlasFailed = false;
    BillboardScene scene;

    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertexShader;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixelShader;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> inputLayout;
    Microsoft::WRL::ComPtr<ID3D11Buffer> instanceBuffer;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> atlasView;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterizer;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depthState;
    Microsoft::WRL::ComPtr<ID3D11BlendState> blendState;
};

} // namespace Volcano::Engine::D3D11

#endif

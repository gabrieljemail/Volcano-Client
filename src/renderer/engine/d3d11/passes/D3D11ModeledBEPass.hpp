#pragma once
#ifndef VOLCANO_ENGINE_D3D11_MODELED_BE_PASS_H
#define VOLCANO_ENGINE_D3D11_MODELED_BE_PASS_H

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <cstdint>
#include <d3d11.h>
#include <memory>
#include <vector>
#include <wrl/client.h>
#include "../../RenderPass.hpp"
#include "../../../blockentity/ModeledBERenderer.hpp"
#include "../../../blockentity/SignTextAtlas.hpp"
#include "../../../entity/EntityScene.hpp"

namespace Volcano::Engine::D3D11 {

// Direct3D 11 twin of the Vulkan ModeledBEPass: block entities near the camera
// (found by the shared ModeledBERenderer) drawn with entity_textured. Signs
// only so far: the board comes from the chunk model, this draws the text on
// it as quads sampling SignTextAtlas (the shared Pincel-rendered atlas,
// re-uploaded whenever its version changes). Chests aren't ported yet.
class D3D11ModeledBEPass : public RenderPass {
public:
    static constexpr const char* NAME = "ModeledBlockEntities";
    static constexpr uint32_t MAX_QUADS = 1024;

    D3D11ModeledBEPass() = delete;
    D3D11ModeledBEPass(ID3D11Device* d3dDevice, ID3D11DeviceContext* d3dContext)
        : RenderPass(NAME), device(d3dDevice), context(d3dContext) {}

    void Create(const ShaderLibrary& shaders) override;
    void Record(FrameContext& frame) override;
    void Destroy() override;

private:
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;

    ModeledBERenderer blockEntities;
    bool started = false;
    std::vector<EntityRenderer::ModeledBEDraw> draws;

    SignTextAtlas signText;
    std::vector<SignTextAtlas::Quad> quads;
    uint64_t uploadedVersion = 0;
    bool ready = false;

    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertexShader;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixelShader;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> layout;
    Microsoft::WRL::ComPtr<ID3D11Buffer> vertexBuffer;
    Microsoft::WRL::ComPtr<ID3D11Buffer> indexBuffer;
    Microsoft::WRL::ComPtr<ID3D11Buffer> instanceBuffer; // Slot 1, dynamic.
    Microsoft::WRL::ComPtr<ID3D11Texture2D> atlasTexture; // Dynamic, rewritten whole.
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> atlasView;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depthState;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterizer;
};

} // namespace Volcano::Engine::D3D11

#endif

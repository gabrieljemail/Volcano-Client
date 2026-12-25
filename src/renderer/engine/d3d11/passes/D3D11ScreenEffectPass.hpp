#pragma once
#ifndef VOLCANO_ENGINE_D3D11_SCREEN_EFFECT_PASS_H
#define VOLCANO_ENGINE_D3D11_SCREEN_EFFECT_PASS_H

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <array>
#include <cstdint>
#include <d3d11.h>
#include <vector>
#include <wrl/client.h>
#include "../../RenderPass.hpp"
#include "../../../misc/ScreenEffectScene.hpp"

namespace Volcano::Engine::D3D11 {

// Direct3D 11 twin of the Vulkan ScreenEffectPass: the overlays in front of the camera, laid out by ScreenEffectScene
// and drawn as one constant-buffer quad each, with no depth.
class D3D11ScreenEffectPass : public RenderPass {
public:
    static constexpr const char* NAME = "ScreenEffects";
    static constexpr const char* VERTEX_SHADER = "screen_effect.vert";
    static constexpr const char* FRAGMENT_SHADER = "screen_effect.frag";

    D3D11ScreenEffectPass() = delete;
    D3D11ScreenEffectPass(ID3D11Device* d3dDevice, ID3D11DeviceContext* d3dContext)
        : RenderPass(NAME), device(d3dDevice), context(d3dContext) {}

    void Create(const ShaderLibrary& shaders) override;
    void Record(FrameContext& frame) override;
    void Destroy() override;
    void ReloadTextures(const ShaderLibrary& shaders) override;

    ScreenEffectScene scene;

private:
    // One per scene texture, uploaded when it is first drawn.
    struct Texture
    {
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
        bool tried = false;
    };

    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;

    std::vector<Texture> textures;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertexShader;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixelShader;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
    std::array<Microsoft::WRL::ComPtr<ID3D11SamplerState>, 2> samplers; // Nearest, linear.
    std::array<Microsoft::WRL::ComPtr<ID3D11BlendState>, ScreenEffectScene::BLEND_COUNT> blendStates;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterizer;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depthState;

    ID3D11ShaderResourceView* ViewFor(uint32_t index);
};

} // namespace Volcano::Engine::D3D11

#endif

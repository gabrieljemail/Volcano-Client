#pragma once
#ifndef VOLCANO_ENGINE_D3D11_WEATHER_PASS_H
#define VOLCANO_ENGINE_D3D11_WEATHER_PASS_H

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <cstdint>
#include <d3d11.h>
#include <vector>
#include <wrl/client.h>
#include "../../RenderPass.hpp"
#include "../../../misc/WeatherScene.hpp"

namespace Volcano::Engine::D3D11 {

// Direct3D 11 twin of the Vulkan WeatherPass: vanilla's falling rain and snow columns, rebuilt on the CPU every
// frame by WeatherScene (shared with Vulkan) and drawn blended, depth-tested and not depth-writing. Rain and snow are
// the two layers of one texture array. Setting: Graphics.WeatherRadius.
class D3D11WeatherPass : public RenderPass {
public:
    static constexpr const char* NAME = "Weather";
    static constexpr const char* VERTEX_SHADER = "weather.vert";
    static constexpr const char* FRAGMENT_SHADER = "weather.frag";

    D3D11WeatherPass() = delete;
    D3D11WeatherPass(ID3D11Device* d3dDevice, ID3D11DeviceContext* d3dContext)
        : RenderPass(NAME), device(d3dDevice), context(d3dContext) {}

    void Create(const ShaderLibrary& shaders) override;
    void Record(FrameContext& frame) override;
    void Destroy() override;
    void ReloadTextures(const ShaderLibrary& shaders) override;

private:
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;

    WeatherScene scene;
    std::vector<WeatherScene::Vertex> scratch; // The quads as built, before they are copied into the GPU buffer.

    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertexShader;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixelShader;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> inputLayout;
    Microsoft::WRL::ComPtr<ID3D11Buffer> vertexBuffer;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> textureView;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterizer;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depthState;
    Microsoft::WRL::ComPtr<ID3D11BlendState> blendState;
};

} // namespace Volcano::Engine::D3D11

#endif

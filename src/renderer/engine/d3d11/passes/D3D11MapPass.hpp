#pragma once
#ifndef VOLCANO_ENGINE_D3D11_MAP_PASS_H
#define VOLCANO_ENGINE_D3D11_MAP_PASS_H

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <cstdint>
#include <d3d11.h>
#include <unordered_map>
#include <vector>
#include <wrl/client.h>
#include "../../RenderPass.hpp"
#include "../../../misc/MapScene.hpp"

namespace Volcano {
class MapManager;
}

namespace Volcano::Engine::D3D11 {

// Direct3D 11 twin of the Vulkan MapPass: the maps hanging in item frames (Entity::mapId, pictures from
// Application::maps), one 1x1 quad per frame from the map's own 128x128 texture, which is refilled whenever the
// server sends more of the map. The first-person hand draws the held map through DrawQuads.
class D3D11MapPass : public RenderPass {
public:
    static constexpr const char* NAME = "Maps";
    static constexpr const char* VERTEX_SHADER = "map.vert";
    static constexpr const char* FRAGMENT_SHADER = "map.frag";

    D3D11MapPass() = delete;
    D3D11MapPass(ID3D11Device* d3dDevice, ID3D11DeviceContext* d3dContext)
        : RenderPass(NAME), device(d3dDevice), context(d3dContext) {}

    void Create(const ShaderLibrary& shaders) override;
    void Record(FrameContext& frame) override;
    void Destroy() override;

    // Draws these quads now, with whatever viewport is set. Brings each map's texture up to date first.
    void DrawQuads(MapManager* maps, const std::vector<MapQuad>& quads);

private:
    static constexpr size_t MAX_MAPS = 128;

    // Matches map.vert's Push block (cbuffer b0).
    struct Push {
        float viewProj[16];
        float center[4];
        float right[4];
        float up[4];
        float fog[4];
    };

    struct MapTexture
    {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
        uint64_t version = 0; // The MapManager version that is on the GPU.
    };

    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    std::unordered_map<int32_t, MapTexture> textures;

    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertexShader;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixelShader;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterizer;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depthState;
    Microsoft::WRL::ComPtr<ID3D11BlendState> blendState;
};

} // namespace Volcano::Engine::D3D11

#endif

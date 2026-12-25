#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "D3D11MapPass.hpp"
#include <cstring>
#include <stdexcept>
#include <string>
#include <glm/glm.hpp>
#include "../D3D11Shader.hpp"
#include "../../../../ApplicationDeps.hpp"
import Volcano;
#include "../../../../Logger.hpp"
#include "../../../../MapManager.hpp"

namespace Volcano::Engine::D3D11 {

namespace {

void Check(HRESULT result, const char* what)
{
    if (FAILED(result)) throw std::runtime_error(std::string("[ERROR] D3D11MapPass: ") + what + " failed.");
}

} // namespace

void D3D11MapPass::Create(const ShaderLibrary&)
{
    // Maps are scenery: if anything here fails the world still renders without them.
    try
    {
        vertexShader = CreateVertexShader(device, VERTEX_SHADER);
        pixelShader = CreatePixelShader(device, FRAGMENT_SHADER);

        D3D11_BUFFER_DESC constantDesc{};
        constantDesc.ByteWidth = (sizeof(Push) + 15u) & ~15u;
        constantDesc.Usage = D3D11_USAGE_DYNAMIC;
        constantDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        constantDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        Check(device->CreateBuffer(&constantDesc, nullptr, &constants), "CreateBuffer(constants)");

        D3D11_SAMPLER_DESC samplerDesc{};
        samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT; // A map is pixel art.
        samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.MaxAnisotropy = 1;
        samplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
        samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
        Check(device->CreateSamplerState(&samplerDesc, &sampler), "CreateSamplerState");

        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.DepthClipEnable = TRUE;
        Check(device->CreateRasterizerState(&raster, &rasterizer), "CreateRasterizerState");

        // In front of the wall it hangs on, never writing depth.
        D3D11_DEPTH_STENCIL_DESC depth{};
        depth.DepthEnable = TRUE;
        depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        depth.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        Check(device->CreateDepthStencilState(&depth, &depthState), "CreateDepthStencilState");

        D3D11_BLEND_DESC blend{}; // The picture is opaque.
        blend.RenderTarget[0].BlendEnable = FALSE;
        blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        Check(device->CreateBlendState(&blend, &blendState), "CreateBlendState");

        Log::Info("Map pass active (Direct3D 11).");
    }
    catch (const std::exception& e)
    {
        Log::Error(std::string("[WARN] Maps unavailable on Direct3D 11: ") + e.what());
        Destroy();
    }
}

void D3D11MapPass::Record(FrameContext& frame)
{
    if (!vertexShader || frame.state == nullptr || frame.state->maps == nullptr) return;
    const Engine::SceneView& scene = *frame.scene;
    if (scene.menuBackground) return;

    std::vector<MapQuad> quads;
    MapScene::CollectFrames(frame.state, scene, quads);
    DrawQuads(frame.state->maps, quads);
}

void D3D11MapPass::DrawQuads(MapManager* maps, const std::vector<MapQuad>& quads)
{
    if (!vertexShader || maps == nullptr || quads.empty()) return;

    // Bring each map's texture up to date before anything is drawn.
    for (const MapQuad& quad : quads)
    {
        MapManager::Image image;
        auto found = textures.find(quad.mapId);
        uint64_t known = found != textures.end() ? found->second.version : 0;
        if (!maps->GetIfNewer(quad.mapId, known, image)) continue;

        if (found == textures.end())
        {
            if (textures.size() >= MAX_MAPS) continue;
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = MapManager::SIZE;
            desc.Height = MapManager::SIZE;
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            MapTexture created;
            if (FAILED(device->CreateTexture2D(&desc, nullptr, &created.texture))
                || FAILED(device->CreateShaderResourceView(created.texture.Get(), nullptr, &created.view)))
            {
                Log::Error("[ERROR] Maps: couldn't create a map texture.");
                continue;
            }
            found = textures.emplace(quad.mapId, std::move(created)).first;
        }
        context->UpdateSubresource(found->second.texture.Get(), 0, nullptr, image.rgba.data(), MapManager::SIZE * 4, 0);
        found->second.version = image.version;
    }

    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->IASetInputLayout(nullptr); // The quad is made in the vertex shader.
    context->VSSetShader(vertexShader.Get(), nullptr, 0);
    context->PSSetShader(pixelShader.Get(), nullptr, 0);
    ID3D11Buffer* pushBuffer = constants.Get();
    context->VSSetConstantBuffers(0, 1, &pushBuffer);
    ID3D11SamplerState* samplerState = sampler.Get();
    context->PSSetSamplers(0, 1, &samplerState);
    context->RSSetState(rasterizer.Get());
    context->OMSetDepthStencilState(depthState.Get(), 0);
    context->OMSetBlendState(blendState.Get(), nullptr, 0xFFFFFFFF);

    for (const MapQuad& quad : quads)
    {
        auto found = textures.find(quad.mapId);
        if (found == textures.end() || found->second.version == 0) continue;

        Push push{};
        std::memcpy(push.viewProj, &quad.viewProj, sizeof(push.viewProj));
        push.center[0] = quad.center.x; push.center[1] = quad.center.y; push.center[2] = quad.center.z; push.center[3] = 1.0f;
        push.right[0] = quad.right.x; push.right[1] = quad.right.y; push.right[2] = quad.right.z;
        push.up[0] = quad.up.x; push.up[1] = quad.up.y; push.up[2] = quad.up.z;
        std::memcpy(push.fog, &quad.fog, sizeof(push.fog));
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) continue;
        std::memcpy(mapped.pData, &push, sizeof(push));
        context->Unmap(constants.Get(), 0);

        ID3D11ShaderResourceView* view = found->second.view.Get();
        context->PSSetShaderResources(0, 1, &view);
        context->Draw(6, 0);
    }

    ID3D11ShaderResourceView* none = nullptr;
    context->PSSetShaderResources(0, 1, &none);
}

void D3D11MapPass::Destroy()
{
    textures.clear();
    blendState.Reset();
    depthState.Reset();
    rasterizer.Reset();
    sampler.Reset();
    constants.Reset();
    pixelShader.Reset();
    vertexShader.Reset();
}

} // namespace Volcano::Engine::D3D11

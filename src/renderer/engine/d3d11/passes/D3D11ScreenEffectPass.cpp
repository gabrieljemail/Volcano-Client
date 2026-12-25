#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "D3D11ScreenEffectPass.hpp"
#include <cstring>
#include <stdexcept>
#include <string>
#include "../D3D11Shader.hpp"
#include "../../../../Logger.hpp"

namespace Volcano::Engine::D3D11 {

namespace {

void Check(HRESULT result, const char* what)
{
    if (FAILED(result)) throw std::runtime_error(std::string("[ERROR] D3D11ScreenEffectPass: ") + what + " failed.");
}

} // namespace

void D3D11ScreenEffectPass::Create(const ShaderLibrary&)
{
    // If anything here fails the world still renders, without overlays.
    try
    {
        vertexShader = CreateVertexShader(device, VERTEX_SHADER);
        pixelShader = CreatePixelShader(device, FRAGMENT_SHADER);

        D3D11_BUFFER_DESC constantDesc{};
        constantDesc.ByteWidth = (sizeof(ScreenEffectScene::Push) + 15u) & ~15u;
        constantDesc.Usage = D3D11_USAGE_DYNAMIC;
        constantDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        constantDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        Check(device->CreateBuffer(&constantDesc, nullptr, &constants), "CreateBuffer(constants)");

        for (size_t i = 0; i < samplers.size(); i++)
        {
            D3D11_SAMPLER_DESC samplerDesc{};
            samplerDesc.Filter = i == 0 ? D3D11_FILTER_MIN_MAG_MIP_POINT : D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
            samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP; // The water overlay scrolls.
            samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
            samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
            samplerDesc.MaxAnisotropy = 1;
            samplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
            samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
            Check(device->CreateSamplerState(&samplerDesc, &samplers[i]), "CreateSamplerState");
        }

        for (size_t i = 0; i < blendStates.size(); i++)
        {
            D3D11_BLEND_DESC desc{};
            D3D11_RENDER_TARGET_BLEND_DESC& blend = desc.RenderTarget[0];
            blend.BlendEnable = TRUE;
            blend.BlendOp = D3D11_BLEND_OP_ADD;
            blend.BlendOpAlpha = D3D11_BLEND_OP_ADD;
            blend.SrcBlendAlpha = D3D11_BLEND_ZERO; // The frame stays as opaque as it was.
            blend.DestBlendAlpha = D3D11_BLEND_ONE;
            blend.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            switch (static_cast<ScreenEffectScene::Blend>(i))
            {
            case ScreenEffectScene::Blend::Alpha:
                blend.SrcBlend = D3D11_BLEND_SRC_ALPHA;
                blend.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
                break;
            case ScreenEffectScene::Blend::Vignette:
                blend.SrcBlend = D3D11_BLEND_ZERO;
                blend.DestBlend = D3D11_BLEND_INV_SRC_COLOR;
                break;
            case ScreenEffectScene::Blend::Additive:
                blend.SrcBlend = D3D11_BLEND_ONE;
                blend.DestBlend = D3D11_BLEND_ONE;
                break;
            }
            Check(device->CreateBlendState(&desc, &blendStates[i]), "CreateBlendState");
        }

        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.DepthClipEnable = TRUE;
        Check(device->CreateRasterizerState(&raster, &rasterizer), "CreateRasterizerState");

        D3D11_DEPTH_STENCIL_DESC depth{};
        depth.DepthEnable = FALSE;
        depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        depth.DepthFunc = D3D11_COMPARISON_ALWAYS;
        Check(device->CreateDepthStencilState(&depth, &depthState), "CreateDepthStencilState");
    }
    catch (const std::exception& e)
    {
        Log::Error(std::string("[WARN] Screen overlays unavailable on Direct3D 11: ") + e.what());
        Destroy();
    }
}

void D3D11ScreenEffectPass::Record(FrameContext& frame)
{
    if (!depthState) return;
    const glm::vec2 extent(static_cast<float>(frame.extent.width), static_cast<float>(frame.extent.height));
    const std::vector<ScreenEffectScene::Quad>& quads = scene.Build(*frame.scene, extent, false);
    if (quads.empty()) return;

    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->IASetInputLayout(nullptr); // The corners come from the constants.
    context->VSSetShader(vertexShader.Get(), nullptr, 0);
    context->PSSetShader(pixelShader.Get(), nullptr, 0);
    ID3D11Buffer* buffer = constants.Get();
    context->VSSetConstantBuffers(0, 1, &buffer);
    context->RSSetState(rasterizer.Get());
    context->OMSetDepthStencilState(depthState.Get(), 0);

    for (const ScreenEffectScene::Quad& quad : quads)
    {
        ID3D11ShaderResourceView* view = ViewFor(quad.texture);
        if (view == nullptr) continue;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) continue;
        std::memcpy(mapped.pData, &quad.push, sizeof(quad.push));
        context->Unmap(buffer, 0);

        ID3D11SamplerState* sampler = samplers[scene.Textures()[quad.texture].blur ? 1 : 0].Get();
        context->PSSetShaderResources(0, 1, &view);
        context->PSSetSamplers(0, 1, &sampler);
        context->OMSetBlendState(blendStates[static_cast<size_t>(quad.blend)].Get(), nullptr, 0xFFFFFFFF);
        context->Draw(6, 0);
    }

    ID3D11ShaderResourceView* none = nullptr;
    context->PSSetShaderResources(0, 1, &none);
}

ID3D11ShaderResourceView* D3D11ScreenEffectPass::ViewFor(uint32_t index)
{
    if (index >= textures.size()) textures.resize(index + 1);
    Texture& texture = textures[index];
    if (texture.tried) return texture.view.Get();
    texture.tried = true;

    const ScreenEffectScene::Texture& source = scene.Textures()[index];
    D3D11_SUBRESOURCE_DATA data{};
    data.pSysMem = source.pixels.data();
    data.SysMemPitch = static_cast<UINT>(source.width) * 4;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(source.width);
    desc.Height = static_cast<UINT>(source.height);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; // The same gamma-space convention as the block textures.
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> image;
    if (FAILED(device->CreateTexture2D(&desc, &data, &image))
        || FAILED(device->CreateShaderResourceView(image.Get(), nullptr, &texture.view)))
    {
        texture.view.Reset();
        Log::Error("[ERROR] Couldn't upload the screen overlay " + source.path);
    }
    return texture.view.Get();
}

// The next frames read the new pack's textures as they need them.
void D3D11ScreenEffectPass::ReloadTextures(const ShaderLibrary&)
{
    textures.clear();
    scene.Reload();
}

void D3D11ScreenEffectPass::Destroy()
{
    textures.clear();
    depthState.Reset();
    rasterizer.Reset();
    for (auto& state : blendStates) state.Reset();
    for (auto& sampler : samplers) sampler.Reset();
    constants.Reset();
    pixelShader.Reset();
    vertexShader.Reset();
}

} // namespace Volcano::Engine::D3D11

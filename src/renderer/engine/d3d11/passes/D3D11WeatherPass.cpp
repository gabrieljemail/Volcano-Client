#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "D3D11WeatherPass.hpp"
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <string>
#include <glm/glm.hpp>
#include "../D3D11Shader.hpp"
#include "../../../../ApplicationDeps.hpp"
import Volcano;
#include "../../../../Logger.hpp"

namespace Volcano::Engine::D3D11 {

namespace {

void Check(HRESULT result, const char* what)
{
    if (FAILED(result)) throw std::runtime_error(std::string("[ERROR] D3D11WeatherPass: ") + what + " failed.");
}

} // namespace

void D3D11WeatherPass::Create(const ShaderLibrary&)
{
    // Weather is scenery: if anything here fails the world still renders, dry.
    try
    {
        if (!scene.LoadTextures()) return; // Logged: the pack has no usable rain.png or snow.png.

        vertexShader = CreateVertexShader(device, VERTEX_SHADER);
        pixelShader = CreatePixelShader(device, FRAGMENT_SHADER);

        const D3D11_INPUT_ELEMENT_DESC elements[] = {
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, static_cast<UINT>(offsetof(WeatherScene::Vertex, x)), D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, static_cast<UINT>(offsetof(WeatherScene::Vertex, u)), D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, static_cast<UINT>(offsetof(WeatherScene::Vertex, light)), D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 3, DXGI_FORMAT_R32_FLOAT, 0, static_cast<UINT>(offsetof(WeatherScene::Vertex, layer)), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };
        std::vector<char> bytecode = CompileShader(VERTEX_SHADER);
        Check(device->CreateInputLayout(elements, 4, bytecode.data(), bytecode.size(), &inputLayout), "CreateInputLayout");

        D3D11_BUFFER_DESC vertexDesc{};
        vertexDesc.ByteWidth = static_cast<UINT>(sizeof(WeatherScene::Vertex) * WeatherScene::MAX_VERTICES);
        vertexDesc.Usage = D3D11_USAGE_DYNAMIC;
        vertexDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        vertexDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        Check(device->CreateBuffer(&vertexDesc, nullptr, &vertexBuffer), "CreateBuffer(vertices)");

        D3D11_BUFFER_DESC constantDesc{};
        constantDesc.ByteWidth = (sizeof(WeatherScene::Push) + 15u) & ~15u;
        constantDesc.Usage = D3D11_USAGE_DYNAMIC;
        constantDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        constantDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        Check(device->CreateBuffer(&constantDesc, nullptr, &constants), "CreateBuffer(constants)");

        // Rain and snow as the two layers of an array, no mips.
        const uint32_t width = scene.TextureWidth();
        const uint32_t height = scene.TextureHeight();
        const size_t layerBytes = static_cast<size_t>(width) * height * 4;
        D3D11_SUBRESOURCE_DATA layers[WeatherScene::LAYER_COUNT]{};
        for (uint32_t layer = 0; layer < WeatherScene::LAYER_COUNT; layer++)
        {
            layers[layer].pSysMem = scene.Pixels().data() + layer * layerBytes;
            layers[layer].SysMemPitch = width * 4;
        }
        D3D11_TEXTURE2D_DESC textureDesc{};
        textureDesc.Width = width;
        textureDesc.Height = height;
        textureDesc.MipLevels = 1;
        textureDesc.ArraySize = WeatherScene::LAYER_COUNT;
        textureDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; // The same gamma-space convention as the block textures.
        textureDesc.SampleDesc.Count = 1;
        textureDesc.Usage = D3D11_USAGE_IMMUTABLE;
        textureDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        Check(device->CreateTexture2D(&textureDesc, layers, &texture), "CreateTexture2D");
        Check(device->CreateShaderResourceView(texture.Get(), nullptr, &textureView), "CreateShaderResourceView");

        // The drops scroll past the texture's edge, so it repeats.
        D3D11_SAMPLER_DESC samplerDesc{};
        samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
        samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
        samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        samplerDesc.MaxAnisotropy = 1;
        samplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
        samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
        Check(device->CreateSamplerState(&samplerDesc, &sampler), "CreateSamplerState");

        // The quads face the camera whichever way they wind.
        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.DepthClipEnable = TRUE;
        Check(device->CreateRasterizerState(&raster, &rasterizer), "CreateRasterizerState");

        // Behind terrain and entities, never writing depth.
        D3D11_DEPTH_STENCIL_DESC depth{};
        depth.DepthEnable = TRUE;
        depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        depth.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        Check(device->CreateDepthStencilState(&depth, &depthState), "CreateDepthStencilState");

        D3D11_BLEND_DESC blend{};
        blend.RenderTarget[0].BlendEnable = TRUE;
        blend.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        blend.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        blend.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        blend.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        Check(device->CreateBlendState(&blend, &blendState), "CreateBlendState");

        scratch.resize(WeatherScene::MAX_VERTICES);
        Log::Info("Weather pass active (Direct3D 11).");
    }
    catch (const std::exception& e)
    {
        Log::Error(std::string("[WARN] Weather unavailable on Direct3D 11: ") + e.what());
        Destroy();
    }
}

void D3D11WeatherPass::Record(FrameContext& frame)
{
    if (!vertexBuffer || frame.state == nullptr) return;

    uint32_t count = scene.Build(*frame.scene, frame.state->config, frame.state->world, scratch.data());
    if (count == 0) return;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(vertexBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
    std::memcpy(mapped.pData, scratch.data(), static_cast<size_t>(count) * sizeof(WeatherScene::Vertex));
    context->Unmap(vertexBuffer.Get(), 0);

    // Positions are camera-relative, so the matrix carries only the view's rotation.
    WeatherScene::Push push{};
    push.viewProj = frame.scene->proj * glm::mat4(glm::mat3(frame.scene->view));
    if (FAILED(context->Map(constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
    std::memcpy(mapped.pData, &push, sizeof(push));
    context->Unmap(constants.Get(), 0);

    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->IASetInputLayout(inputLayout.Get());
    context->VSSetShader(vertexShader.Get(), nullptr, 0);
    context->PSSetShader(pixelShader.Get(), nullptr, 0);
    ID3D11Buffer* pushBuffer = constants.Get();
    context->VSSetConstantBuffers(0, 1, &pushBuffer);
    ID3D11ShaderResourceView* view = textureView.Get();
    ID3D11SamplerState* samplerState = sampler.Get();
    context->PSSetShaderResources(0, 1, &view);
    context->PSSetSamplers(0, 1, &samplerState);
    context->RSSetState(rasterizer.Get());
    context->OMSetDepthStencilState(depthState.Get(), 0);
    context->OMSetBlendState(blendState.Get(), nullptr, 0xFFFFFFFF);

    UINT stride = sizeof(WeatherScene::Vertex);
    UINT offset = 0;
    ID3D11Buffer* vertices = vertexBuffer.Get();
    context->IASetVertexBuffers(0, 1, &vertices, &stride, &offset);
    context->Draw(count, 0);

    ID3D11ShaderResourceView* none = nullptr;
    context->PSSetShaderResources(0, 1, &none);
}

void D3D11WeatherPass::ReloadTextures(const ShaderLibrary& shaders)
{
    // The texture's size can change with the pack: rebuild the whole pass.
    Destroy();
    Create(shaders);
}

void D3D11WeatherPass::Destroy()
{
    scratch.clear();
    scratch.shrink_to_fit();
    blendState.Reset();
    depthState.Reset();
    rasterizer.Reset();
    sampler.Reset();
    textureView.Reset();
    constants.Reset();
    vertexBuffer.Reset();
    inputLayout.Reset();
    pixelShader.Reset();
    vertexShader.Reset();
}

} // namespace Volcano::Engine::D3D11

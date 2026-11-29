#include <algorithm>
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include "D3D11ModeledBEPass.hpp"
#include "../D3D11RenderEngine.hpp"
#include "../D3D11Shader.hpp"
#include "../../../../ApplicationDeps.hpp"
#include "../../../../Logger.hpp"
#include "../../../entity/models/EntityJsonModel.hpp"

namespace Volcano::Engine::D3D11 {

namespace {

constexpr const char* VERTEX_SHADER = "entity_textured.vert";
constexpr const char* FRAGMENT_SHADER = "entity_textured.frag";

} // namespace

void D3D11ModeledBEPass::Create(const ShaderLibrary& /*shaders*/)
{
    try
    {
        vertexShader = CreateVertexShader(device, VERTEX_SHADER);
        pixelShader = CreatePixelShader(device, FRAGMENT_SHADER);

        // Same layout as the textured entity pass: the mesh in slot 0, one TexturedInstance per quad in slot 1.
        auto vsCode = CompileShader(VERTEX_SHADER);
        D3D11_INPUT_ELEMENT_DESC elements[] = {
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(EntityJsonModel::Vertex, position), D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 1, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(EntityJsonModel::Vertex, normal), D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(EntityJsonModel::Vertex, uv), D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, offsetof(EntityScene::TexturedInstance, positionYaw), D3D11_INPUT_PER_INSTANCE_DATA, 1 },
            { "TEXCOORD", 4, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, offsetof(EntityScene::TexturedInstance, hurtColor), D3D11_INPUT_PER_INSTANCE_DATA, 1 },
            { "TEXCOORD", 5, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, offsetof(EntityScene::TexturedInstance, partPivot), D3D11_INPUT_PER_INSTANCE_DATA, 1 },
            { "TEXCOORD", 6, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, offsetof(EntityScene::TexturedInstance, partOffset), D3D11_INPUT_PER_INSTANCE_DATA, 1 },
            { "TEXCOORD", 7, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, offsetof(EntityScene::TexturedInstance, partRotation), D3D11_INPUT_PER_INSTANCE_DATA, 1 },
            { "TEXCOORD", 8, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, offsetof(EntityScene::TexturedInstance, bodyPose), D3D11_INPUT_PER_INSTANCE_DATA, 1 },
        };
        if (FAILED(device->CreateInputLayout(elements, static_cast<UINT>(std::size(elements)), vsCode.data(), vsCode.size(), &layout)))
            throw std::runtime_error("input layout");

        std::vector<EntityJsonModel::Vertex> vertices;
        std::vector<uint32_t> indices;
        SignTextAtlas::BuildMesh(vertices, indices);
        D3D11_BUFFER_DESC desc{};
        D3D11_SUBRESOURCE_DATA data{};
        desc.ByteWidth = static_cast<UINT>(vertices.size() * sizeof(EntityJsonModel::Vertex));
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        data.pSysMem = vertices.data();
        if (FAILED(device->CreateBuffer(&desc, &data, &vertexBuffer))) throw std::runtime_error("vertex buffer");
        desc.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint32_t));
        desc.BindFlags = D3D11_BIND_INDEX_BUFFER;
        data.pSysMem = indices.data();
        if (FAILED(device->CreateBuffer(&desc, &data, &indexBuffer))) throw std::runtime_error("index buffer");

        D3D11_BUFFER_DESC instanceDesc{};
        instanceDesc.ByteWidth = MAX_QUADS * sizeof(EntityScene::TexturedInstance);
        instanceDesc.Usage = D3D11_USAGE_DYNAMIC;
        instanceDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        instanceDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device->CreateBuffer(&instanceDesc, nullptr, &instanceBuffer))) throw std::runtime_error("instance buffer");

        D3D11_TEXTURE2D_DESC textureDesc{};
        textureDesc.Width = SignTextAtlas::WIDTH;
        textureDesc.Height = SignTextAtlas::HEIGHT;
        textureDesc.MipLevels = 1;
        textureDesc.ArraySize = 1;
        textureDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        textureDesc.SampleDesc.Count = 1;
        textureDesc.Usage = D3D11_USAGE_DYNAMIC;
        textureDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        textureDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device->CreateTexture2D(&textureDesc, nullptr, &atlasTexture))) throw std::runtime_error("atlas texture");
        if (FAILED(device->CreateShaderResourceView(atlasTexture.Get(), nullptr, &atlasView))) throw std::runtime_error("atlas view");

        D3D11_SAMPLER_DESC samplerDesc{};
        samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        samplerDesc.AddressU = samplerDesc.AddressV = samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(device->CreateSamplerState(&samplerDesc, &sampler))) throw std::runtime_error("sampler");

        D3D11_DEPTH_STENCIL_DESC depthDesc{};
        depthDesc.DepthEnable = TRUE;
        depthDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        depthDesc.DepthFunc = D3D11_COMPARISON_LESS;
        if (FAILED(device->CreateDepthStencilState(&depthDesc, &depthState))) throw std::runtime_error("depth state");

        D3D11_RASTERIZER_DESC rasterizerDesc{};
        rasterizerDesc.FillMode = D3D11_FILL_SOLID;
        rasterizerDesc.CullMode = D3D11_CULL_BACK;
        rasterizerDesc.FrontCounterClockwise = TRUE;
        rasterizerDesc.DepthClipEnable = TRUE;
        if (FAILED(device->CreateRasterizerState(&rasterizerDesc, &rasterizer))) throw std::runtime_error("rasterizer");

        ready = true;
    }
    catch (const std::exception& e)
    {
        Log::Error(std::string("[WARN] Sign text unavailable on Direct3D 11: ") + e.what());
        Destroy();
    }
}

void D3D11ModeledBEPass::Record(FrameContext& frame)
{
    if (!ready) return;
    D3D11RenderEngine* d3d = frame.engine->GetD3D11();
    if (d3d == nullptr) return;

    if (!started)
    {
        blockEntities.Start(&frame.state->world);
        started = true;
    }
    blockEntities.SetCameraPosition(frame.scene->cameraPosition);
    blockEntities.CopyDraws(draws);

    quads.clear();
    signText.BeginFrame();
    signText.Collect(draws, quads);
    if (quads.empty()) return;
    if (quads.size() > MAX_QUADS) quads.resize(MAX_QUADS);

    if (uploadedVersion != signText.Version())
    {
        D3D11_MAPPED_SUBRESOURCE atlasMapped{};
        if (SUCCEEDED(context->Map(atlasTexture.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &atlasMapped)))
        {
            const size_t rowBytes = static_cast<size_t>(SignTextAtlas::WIDTH) * 4;
            for (int y = 0; y < SignTextAtlas::HEIGHT; y++)
            {
                std::memcpy(static_cast<uint8_t*>(atlasMapped.pData) + static_cast<size_t>(y) * atlasMapped.RowPitch,
                    signText.Pixels() + static_cast<size_t>(y) * rowBytes, rowBytes);
            }
            context->Unmap(atlasTexture.Get(), 0);
            uploadedVersion = signText.Version();
        }
    }

    // Sorted by index range so equal quads would batch; every quad is its own slot, so one draw each.
    std::sort(quads.begin(), quads.end(), [](const SignTextAtlas::Quad& a, const SignTextAtlas::Quad& b)
    {
        return a.firstIndex < b.firstIndex;
    });

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(instanceBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
    auto* destination = static_cast<EntityScene::TexturedInstance*>(mapped.pData);
    for (size_t i = 0; i < quads.size(); i++)
    {
        EntityScene::TexturedInstance instance{};
        instance.positionYaw = glm::vec4(quads[i].position, quads[i].yaw);
        instance.partOffset = glm::vec4(0.0f, 0.0f, 0.0f,
            quads[i].glowing ? 255.0f : EntityScene::EntityLight(frame.state, quads[i].position));
        destination[i] = instance;
    }
    context->Unmap(instanceBuffer.Get(), 0);

    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->IASetInputLayout(layout.Get());
    context->VSSetShader(vertexShader.Get(), nullptr, 0);
    context->PSSetShader(pixelShader.Get(), nullptr, 0);
    ID3D11Buffer* camera = d3d->GetCameraConstantBuffer();
    context->VSSetConstantBuffers(0, 1, &camera);
    context->PSSetConstantBuffers(0, 1, &camera);
    ID3D11SamplerState* samplers[1] = { sampler.Get() };
    context->PSSetSamplers(0, 1, samplers);
    ID3D11ShaderResourceView* views[1] = { atlasView.Get() };
    context->PSSetShaderResources(0, 1, views);
    context->RSSetState(rasterizer.Get());
    context->OMSetDepthStencilState(depthState.Get(), 0);
    context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);

    ID3D11Buffer* buffers[2] = { vertexBuffer.Get(), instanceBuffer.Get() };
    UINT strides[2] = { sizeof(EntityJsonModel::Vertex), sizeof(EntityScene::TexturedInstance) };
    UINT offsets[2] = { 0, 0 };
    context->IASetVertexBuffers(0, 2, buffers, strides, offsets);
    context->IASetIndexBuffer(indexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);

    // Runs of quads with the same slot (never today) would share a draw; each is its own instance record.
    for (size_t i = 0; i < quads.size(); i++)
        context->DrawIndexedInstanced(6, 1, quads[i].firstIndex, 0, static_cast<UINT>(i));

    if (frame.state->debugHudVisible) frame.state->trianglesDrawn[Application::TRIANGLES_ENTITY] += quads.size() * 2;

    ID3D11ShaderResourceView* none[1] = { nullptr };
    context->PSSetShaderResources(0, 1, none);
}

void D3D11ModeledBEPass::Destroy()
{
    blockEntities.Stop();
    started = false;
    ready = false;
    uploadedVersion = 0;
    vertexShader.Reset();
    pixelShader.Reset();
    layout.Reset();
    vertexBuffer.Reset();
    indexBuffer.Reset();
    instanceBuffer.Reset();
    atlasView.Reset();
    atlasTexture.Reset();
    sampler.Reset();
    depthState.Reset();
    rasterizer.Reset();
}

} // namespace Volcano::Engine::D3D11

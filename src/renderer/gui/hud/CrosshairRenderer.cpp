#include "CrosshairRenderer.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <exception>
#include <mutex>
#include <optional>
#include <string>
#include <imgui.h>
#include <imgui_impl_vulkan.h>
#include "ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif
#include "Logger.hpp"
#include "PvpStyle.hpp"
#include "../../VulkanInit.hpp"
#include "../../engine/ShaderLibrary.hpp"
#include "../../entity/models/EntityRegistry.hpp"
#include "../../../interaction/InteractionManager.hpp"

namespace Volcano::GUI {

namespace {

ImU32 ToImColor(uint32_t rgb)
{
    return IM_COL32(rgb >> 16 & 0xFF, rgb >> 8 & 0xFF, rgb & 0xFF, 0xFF);
}

} // namespace

bool CrosshairRenderer::Enabled()
{
    if (state->config->GetVersion() != configVersion) Refresh();
    return custom;
}

void CrosshairRenderer::Refresh()
{
    Config* config = state->config;
    configVersion = config->GetVersion();
    auto number = [config](const char* key, uint32_t fallback)
    {
        return static_cast<int>(std::min(std::get<uint32_t>(config->Get(key, fallback)), 1000u));
    };
    auto toggle = [config](const char* key) { return std::get<bool>(config->Get(key, false)); };

    custom = toggle("Crosshair.Custom");
    shape.kind = static_cast<CrosshairShape::Kind>(
        std::min(number("Crosshair.Shape", 0), static_cast<int>(CrosshairShape::Kind::Dot)));
    shape.size = number("Crosshair.Size", 7);
    shape.gap = number("Crosshair.Gap", 0);
    shape.thickness = number("Crosshair.Thickness", 1);
    shape.dot = toggle("Crosshair.Dot");
    outline = toggle("Crosshair.Outline");
    color = static_cast<uint32_t>(number("Crosshair.Color", 0));
    entityColor = static_cast<uint32_t>(number("Crosshair.EntityColor", 0));

    CrosshairMask mask = shape.Mask();
    shapeRuns = mask.Runs();
    rimRuns = outline ? mask.Rim().Runs() : std::vector<CrosshairMask::Run>();
}

bool CrosshairRenderer::OnLivingEntity() const
{
    std::optional<uint32_t> target = state->interaction != nullptr ? state->interaction->GetTargetedEntity() : std::nullopt;
    if (!target) return false;
    std::lock_guard<std::mutex> lock(state->entitiesMutex);
    const Entity* entity = state->FindEntity(*target);
    if (entity == nullptr) return false;
    const EntityRegistry::EntityTypeInfo* info = EntityRegistry::Lookup(entity->type);
    return info != nullptr && info->IsLiving();
}

void CrosshairRenderer::Draw(ImDrawList* drawList, float unit)
{
    const ImGuiIO& io = ImGui::GetIO();
    const float density = io.DisplayFramebufferScale.x > 0.0f ? io.DisplayFramebufferScale.x : 1.0f;
    // On whole screen pixels, so every line is equally thick.
    const float pixel = std::max(1.0f, std::round(unit * density));
    const float left = std::floor((io.DisplaySize.x * density - pixel) * 0.5f);
    const float top = std::floor((io.DisplaySize.y * density - pixel) * 0.5f);
    auto fill = [&](const std::vector<CrosshairMask::Run>& runs, ImU32 fillColor)
    {
        for (const CrosshairMask::Run& run : runs)
        {
            float y = top + static_cast<float>(run.y) * pixel;
            drawList->AddRectFilled(ImVec2((left + static_cast<float>(run.x0) * pixel) / density, y / density),
                ImVec2((left + static_cast<float>(run.x1) * pixel) / density, (y + pixel) / density), fillColor);
        }
    };

    // Both lists of colors as one: 0 inverts, then the palette.
    uint32_t picked = entityColor > 0 && OnLivingEntity() ? entityColor - 1 : color;
    fill(rimRuns, IM_COL32_BLACK);
    if (picked > 0)
    {
        fill(shapeRuns, ToImColor(PvpColor::At(picked - 1).rgb));
        return;
    }
    if (!invertFailed) drawList->AddCallback(BeginInvert, this);
    fill(shapeRuns, IM_COL32_WHITE);
    if (!invertFailed) drawList->AddCallback(ImGui::GetPlatformIO().DrawCallback_ResetRenderState, nullptr);
}

// Vanilla's crosshair pipeline: white becomes one minus what is under it.
void CrosshairRenderer::BeginInvert(const ImDrawList* /*list*/, const ImDrawCmd* command)
{
    auto* self = static_cast<CrosshairRenderer*>(command->UserCallbackData);
    void* renderState = ImGui::GetPlatformIO().Renderer_RenderState;
    if (self == nullptr || renderState == nullptr) return;

    if (self->renderPass != VK_NULL_HANDLE)
    {
        auto* vulkan = static_cast<ImGui_ImplVulkan_RenderState*>(renderState);
        if (self->invertPipeline == VK_NULL_HANDLE && !self->invertFailed)
        {
            self->invertFailed = !self->CreateInvertPipeline(vulkan->PipelineLayout);
        }
        if (self->invertPipeline == VK_NULL_HANDLE) return;
        vkCmdBindPipeline(vulkan->CommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, self->invertPipeline);
        return;
    }
#ifdef _WIN32
    self->BeginInvertD3D11(renderState);
#endif
}

// ImGui's pipeline without its texture and with the inverting blend. It shares ImGui's layout, so what ImGui pushed
// (the projection) stays valid.
bool CrosshairRenderer::CreateInvertPipeline(VkPipelineLayout layout)
{
    VkDevice device = GetDevice();
    VkShaderModule vertex = VK_NULL_HANDLE;
    VkShaderModule fragment = VK_NULL_HANDLE;
    try
    {
        Engine::ShaderLibrary shaders;
        vertex = CreateShaderModule(shaders, "crosshair.vert");
        fragment = CreateShaderModule(shaders, "crosshair.frag");
    }
    catch (const std::exception& e)
    {
        Log::Error(std::string("Crosshair: ") + e.what());
        if (vertex != VK_NULL_HANDLE) vkDestroyShaderModule(device, vertex, nullptr);
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertex;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment;
    stages[0].pName = stages[1].pName = "main";

    VkVertexInputBindingDescription binding{ 0, sizeof(ImDrawVert), VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription attributes[] = {
        { 0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(ImDrawVert, pos) },
        { 1, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(ImDrawVert, col) },
    };
    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = 1;
    vertexInput.pVertexBindingDescriptions = &binding;
    vertexInput.vertexAttributeDescriptionCount = 2;
    vertexInput.pVertexAttributeDescriptions = attributes;

    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewport{};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkDynamicState dynamicStates[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.cullMode = VK_CULL_MODE_NONE;
    rasterizer.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;

    VkPipelineColorBlendAttachmentState blend{};
    blend.blendEnable = VK_TRUE;
    blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    blend.alphaBlendOp = VK_BLEND_OP_ADD;
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT
        | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blending{};
    blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blending.attachmentCount = 1;
    blending.pAttachments = &blend;

    VkGraphicsPipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &vertexInput;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &rasterizer;
    info.pMultisampleState = &multisampling;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &blending;
    info.pDynamicState = &dynamic;
    info.layout = layout;
    info.renderPass = renderPass;
    VkResult result = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &invertPipeline);
    vkDestroyShaderModule(device, fragment, nullptr);
    vkDestroyShaderModule(device, vertex, nullptr);
    if (result == VK_SUCCESS) return true;

    invertPipeline = VK_NULL_HANDLE;
    Log::Error("Crosshair: could not create the inverted pipeline");
    return false;
}

void CrosshairRenderer::Shutdown()
{
    if (invertPipeline != VK_NULL_HANDLE)
    {
        vkDestroyPipeline(GetDevice(), invertPipeline, nullptr);
        invertPipeline = VK_NULL_HANDLE;
    }
#ifdef _WIN32
    ReleaseD3D11();
#endif
}

} // namespace Volcano::GUI

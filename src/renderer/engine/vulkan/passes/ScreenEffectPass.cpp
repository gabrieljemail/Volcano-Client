#include <cstring>
#include <stdexcept>
#include "ScreenEffectPass.hpp"
#include "../../ShaderLibrary.hpp"
#include "../../../VulkanInit.hpp"
#include "../../../../Logger.hpp"

namespace Volcano::Engine::Passes {

void ScreenEffectPass::Create(const ShaderLibrary& shaders)
{
    try
    {
        CreateDescriptors();
        CreatePipelines(shaders);
    }
    catch (...)
    {
        Destroy();
        throw;
    }
}

void ScreenEffectPass::ReloadShaders(const ShaderLibrary& shaders)
{
    if (setLayout == VK_NULL_HANDLE) return;
    DestroyPipelines();
    CreatePipelines(shaders);
}

// The next frames read the new pack's textures as they need them (the GPU is idle here).
void ScreenEffectPass::ReloadTextures(const ShaderLibrary& /*shaders*/)
{
    DestroyTextures();
    scene.Reload();
}

void ScreenEffectPass::Record(FrameContext& frame)
{
    if (pipelineLayout == VK_NULL_HANDLE) return;
    const glm::vec2 extent(static_cast<float>(frame.extent.width), static_cast<float>(frame.extent.height));

    VkCommandBuffer cmd = frame.commandBuffer;
    VkPipeline bound = VK_NULL_HANDLE;
    for (const ScreenEffectScene::Quad& quad : scene.Build(*frame.scene, extent, true))
    {
        VkDescriptorSet set = SetFor(quad.texture);
        if (set == VK_NULL_HANDLE) continue;
        VkPipeline pipeline = pipelines[static_cast<size_t>(quad.blend)];
        if (pipeline != bound) vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        bound = pipeline;
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 0, 1, &set, 0, nullptr);
        vkCmdPushConstants(cmd, pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(quad.push), &quad.push);
        vkCmdDraw(cmd, 6, 1, 0, 0);
    }
}

VkDescriptorSet ScreenEffectPass::SetFor(uint32_t index)
{
    if (index >= textures.size()) textures.resize(index + 1);
    Texture& texture = textures[index];
    if (!texture.tried)
    {
        texture.tried = true;
        if (!Upload(scene.Textures()[index], texture))
            Log::Error("[ERROR] Couldn't upload the screen overlay " + scene.Textures()[index].path);
    }
    return texture.set;
}

bool ScreenEffectPass::Upload(const ScreenEffectScene::Texture& source, Texture& texture)
{
    const VkExtent3D size{ static_cast<uint32_t>(source.width), static_cast<uint32_t>(source.height), 1 };

    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = source.pixels.size();
    bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VmaAllocationCreateInfo stagingAlloc{};
    stagingAlloc.usage = VMA_MEMORY_USAGE_AUTO;
    stagingAlloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    VkBuffer staging = VK_NULL_HANDLE;
    VmaAllocation stagingAllocation = VK_NULL_HANDLE;
    if (vmaCreateBuffer(vmaAllocator, &bufferInfo, &stagingAlloc, &staging, &stagingAllocation, nullptr) != VK_SUCCESS)
        return false;
    void* mapped = nullptr;
    vmaMapMemory(vmaAllocator, stagingAllocation, &mapped);
    std::memcpy(mapped, source.pixels.data(), source.pixels.size());
    vmaUnmapMemory(vmaAllocator, stagingAllocation);

    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = VK_FORMAT_R8G8B8A8_UNORM; // The same gamma-space convention as the block textures.
    imageInfo.extent = size;
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo imageAlloc{};
    imageAlloc.usage = VMA_MEMORY_USAGE_GPU_ONLY;
    if (vmaCreateImage(vmaAllocator, &imageInfo, &imageAlloc, &texture.image, &texture.allocation, nullptr) != VK_SUCCESS)
    {
        texture.image = VK_NULL_HANDLE;
        vmaDestroyBuffer(vmaAllocator, staging, stagingAllocation);
        return false;
    }

    VkBufferImageCopy region{};
    region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.imageExtent = size;
    VkCommandBuffer cmd = BeginOneShotCommands();
    TransitionImageLayout(cmd, texture.image, 0, 1, 0, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vkCmdCopyBufferToImage(cmd, staging, texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    TransitionImageLayout(cmd, texture.image, 0, 1, 0, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    EndOneShotCommands(cmd);
    vmaDestroyBuffer(vmaAllocator, staging, stagingAllocation);

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = texture.image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
    viewInfo.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    if (vkCreateImageView(GetDevice(), &viewInfo, nullptr, &texture.view) != VK_SUCCESS)
    {
        texture.view = VK_NULL_HANDLE;
        return false; // DestroyTextures frees the image.
    }

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = descriptorPool;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &setLayout;
    if (vkAllocateDescriptorSets(GetDevice(), &allocInfo, &texture.set) != VK_SUCCESS)
    {
        texture.set = VK_NULL_HANDLE;
        return false;
    }
    VkDescriptorImageInfo imageDescriptor{ samplers[source.blur ? 1 : 0], texture.view,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = texture.set;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &imageDescriptor;
    vkUpdateDescriptorSets(GetDevice(), 1, &write, 0, nullptr);
    return true;
}

void ScreenEffectPass::DestroyTextures()
{
    VkDevice dev = GetDevice();
    for (Texture& texture : textures)
    {
        if (texture.view != VK_NULL_HANDLE) vkDestroyImageView(dev, texture.view, nullptr);
        if (texture.image != VK_NULL_HANDLE) vmaDestroyImage(vmaAllocator, texture.image, texture.allocation);
    }
    textures.clear();
    if (descriptorPool != VK_NULL_HANDLE) vkResetDescriptorPool(dev, descriptorPool, 0);
}

void ScreenEffectPass::CreateDescriptors()
{
    VkDevice dev = GetDevice();

    for (size_t i = 0; i < samplers.size(); i++)
    {
        const VkFilter filter = i == 0 ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        VkSamplerCreateInfo samplerInfo{};
        samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        samplerInfo.magFilter = filter;
        samplerInfo.minFilter = filter;
        samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT; // The water overlay scrolls.
        samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        samplerInfo.maxAnisotropy = 1.0f;
        if (vkCreateSampler(dev, &samplerInfo, nullptr, &samplers[i]) != VK_SUCCESS)
        {
            samplers[i] = VK_NULL_HANDLE;
            throw std::runtime_error("[ERROR] Failed to create the screen effect samplers.");
        }
    }

    VkDescriptorSetLayoutBinding binding{};
    binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings = &binding;
    if (vkCreateDescriptorSetLayout(dev, &layoutInfo, nullptr, &setLayout) != VK_SUCCESS)
    {
        setLayout = VK_NULL_HANDLE;
        throw std::runtime_error("[ERROR] Failed to create the screen effect descriptor set layout.");
    }

    VkDescriptorPoolSize poolSize{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, MAX_TEXTURES };
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = MAX_TEXTURES;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;
    if (vkCreateDescriptorPool(dev, &poolInfo, nullptr, &descriptorPool) != VK_SUCCESS)
    {
        descriptorPool = VK_NULL_HANDLE;
        throw std::runtime_error("[ERROR] Failed to create the screen effect descriptor pool.");
    }
}

void ScreenEffectPass::CreatePipelines(const ShaderLibrary& shaders)
{
    VkDevice dev = GetDevice();
    VkShaderModule vertModule = CreateShaderModule(shaders, VERTEX_SHADER);
    VkShaderModule fragModule = VK_NULL_HANDLE;
    try
    {
        fragModule = CreateShaderModule(shaders, FRAGMENT_SHADER);
    }
    catch (...)
    {
        vkDestroyShaderModule(dev, vertModule, nullptr);
        throw;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertModule;
    stages[0].pName = "main";
    stages[1] = stages[0];
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragModule;

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkDynamicState dynamicStates[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = 2;
    dynamicState.pDynamicStates = dynamicStates;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.cullMode = VK_CULL_MODE_NONE;
    rasterizer.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    // Over everything, and never in the depth the Hi-Z pyramid is built from.
    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthCompareOp = VK_COMPARE_OP_ALWAYS;

    VkPushConstantRange pushRange{ VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ScreenEffectScene::Push) };
    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &setLayout;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushRange;
    VkResult result = vkCreatePipelineLayout(dev, &layoutInfo, nullptr, &pipelineLayout);
    if (result != VK_SUCCESS) pipelineLayout = VK_NULL_HANDLE;

    for (size_t i = 0; i < pipelines.size() && result == VK_SUCCESS; i++)
    {
        VkPipelineColorBlendAttachmentState blend{};
        blend.blendEnable = VK_TRUE;
        blend.colorBlendOp = VK_BLEND_OP_ADD;
        blend.alphaBlendOp = VK_BLEND_OP_ADD;
        blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO; // The frame stays as opaque as it was.
        blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT
            | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        switch (static_cast<ScreenEffectScene::Blend>(i))
        {
        case ScreenEffectScene::Blend::Alpha:
            blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            break;
        case ScreenEffectScene::Blend::Vignette:
            blend.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
            blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
            break;
        case ScreenEffectScene::Blend::Additive:
            blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            break;
        }
        VkPipelineColorBlendStateCreateInfo colorBlending{};
        colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        colorBlending.attachmentCount = 1;
        colorBlending.pAttachments = &blend;

        VkGraphicsPipelineCreateInfo pipelineInfo{};
        pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        pipelineInfo.stageCount = 2;
        pipelineInfo.pStages = stages;
        pipelineInfo.pVertexInputState = &vertexInput;
        pipelineInfo.pInputAssemblyState = &inputAssembly;
        pipelineInfo.pViewportState = &viewportState;
        pipelineInfo.pRasterizationState = &rasterizer;
        pipelineInfo.pMultisampleState = &multisampling;
        pipelineInfo.pDepthStencilState = &depthStencil;
        pipelineInfo.pColorBlendState = &colorBlending;
        pipelineInfo.pDynamicState = &dynamicState;
        pipelineInfo.layout = pipelineLayout;
        pipelineInfo.renderPass = renderPass;
        result = vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipelines[i]);
        if (result != VK_SUCCESS) pipelines[i] = VK_NULL_HANDLE;
    }

    vkDestroyShaderModule(dev, fragModule, nullptr);
    vkDestroyShaderModule(dev, vertModule, nullptr);

    if (result != VK_SUCCESS)
    {
        DestroyPipelines();
        throw std::runtime_error("[ERROR] Failed to create the screen effect pipelines.");
    }
}

void ScreenEffectPass::DestroyPipelines()
{
    VkDevice dev = GetDevice();
    for (VkPipeline& pipeline : pipelines)
    {
        if (pipeline != VK_NULL_HANDLE) vkDestroyPipeline(dev, pipeline, nullptr);
        pipeline = VK_NULL_HANDLE;
    }
    if (pipelineLayout != VK_NULL_HANDLE) vkDestroyPipelineLayout(dev, pipelineLayout, nullptr);
    pipelineLayout = VK_NULL_HANDLE;
}

void ScreenEffectPass::Destroy()
{
    VkDevice dev = GetDevice();
    DestroyPipelines();
    DestroyTextures();
    if (descriptorPool != VK_NULL_HANDLE) vkDestroyDescriptorPool(dev, descriptorPool, nullptr); // Frees the sets too.
    if (setLayout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(dev, setLayout, nullptr);
    for (VkSampler& sampler : samplers)
    {
        if (sampler != VK_NULL_HANDLE) vkDestroySampler(dev, sampler, nullptr);
        sampler = VK_NULL_HANDLE;
    }
    descriptorPool = VK_NULL_HANDLE;
    setLayout = VK_NULL_HANDLE;
}

} // namespace Volcano::Engine::Passes

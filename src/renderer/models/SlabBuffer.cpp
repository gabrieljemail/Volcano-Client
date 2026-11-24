#include "SlabBuffer.hpp"
#include "SlabBufferVulkan.hpp"
#ifdef _WIN32
#include "SlabBufferD3D11.hpp"
#endif

namespace Volcano {

namespace {

SlabBufferBackend activeBackend = SlabBufferBackend::Vulkan;

} // namespace

void SetSlabBufferBackend(SlabBufferBackend backend)
{
    activeBackend = backend;
}

std::unique_ptr<SlabBuffer> CreateSlabBuffer()
{
#ifdef _WIN32
    if (activeBackend == SlabBufferBackend::D3D11) return std::make_unique<SlabBufferD3D11>();
#endif
    return std::make_unique<SlabBufferVulkan>();
}

} // namespace Volcano

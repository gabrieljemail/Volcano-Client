#include "BillboardScene.hpp"

namespace Volcano {

bool BillboardScene::Add(const Billboard& billboard, const glm::vec3& cameraPosition)
{
    if (instances.size() >= MAX_BILLBOARDS) return false;

    const glm::vec3 relative = billboard.position - cameraPosition;
    instances.push_back(BillboardInstance{
        glm::vec4(relative, billboard.size),
        billboard.color,
        billboard.uv,
        glm::vec4(static_cast<float>(billboard.layer), billboard.roll, static_cast<float>(billboard.constraint),
            billboard.size > 0.0f ? billboard.height / billboard.size : 0.0f),
        billboard.fog,
    });
    return true;
}

} // namespace Volcano

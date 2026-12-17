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
        glm::vec4(static_cast<float>(billboard.layer), billboard.roll, static_cast<float>(billboard.constraint), 0.0f),
    });
    return true;
}

} // namespace Volcano

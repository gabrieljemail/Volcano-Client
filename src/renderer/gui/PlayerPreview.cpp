#include "PlayerPreview.hpp"
#include <algorithm>
#include <cmath>
#include <mutex>
#include <string>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include "../entity/models/EntityJsonModel.hpp"

namespace Volcano::GUI {

namespace {

constexpr const char* MODEL_DIR = "resources/volcano/models/entity/";
constexpr float PLAYER_MODEL_SCALE = 0.9375f; // PlayerRenderer's scale, which the model files don't carry.
constexpr float BOX_WIDTH = 49.0f;            // The box vanilla draws the player in, in GUI units.
constexpr float BOX_HEIGHT = 70.0f;
constexpr float PIXELS_PER_BLOCK = 30.0f;     // InventoryScreen passes size 30.
constexpr float FEET_DROP = 0.9f + 0.0625f;   // Half the 1.8 block bounding box plus vanilla's offset: feet below the box's middle.
constexpr int SUPERSAMPLE = 2;

struct Layer {
    std::vector<EntityJsonModel::Vertex> vertices;
    std::vector<uint32_t> indices;
    EntityJsonModel::MeshInfo info;
};

struct PlayerMesh {
    Layer base;
    Layer overlay;
};

struct Meshes {
    PlayerMesh wide;
    PlayerMesh slim;
    bool loaded = false;
    bool failed = false;
};

std::mutex meshMutex;
Meshes meshes;

bool BuildLayer(const std::string& file, Layer& layer)
{
    EntityJsonModel::ModelDef model = EntityJsonModel::Load(std::string(MODEL_DIR) + file);
    layer.info = EntityJsonModel::BuildMesh(model, layer.vertices, layer.indices, PLAYER_MODEL_SCALE);
    return true;
}

bool EnsureMeshes()
{
    std::lock_guard<std::mutex> lock(meshMutex);
    if (meshes.loaded) return true;
    if (meshes.failed) return false;
    try
    {
        BuildLayer("player.json", meshes.wide.base);
        BuildLayer("player_overlay.json", meshes.wide.overlay);
        BuildLayer("player_slim.json", meshes.slim.base);
        BuildLayer("player_overlay_slim.json", meshes.slim.overlay);
        meshes.loaded = true;
    }
    catch (const std::exception&)
    {
        meshes.failed = true;
    }
    return meshes.loaded;
}

struct Target {
    int width = 0;
    int height = 0;
    std::vector<float> depth;
    std::vector<uint8_t> color; // RGBA, straight alpha (the pixels are opaque or untouched).
};

struct Camera {
    float scale = 0.0f;   // Pixels (at the supersampled size) per block.
    float centerX = 0.0f; // Screen position of the world origin (the feet).
    float feetY = 0.0f;
};

// Rotation about X (pitch) and Y (yaw), as the matrices vanilla's quaternions make.
glm::mat3 RotateX(float radians) { return glm::mat3(glm::rotate(glm::mat4(1.0f), radians, glm::vec3(1, 0, 0))); }
glm::mat3 RotateY(float radians) { return glm::mat3(glm::rotate(glm::mat4(1.0f), radians, glm::vec3(0, 1, 0))); }

void DrawTriangle(Target& target, const Camera& camera, const glm::vec3 p[3], const glm::vec2 uv[3], float light,
    const uint8_t* skin, bool cutout)
{
    // Orthographic: the viewer is on +Z looking toward -Z, screen x runs with world +X and screen y against world +Y.
    glm::vec2 s[3];
    for (int i = 0; i < 3; i++)
    {
        s[i] = glm::vec2(camera.centerX + p[i].x * camera.scale, camera.feetY - p[i].y * camera.scale);
    }

    float area = (s[1].x - s[0].x) * (s[2].y - s[0].y) - (s[2].x - s[0].x) * (s[1].y - s[0].y);
    if (std::abs(area) < 1e-6f) return;

    int minX = std::max(0, static_cast<int>(std::floor(std::min({ s[0].x, s[1].x, s[2].x }))));
    int maxX = std::min(target.width - 1, static_cast<int>(std::ceil(std::max({ s[0].x, s[1].x, s[2].x }))));
    int minY = std::max(0, static_cast<int>(std::floor(std::min({ s[0].y, s[1].y, s[2].y }))));
    int maxY = std::min(target.height - 1, static_cast<int>(std::ceil(std::max({ s[0].y, s[1].y, s[2].y }))));

    for (int y = minY; y <= maxY; y++)
    {
        for (int x = minX; x <= maxX; x++)
        {
            glm::vec2 q(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
            float w0 = ((s[1].x - q.x) * (s[2].y - q.y) - (s[2].x - q.x) * (s[1].y - q.y)) / area;
            float w1 = ((s[2].x - q.x) * (s[0].y - q.y) - (s[0].x - q.x) * (s[2].y - q.y)) / area;
            float w2 = 1.0f - w0 - w1;
            if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;

            float z = w0 * p[0].z + w1 * p[1].z + w2 * p[2].z;
            size_t pixel = static_cast<size_t>(y) * static_cast<size_t>(target.width) + static_cast<size_t>(x);
            if (z <= target.depth[pixel]) continue;

            glm::vec2 t = w0 * uv[0] + w1 * uv[1] + w2 * uv[2];
            int tx = std::clamp(static_cast<int>(std::floor(t.x * 64.0f)), 0, 63);
            int ty = std::clamp(static_cast<int>(std::floor(t.y * 64.0f)), 0, 63);
            const uint8_t* texel = skin + (static_cast<size_t>(ty) * 64 + static_cast<size_t>(tx)) * 4;
            if (cutout && texel[3] < 128) continue;

            target.depth[pixel] = z;
            uint8_t* out = target.color.data() + pixel * 4;
            for (int c = 0; c < 3; c++) out[c] = static_cast<uint8_t>(std::min(255.0f, static_cast<float>(texel[c]) * light + 0.5f));
            out[3] = 255;
        }
    }
}

struct Pose {
    glm::mat3 body;    // Whole figure: the lean toward the mouse and the body's turn.
    glm::mat3 head;    // Extra rotation of the head about the neck.
};

void DrawLayer(Target& target, const Camera& camera, const Layer& layer, const Pose& pose, const uint8_t* skin, bool cutout)
{
    const glm::vec3 lightDirection = glm::normalize(glm::vec3(0.2f, 0.5f, 1.0f));

    for (const EntityJsonModel::PartInfo& part : layer.info.parts)
    {
        bool isHead = part.name == "head";
        for (uint32_t i = part.firstIndex; i + 2 < part.firstIndex + part.indexCount; i += 3)
        {
            glm::vec3 p[3];
            glm::vec2 uv[3];
            glm::vec3 normal(0.0f);
            for (int k = 0; k < 3; k++)
            {
                const EntityJsonModel::Vertex& vertex = layer.vertices[layer.indices[i + static_cast<uint32_t>(k)]];
                glm::vec3 position = vertex.position;
                glm::vec3 n = vertex.normal;
                if (isHead)
                {
                    position = part.pivot + pose.head * (position - part.pivot);
                    n = pose.head * n;
                }
                p[k] = pose.body * position;
                normal = pose.body * n;
                uv[k] = vertex.uv;
            }
            if (normal.z <= 0.0f) continue; // Facing away from the viewer.

            float light = 0.45f + 0.55f * std::max(0.0f, glm::dot(glm::normalize(normal), lightDirection));
            DrawTriangle(target, camera, p, uv, light, skin, cutout);
        }
    }
}

} // namespace

bool PlayerPreview::Render(const uint8_t* skin, bool slim, int width, int height, float pixelsPerUnit, const Look& look,
    std::vector<uint8_t>& rgba)
{
    if (skin == nullptr || width < 1 || height < 1 || !EnsureMeshes()) return false;
    const PlayerMesh& mesh = slim ? meshes.slim : meshes.wide;

    // Vanilla: xAngle = atan((centerX - mouseX) / 40), yAngle = atan((centerY - mouseY) / 40) (degrees below).
    // The body turns 20 degrees per unit of xAngle, the head a further 20 relative to it, and the head and the whole
    // figure pitch 20 per unit of yAngle (the figure about its feet).
    constexpr float RAD = 3.14159265358979f / 180.0f;
    float yawBody = std::atan(look.mouseDx / 40.0f) * 20.0f * RAD;
    float yawHead = yawBody;
    float pitch = -std::atan(-look.mouseDy / 40.0f) * 20.0f * RAD;

    Pose pose;
    pose.body = RotateX(pitch) * RotateY(yawBody);
    pose.head = RotateY(yawHead) * RotateX(pitch);

    Target target;
    target.width = width * SUPERSAMPLE;
    target.height = height * SUPERSAMPLE;
    target.depth.assign(static_cast<size_t>(target.width) * static_cast<size_t>(target.height), -1e9f);
    target.color.assign(static_cast<size_t>(target.width) * static_cast<size_t>(target.height) * 4, 0);

    float scale = pixelsPerUnit * static_cast<float>(SUPERSAMPLE);
    Camera camera;
    camera.scale = PIXELS_PER_BLOCK * scale;
    camera.centerX = static_cast<float>(target.width) * 0.5f;
    camera.feetY = static_cast<float>(target.height) * 0.5f + FEET_DROP * PIXELS_PER_BLOCK * scale;

    DrawLayer(target, camera, mesh.base, pose, skin, false);
    DrawLayer(target, camera, mesh.overlay, pose, skin, true);

    // Average each block of samples down to a pixel.
    rgba.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 0);
    for (int y = 0; y < height; y++)
    {
        for (int x = 0; x < width; x++)
        {
            float sum[3] = { 0, 0, 0 };
            int covered = 0;
            for (int sy = 0; sy < SUPERSAMPLE; sy++)
            {
                for (int sx = 0; sx < SUPERSAMPLE; sx++)
                {
                    const uint8_t* c = target.color.data()
                        + (static_cast<size_t>(y * SUPERSAMPLE + sy) * static_cast<size_t>(target.width) + static_cast<size_t>(x * SUPERSAMPLE + sx)) * 4;
                    if (c[3] == 0) continue;
                    for (int k = 0; k < 3; k++) sum[k] += static_cast<float>(c[k]);
                    covered++;
                }
            }
            if (covered == 0) continue;
            uint8_t* out = rgba.data() + (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4;
            for (int k = 0; k < 3; k++) out[k] = static_cast<uint8_t>(sum[k] / static_cast<float>(covered) + 0.5f);
            out[3] = static_cast<uint8_t>(255 * covered / (SUPERSAMPLE * SUPERSAMPLE));
        }
    }
    return true;
}

void PlayerPreview::ClearCache()
{
    std::lock_guard<std::mutex> lock(meshMutex);
    meshes = Meshes{};
}

} // namespace Volcano::GUI

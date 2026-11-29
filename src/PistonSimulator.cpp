#include "PistonSimulator.hpp"

#include <algorithm>
#include <cmath>
#include "renderer/terrain/models/World.hpp"

namespace Volcano {

namespace {

constexpr double PROGRESS_STEP = 0.5;   // A moving_piston block advances half a block per tick.
constexpr double PUSH_MARGIN = 0.01;    // Vanilla pushes this much past the contact.
constexpr double MAX_PUSH = 0.51;       // Vanilla's per-tick piston limit on one axis.
constexpr int MAX_REACH = 13;           // Blocks a piston can have in motion along its line.

constexpr glm::ivec3 DIRECTIONS[6] = {
    { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 }, { -1, 0, 0 }, { 1, 0, 0 },
};

struct Box
{
    glm::dvec3 min;
    glm::dvec3 max;
};

// The piston head in its own cell: a plate on the leading side and a rod behind it.
int HeadBoxes(int facing, Box* out)
{
    int axis = DIRECTIONS[facing].x != 0 ? 0 : (DIRECTIONS[facing].y != 0 ? 1 : 2);
    bool positive = DIRECTIONS[facing][axis] > 0;

    out[0] = { glm::dvec3(0.0), glm::dvec3(1.0) };
    out[0].min[axis] = positive ? 0.75 : 0.0;
    out[0].max[axis] = positive ? 1.0 : 0.25;

    out[1] = { glm::dvec3(0.375), glm::dvec3(0.625) };
    out[1].min[axis] = positive ? -0.25 : 0.25;
    out[1].max[axis] = positive ? 0.75 : 1.25;
    return 2;
}

} // namespace

void PistonSimulator::OnBlockEvent(glm::ivec3 position, uint8_t action, uint8_t direction)
{
    if (direction > 5 || action > 2) return;

    Motion motion;
    motion.pistonPosition = position;
    motion.facing = direction;
    motion.extending = action == 0;

    std::lock_guard<std::mutex> lock(motionsMutex);
    motions.push_back(motion);
}

void PistonSimulator::Step(glm::dvec3 boxMin, glm::dvec3 boxMax, const std::function<double(int, double)>& move)
{
    std::vector<Motion> current;
    {
        std::lock_guard<std::mutex> lock(motionsMutex);
        if (motions.empty()) return;
        current = motions;
        for (Motion& motion : motions) motion.age++;
        std::erase_if(motions, [](const Motion& motion) { return motion.age >= 2; });
    }

    std::vector<glm::ivec3> claimed; // A cell moves the player once, however many motions could own it.
    for (const Motion& motion : current)
    {
        const glm::ivec3 facing = DIRECTIONS[motion.facing];
        const int axis = facing.x != 0 ? 0 : (facing.y != 0 ? 1 : 2);
        const int movement = motion.extending ? 1 : -1;       // Along the facing axis.
        const double sign = (facing[axis] > 0 ? 1.0 : -1.0) * movement;
        const double progress = std::min(1.0, PROGRESS_STEP * (motion.age + 1));
        const double offset = (motion.extending ? progress - 1.0 : 1.0 - progress) * facing[axis];
        const glm::ivec3 headCell = motion.extending ? motion.pistonPosition + facing : motion.pistonPosition;

        // A cell's box can sit up to a block away from its cell, so scan wide of the player.
        glm::ivec3 low(static_cast<int>(std::floor(boxMin.x)) - 2, static_cast<int>(std::floor(boxMin.y)) - 2,
            static_cast<int>(std::floor(boxMin.z)) - 2);
        glm::ivec3 high(static_cast<int>(std::floor(boxMax.x)) + 1, static_cast<int>(std::floor(boxMax.y)) + 1,
            static_cast<int>(std::floor(boxMax.z)) + 1);

        for (int x = low.x; x <= high.x; x++)
        for (int y = low.y; y <= high.y; y++)
        for (int z = low.z; z <= high.z; z++)
        {
            glm::ivec3 cell(x, y, z);
            if (state->world->GetBlock(x, y, z).movingPistonFacing != motion.facing + 1) continue;

            glm::ivec3 delta = cell - motion.pistonPosition;
            int along = delta.x * facing.x + delta.y * facing.y + delta.z * facing.z;
            if (along < 0 || along > MAX_REACH) continue;
            if (std::find(claimed.begin(), claimed.end(), cell) != claimed.end()) continue;

            Box boxes[2];
            int count = 1;
            boxes[0] = { glm::dvec3(0.0), glm::dvec3(1.0) };
            if (cell == headCell) count = HeadBoxes(motion.facing, boxes);

            // How far the leading face of the box moved into the player this tick.
            double pushed = 0.0;
            for (int i = 0; i < count; i++)
            {
                glm::dvec3 min = boxes[i].min + glm::dvec3(cell);
                glm::dvec3 max = boxes[i].max + glm::dvec3(cell);
                min[axis] += offset;
                max[axis] += offset;

                // The strip the leading face swept: PROGRESS_STEP deep, behind that face.
                double stripMin = sign > 0 ? max[axis] - PROGRESS_STEP : min[axis];
                double stripMax = sign > 0 ? max[axis] : min[axis] + PROGRESS_STEP;
                min[axis] = stripMin;
                max[axis] = stripMax;

                if (!(min.x < boxMax.x && max.x > boxMin.x && min.y < boxMax.y && max.y > boxMin.y
                    && min.z < boxMax.z && max.z > boxMin.z)) continue;

                double depth = sign > 0 ? stripMax - boxMin[axis] : boxMax[axis] - stripMin;
                pushed = std::max(pushed, depth);
                if (pushed >= PROGRESS_STEP) break;
            }
            if (pushed <= 0.0) continue;

            claimed.push_back(cell);
            double amount = std::min(std::min(pushed, PROGRESS_STEP) + PUSH_MARGIN, MAX_PUSH) * sign;
            double applied = move(axis, amount);
            boxMin[axis] += applied;
            boxMax[axis] += applied;
        }
    }
}

} // namespace Volcano

// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/dynamic_light.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
//
// Standalone: clang++ -std=c++20 -I <glm include> tests/DynamicLightTests.cpp
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>
#include "../src/renderer/misc/DynamicLight.hpp"

using Volcano::DynamicLightSet;

int main()
{
    // The nearest win; dark, too far and NaN sources are left out.
    {
        const glm::vec3 camera(100.0f, 64.0f, 100.0f);
        DynamicLightSet set;
        for (int i = 39; i >= 0; i--) set.Add(camera + glm::vec3(static_cast<float>(i), 0.0f, 0.0f), camera, 14);
        set.Add(camera + glm::vec3(0.5f, 0.0f, 0.0f), camera, 0);
        set.Add(camera + glm::vec3(0.0f, 0.0f, 200.0f), camera, 15);
        set.Add(glm::vec3(std::numeric_limits<float>::quiet_NaN()), camera, 15);
        assert(set.count == DynamicLightSet::MAX);
        assert(set.lights[0] == glm::vec4(0.0f, 0.0f, 0.0f, 14.0f));
        assert(set.lights[DynamicLightSet::MAX - 1].x == 15.0f);
    }
    // Reach is inclusive, and among ties the first added keep their places.
    {
        DynamicLightSet set;
        for (int i = 0; i < 40; i++)
        {
            set.Add(glm::vec3(i % 2 == 0 ? 96.0f : -96.0f, 0.0f, 0.0f), glm::vec3(0.0f), i % 15 + 1);
        }
        assert(set.count == 16);
        for (int i = 0; i < 16; i++)
        {
            assert(set.lights[i].x == (i % 2 == 0 ? 96.0f : -96.0f));
            assert(set.lights[i].w == static_cast<float>(i % 15 + 1));
        }
    }
    // A level per block.
    {
        DynamicLightSet set;
        assert(set.LevelAt(glm::vec3(0.0f)) == 0.0f);
        set.Add(glm::vec3(0.0f), glm::vec3(0.0f), 14);
        assert(set.LevelAt(glm::vec3(0.0f)) == 14.0f);
        assert(std::abs(set.LevelAt(glm::vec3(3.0f, 4.0f, 0.0f)) - 9.0f) < 1e-5f);
        assert(set.LevelAt(glm::vec3(20.0f, 0.0f, 0.0f)) == 0.0f);
        set.Add(glm::vec3(10.0f, 0.0f, 0.0f), glm::vec3(0.0f), 15);
        assert(std::abs(set.LevelAt(glm::vec3(8.0f, 0.0f, 0.0f)) - 13.0f) < 1e-5f);
    }
    std::puts("DynamicLightTests passed");
    return 0;
}

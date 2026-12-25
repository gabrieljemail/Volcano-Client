// Standalone checks for the toasts' timing (src/renderer/gui/ToastSlide.hpp), with Horizon's test values.
// Build: clang++ -std=c++20 -Isrc/renderer/gui tests/ToastSlideTests.cpp -o ToastSlideTests && ./ToastSlideTests
#include <cstdio>
#include <vector>
#include "ToastSlide.hpp"

using namespace Volcano::GUI;

static int failures = 0;
#define CHECK(condition)                                                                \
    do {                                                                                \
        if (!(condition)) {                                                             \
            std::printf("FAILED line %d: %s\n", __LINE__, #condition);                  \
            failures++;                                                                 \
        }                                                                               \
    } while (0)

int main()
{
    {   // Slides in squared, and out after five seconds.
        ToastSlide slide;
        ToastTimer timer;
        std::vector<float> portions;
        int64_t finished = -1;
        for (int64_t now = 0; now <= 10000 && finished < 0; now += 10)
        {
            if (slide.Update(now, [&](int64_t fully) { return timer.WantsShow(fully); }).finished) finished = now;
            if (now == 0 || now == 300 || now == 600 || now == 3000) portions.push_back(slide.portion);
        }
        CHECK((portions == std::vector<float>{ 0.0f, 0.25f, 1.0f, 1.0f }));
        CHECK(finished >= 6200 && finished <= 6220);
    }
    {   // The first update plays the show sound; the hide sound follows.
        ToastSlide slide;
        ToastTimer timer;
        auto update = [&](int64_t now) { return slide.Update(now, [&](int64_t fully) { return timer.WantsShow(fully); }).switched; };
        CHECK(update(0) == true);
        CHECK(!update(100).has_value());
        CHECK(update(5600) == false);
    }
    {   // A change at 4000 ms keeps it up five more seconds.
        ToastSlide slide;
        ToastTimer timer;
        int64_t finished = -1;
        for (int64_t now = 0; now <= 20000 && finished < 0; now += 10)
        {
            if (now == 4000) timer.Restart();
            if (slide.Update(now, [&](int64_t fully) { return timer.WantsShow(fully); }).finished) finished = now;
        }
        CHECK(finished >= 9600 && finished <= 9620);
    }
    {   // Hidden half way in, it turns around where it is.
        ToastSlide slide;
        slide.Update(0, [](int64_t) { return true; });
        slide.Update(300, [](int64_t) { return false; });
        CHECK(slide.portion == 0.25f);
        slide.Update(300, [](int64_t) { return false; });
        CHECK(slide.portion < 0.5f);
        CHECK(slide.Update(751, [](int64_t) { return false; }).finished);
    }

    // Recipes take turns over the display time.
    std::vector<size_t> shown;
    for (int64_t at : { 0, 1249, 1250, 2500, 3750, 4999, 5000 }) shown.push_back(ToastRules::DisplayedRecipe(at, 4));
    CHECK((shown == std::vector<size_t>{ 0, 0, 1, 2, 3, 3, 0 }));
    CHECK(ToastRules::DisplayedRecipe(2500, 4, 2.0) == 1);

    // A system toast without text, and with one title and three message rows (two slots).
    CHECK(ToastRules::SystemWidth(200.0f) == 230 && ToastRules::SystemWidth(20.0f) == 190);
    CHECK(ToastRules::SystemHeight(0, 0) == 20);
    CHECK(ToastRules::SystemHeight(1, 1) == 32 && ToastRules::SlotsFor(32) == 1);
    CHECK(ToastRules::SystemHeight(1, 3) == 56 && ToastRules::SlotsFor(56) == 2);

    // The label fades out before 1.5 s and the title in after it.
    CHECK(ToastRules::LabelAlpha(0) == 1.0f && ToastRules::LabelAlpha(1200) == 1.0f && ToastRules::LabelAlpha(1350) == 0.5f);
    CHECK(ToastRules::LabelAlpha(1500) == 0.0f && ToastRules::TitleAlpha(1499) == 0.0f && ToastRules::TitleAlpha(1500) == 0.0f);
    CHECK(ToastRules::TitleAlpha(1800) == 252.0f / 255.0f);

    // Free slots, one and two at a time.
    CHECK(ToastRules::FreeSlot(0b00000, 1) == 0 && ToastRules::FreeSlot(0b00101, 1) == 1);
    CHECK(ToastRules::FreeSlot(0b00101, 2) == 3 && ToastRules::FreeSlot(0b01010, 2) == -1 && ToastRules::FreeSlot(0b11111, 1) == -1);

    if (failures == 0) std::printf("ToastSlide: all checks passed\n");
    return failures == 0 ? 0 : 1;
}

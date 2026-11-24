#pragma once
#ifndef VOLCANO_SWING_TRACKER_H
#define VOLCANO_SWING_TRACKER_H

#include <mutex>

namespace Volcano {

// The arm swing of one living entity, ported from vanilla's LivingEntity (swing, updateSwingTime and getAttackAnim)
// so the animation runs on client ticks like the real thing: the swing starts on the first tick after the click,
// takes `duration` ticks, and is interpolated between ticks. Swing() comes from the render thread, Tick() from the
// tick thread, Progress() from the render thread; a mutex covers them.
class SwingTracker {
public:
    // LivingEntity.swing(hand): starts a swing, unless one already under way is less than half done, which is what
    // makes a held mouse button (mining) restart the arm every half swing.
    void Swing(bool offHand, int duration)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (!swinging || swingTime >= duration / 2 || swingTime < 0)
        {
            swingTime = -1;
            swinging = true;
            this->offHand = offHand;
        }
    }

    // Whether Swing() would start a swing right now.
    bool CanSwing(int duration) const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return !swinging || swingTime >= duration / 2 || swingTime < 0;
    }

    // Once per client tick (LivingEntity.aiStep calling updateSwingTime).
    void Tick(int duration)
    {
        std::lock_guard<std::mutex> lock(mutex);
        previousProgress = progress;
        if (swinging)
        {
            swingTime++;
            if (swingTime >= duration)
            {
                swingTime = 0;
                swinging = false;
            }
        }
        else
        {
            swingTime = 0;
        }
        progress = duration > 0 ? static_cast<float>(swingTime) / static_cast<float>(duration) : 0.0f;
    }

    // LivingEntity.getAttackAnim: 0 when idle, up to 1 through a swing. `partialTick` is how far the current tick is
    // done (0 to 1).
    float Progress(float partialTick) const
    {
        std::lock_guard<std::mutex> lock(mutex);
        float difference = progress - previousProgress;
        if (difference < 0.0f) difference += 1.0f;
        return previousProgress + difference * partialTick;
    }

    bool IsSwinging() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return swinging;
    }

    // Which hand the current (or last) swing was with.
    bool OffHand() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return offHand;
    }

private:
    mutable std::mutex mutex;
    bool swinging = false;
    bool offHand = false;
    int swingTime = 0;
    float progress = 0.0f;
    float previousProgress = 0.0f;
};

} // namespace Volcano

#endif

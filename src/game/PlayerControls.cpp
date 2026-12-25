#include "PlayerControls.hpp"
#include "TickLoop.hpp"
#include "interaction/InteractionManager.hpp"
#include "network/NetworkClient.hpp"
#include <mutex>

namespace Volcano {

void PlayerControls::Apply(const PlayerInput& input)
{
    // Flight needs the server's MayFly ability and a live world; a rider's
    // movement belongs to the vehicle.
    if (input.allowed && input.flyToggled && state->worldReady.load()
            && state->ridingEntityId.load() < 0 && state->mayFly.load())
    {
        bool nowFlying = !state->tickLoop->IsFlying();
        state->tickLoop->SetFlying(nowFlying);
        SendPlayerAbilities(state, nowFlying);
    }

    if (input.allowed) SelectHotbarSlot(input);
    DropHeldItem(input);
    if (input.allowed)
    {
        state->player->camera.ApplyMouseDelta(input.lookX, input.lookY, 1.0f);
    }

    state->interaction->Update(input);

    if (input.allowed && input.jumpPressed) state->tickLoop->RequestJump();
    state->tickLoop->SetFlyBoost(input.allowed && input.flyBoost);
    state->tickLoop->PublishInput(input.allowed, input.moveForward,
            input.moveRight, input.sneak, input.sprint,
            input.allowed && input.jumpHeld);
}

// The server is told too: later block packets have to agree on the slot.
void PlayerControls::SelectHotbarSlot(const PlayerInput& input)
{
    if (input.hotbarSlot >= 0)
    {
        uint8_t slot = static_cast<uint8_t>(input.hotbarSlot);
        {
            std::lock_guard<std::mutex> lock(state->inventory.mutex);
            state->inventory.selectedHotbarSlot = slot;
        }
        SendHeldItemSlot(state, slot);
    }

    if (input.hotbarScroll != 0)
    {
        uint8_t slot;
        {
            std::lock_guard<std::mutex> lock(state->inventory.mutex);
            slot = static_cast<uint8_t>((state->inventory.selectedHotbarSlot + 9
                    + input.hotbarScroll) % 9);
            state->inventory.selectedHotbarSlot = slot;
        }
        SendHeldItemSlot(state, slot);
    }
}

// A tap drops one item, holding the key (or Ctrl) drops the stack.
void PlayerControls::DropHeldItem(const PlayerInput& input)
{
    if (!input.allowed || state->localGameMode.load() == 3)
    {
        dropKey.Reset();
        return;
    }

    DropKeyTracker::Result drop = dropKey.Update(input.dropPressed,
            input.dropHeld, input.dropReleased, input.dropWholeStack,
            input.deltaSeconds);
    if (drop == DropKeyTracker::Result::NONE) return;

    bool wholeStack = drop == DropKeyTracker::Result::STACK;
    bool hadItem = false;
    {
        std::lock_guard<std::mutex> lock(state->inventory.mutex);
        ItemStack& held = state->inventory.hotbar.Get(
                state->inventory.selectedHotbarSlot);
        hadItem = !held.IsEmpty();
        if (hadItem)
        {
            if (wholeStack || held.count <= 1) held = ItemStack{};
            else held.count--;
        }
    }
    if (hadItem)
    {
        SendPlayerAction(state, wholeStack ? DigStatus::DropItemStack
                : DigStatus::DropItem, glm::ivec3(0), glm::ivec3(0));
    }
}

} // namespace Volcano

#pragma once
#ifndef VOLCANO_TAKEN_ENTITY_H
#define VOLCANO_TAKEN_ENTITY_H

#include <cstdint>
#include "Entity.hpp"
#include "../PickupFlight.hpp"

namespace Volcano {

// A picked-up item, orb or arrow flying to its collector: a copy, since the server removes the entity itself at once.
struct TakenEntity {
    Entity entity; // As it was when taken; ItemPickups moves it along the flight.
    PickupFlight flight;
    uint32_t collectorId = 0;
    bool started = false; // Joins at the next tick, as vanilla's particles do.
};

} // namespace Volcano

#endif

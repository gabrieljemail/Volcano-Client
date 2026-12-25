#pragma once
#ifndef VOLCANO_PACKET_SINK_H
#define VOLCANO_PACKET_SINK_H

#include <cstdint>
#include <vector>

namespace Volcano {

// Where gameplay code puts its serverbound play packets, in order. Connection
// is the real one; tests record them instead.
class PacketSink {
public:
    virtual ~PacketSink() = default;

    virtual void QueuePacket(int32_t packetId, std::vector<uint8_t> payload) = 0;
};

} // namespace Volcano

#endif

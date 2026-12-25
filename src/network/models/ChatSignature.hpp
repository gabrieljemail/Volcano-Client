#pragma once
#ifndef VOLCANO_CHAT_SIGNATURE_H
#define VOLCANO_CHAT_SIGNATURE_H

#include <array>
#include <cstdint>

namespace Volcano {

// A chat message's signature: SHA-256 with a 2048-bit RSA key, always 256 bytes.
using ChatSignature = std::array<uint8_t, 256>;

} // namespace Volcano

#endif

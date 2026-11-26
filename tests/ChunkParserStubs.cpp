// Stand-ins for the parts of the client the chunk parser calls, so ChunkParserDimensionTests build on their own.
#include <shared_mutex>
#include "Logger.hpp"
#include "renderer/terrain/models/BlockRegistry.hpp"

namespace Volcano {

namespace Log {
void Info(const std::string&) {}
void Warn(const std::string&) {}
void Error(const std::string&) {}
void Debug(const std::string&) {}
}

namespace BlockRegistry {
std::shared_lock<std::shared_mutex> ReadLock()
{
    static std::shared_mutex mutex;
    return std::shared_lock<std::shared_mutex>(mutex);
}

Block ResolveStateIdUnlocked(int32_t) { return Block{}; }
}

} // namespace Volcano

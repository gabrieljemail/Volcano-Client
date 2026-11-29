#include "SignText.hpp"

#include <sstream>
#include "../../network/VarInt.hpp"

namespace Volcano {

namespace {

// Dye names to the sign text colors vanilla draws them in.
uint32_t DyeColor(const std::string& name)
{
    static const std::unordered_map<std::string, uint32_t> colors = {
        { "white", 0xF9FFFE }, { "orange", 0xF9801D }, { "magenta", 0xC74EBD }, { "light_blue", 0x3AB3DA },
        { "yellow", 0xFED83D }, { "lime", 0x80C71F }, { "pink", 0xF38BAA }, { "gray", 0x474F52 },
        { "light_gray", 0x9D9D97 }, { "cyan", 0x169C9C }, { "purple", 0x8932B8 }, { "blue", 0x3C44AA },
        { "brown", 0x835432 }, { "green", 0x5E7C16 }, { "red", 0xB02E26 }, { "black", 0x000000 } };
    auto found = colors.find(name);
    return found != colors.end() ? found->second : 0x000000;
}

const NBT::Tag* Child(const NBT::Tag& tag, const char* name)
{
    if (tag.type != NBT::TagType::Compound) return nullptr;
    const auto& compound = std::get<std::unique_ptr<NBT::TagCompound>>(tag.value);
    if (compound == nullptr) return nullptr;
    auto found = compound->find(name);
    return found != compound->end() ? &found->second : nullptr;
}

bool ParseSide(const NBT::Tag* tag, SignSide& out)
{
    if (tag == nullptr || tag->type != NBT::TagType::Compound) return false;

    if (const NBT::Tag* color = Child(*tag, "color"))
    {
        if (color->type == NBT::TagType::String) out.dyeColor = DyeColor(std::get<std::string>(color->value));
    }
    if (const NBT::Tag* glow = Child(*tag, "has_glowing_text"))
    {
        if (glow->type == NBT::TagType::Byte) out.glowing = std::get<int8_t>(glow->value) != 0;
    }
    if (const NBT::Tag* messages = Child(*tag, "messages"))
    {
        if (messages->type == NBT::TagType::List)
        {
            const auto& list = std::get<std::unique_ptr<NBT::TagList>>(messages->value);
            for (size_t i = 0; list != nullptr && i < list->elements.size() && i < out.lines.size(); i++)
                out.lines[i] = ParseTextComponent(list->elements[i]);
        }
    }
    return true;
}

} // namespace

bool SignSide::IsBlank() const
{
    for (const auto& line : lines)
    {
        for (const ChatSegment& segment : line)
        {
            if (!segment.text.empty()) return false;
        }
    }
    return true;
}

SignTextStore& SignTextStore::Instance()
{
    static SignTextStore store;
    return store;
}

bool SignTextStore::ParseNbt(const NBT::Tag& tag, SignText& out)
{
    const NBT::Tag* front = Child(tag, "front_text");
    if (front == nullptr) return false;
    ParseSide(front, out.front);
    ParseSide(Child(tag, "back_text"), out.back);
    return true;
}

void SignTextStore::SetFromNbt(glm::ivec3 position, const NBT::Tag& tag)
{
    auto text = std::make_shared<SignText>();
    if (!ParseNbt(tag, *text)) return;
    std::lock_guard lock(mutex);
    text->version = nextVersion++;
    signs[position] = std::move(text);
}

void SignTextStore::SetFromPacket(glm::ivec3 position, PacketReader& reader)
{
    auto tagType = static_cast<NBT::TagType>(reader.ReadByte());
    if (tagType == NBT::TagType::End) return;

    std::string buffer(reinterpret_cast<const char*>(reader.Cursor()), reader.Remaining());
    std::istringstream stream(buffer, std::ios::binary);
    NBT::Tag tag(tagType, NBT::ReadPayload(stream, tagType));
    reader.Skip(static_cast<size_t>(stream.tellg()));
    SetFromNbt(position, tag);
}

std::shared_ptr<const SignText> SignTextStore::Get(glm::ivec3 position) const
{
    std::lock_guard lock(mutex);
    auto found = signs.find(position);
    return found != signs.end() ? found->second : nullptr;
}

void SignTextStore::RemoveChunk(int chunkX, int chunkZ)
{
    std::lock_guard lock(mutex);
    for (auto it = signs.begin(); it != signs.end();)
    {
        if ((it->first.x >> 4) == chunkX && (it->first.z >> 4) == chunkZ) it = signs.erase(it);
        else ++it;
    }
}

void SignTextStore::Clear()
{
    std::lock_guard lock(mutex);
    signs.clear();
}

} // namespace Volcano

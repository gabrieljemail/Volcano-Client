// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/game/interface/advancements/mod.rs and crates/horizon-client/src/advancements.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "AdvancementTracker.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>
#include "../Logger.hpp"
#include "ItemTemplate.hpp"

namespace Volcano {

namespace {

constexpr int32_t FLAG_BACKGROUND = 0x1;
constexpr int32_t FLAG_SHOW_TOAST = 0x2;
constexpr int32_t FLAG_HIDDEN = 0x4;

int32_t ReadCount(PacketReader& reader)
{
    const int32_t count = reader.ReadVarInt();
    if (count < 0 || static_cast<size_t>(count) > reader.Remaining()) throw std::runtime_error("bad list length");
    return count;
}

// Moves past an NBT payload.
void SkipNbt(PacketReader& reader, NBT::TagType type, int depth = 0)
{
    using NBT::TagType;
    if (depth > 512) throw std::runtime_error("NBT nested too deep");
    auto readLength = [&reader] { return static_cast<size_t>(std::max(reader.ReadInt(), 0)); };
    switch (type)
    {
        case TagType::End: return;
        case TagType::Byte: return reader.Skip(1);
        case TagType::Short: return reader.Skip(2);
        case TagType::Int: case TagType::Float: return reader.Skip(4);
        case TagType::Long: case TagType::Double: return reader.Skip(8);
        case TagType::ByteArray: return reader.Skip(readLength());
        case TagType::IntArray: return reader.Skip(readLength() * 4);
        case TagType::LongArray: return reader.Skip(readLength() * 8);
        case TagType::String: return reader.Skip(static_cast<uint16_t>(reader.ReadShort()));
        case TagType::List:
        {
            const auto element = static_cast<TagType>(reader.ReadByte());
            const size_t length = readLength();
            if (element == TagType::End) return;
            for (size_t i = 0; i < length; i++) SkipNbt(reader, element, depth + 1);
            return;
        }
        case TagType::Compound:
            while (true)
            {
                const auto inner = static_cast<TagType>(reader.ReadByte());
                if (inner == TagType::End) return;
                SkipNbt(reader, TagType::String);
                SkipNbt(reader, inner, depth + 1);
            }
    }
    throw std::runtime_error("unknown NBT tag");
}

// ReadTextComponent copies all that is left of its reader, and this packet is long and holds thousands of texts: give it
// one text at a time.
std::vector<ChatSegment> ReadText(PacketReader& reader)
{
    const uint8_t* start = reader.Cursor();
    const size_t before = reader.Remaining();
    SkipNbt(reader, static_cast<NBT::TagType>(reader.ReadByte()));
    PacketReader text(start, before - reader.Remaining());
    return ReadTextComponent(text);
}

AdvancementDisplay ReadDisplay(PacketReader& reader)
{
    AdvancementDisplay display;
    display.title = ReadText(reader);
    display.description = ReadText(reader);
    display.icon = ReadItemTemplate(reader);
    display.frame = static_cast<GUI::ToastFrame>(std::clamp(reader.ReadVarInt(), 0, 2));
    const int32_t flags = reader.ReadInt();
    if (flags & FLAG_BACKGROUND) display.background = reader.ReadString();
    display.showToast = (flags & FLAG_SHOW_TOAST) != 0;
    display.hidden = (flags & FLAG_HIDDEN) != 0;
    display.x = reader.ReadFloat();
    display.y = reader.ReadFloat();
    return display;
}

Advancement ReadAdvancement(PacketReader& reader)
{
    Advancement advancement;
    advancement.id = reader.ReadString();
    if (reader.ReadBool()) advancement.parent = reader.ReadString();
    if (reader.ReadBool()) advancement.display = ReadDisplay(reader);
    advancement.requirements.resize(static_cast<size_t>(ReadCount(reader)));
    for (std::vector<std::string>& group : advancement.requirements)
    {
        group.resize(static_cast<size_t>(ReadCount(reader)));
        for (std::string& criterion : group) criterion = reader.ReadString();
    }
    reader.ReadBool(); // Whether vanilla reports it as telemetry.
    return advancement;
}

} // namespace

void AdvancementTracker::OnPacket(PacketReader& reader, GUI::ToastQueue* toasts)
{
    const bool reset = reader.ReadBool();
    std::vector<Advancement> added;
    for (int32_t left = ReadCount(reader); left > 0; left--) added.push_back(ReadAdvancement(reader));
    std::vector<std::string> removed;
    for (int32_t left = ReadCount(reader); left > 0; left--) removed.push_back(reader.ReadString());
    std::vector<std::pair<std::string, Progress>> updates;
    for (int32_t left = ReadCount(reader); left > 0; left--)
    {
        auto& [id, criteria] = updates.emplace_back();
        id = reader.ReadString();
        for (int32_t criterion = ReadCount(reader); criterion > 0; criterion--)
        {
            std::string name = reader.ReadString();
            if (reader.ReadBool()) criteria[std::move(name)] = reader.ReadLong();
        }
    }
    const bool show = reader.ReadBool();

    std::lock_guard<std::mutex> lock(advancementsMutex);
    if (reset)
    {
        advancements.clear();
        progress.clear();
    }
    for (const std::string& id : removed) Remove(id);
    Add(std::move(added));

    for (auto& [id, criteria] : updates)
    {
        auto found = advancements.find(id);
        if (found == advancements.end()) continue; // Vanilla warns and goes on.
        const Advancement& advancement = found->second;
        // Those already complete when the list arrives were earned before.
        if (!reset && show && toasts != nullptr && advancement.display && advancement.display->showToast
            && IsDone(advancement, criteria))
        {
            toasts->PushAdvancement(advancement.display->icon, advancement.display->frame, advancement.display->title);
        }
        progress[id] = std::move(criteria);
    }
}

// An advancement is only kept once its parent is; they come in any order.
void AdvancementTracker::Add(std::vector<Advancement> added)
{
    while (!added.empty())
    {
        const size_t before = added.size();
        std::vector<Advancement> waiting;
        for (Advancement& advancement : added)
        {
            if (advancement.parent.empty() || advancements.contains(advancement.parent))
            {
                advancements.insert_or_assign(advancement.id, std::move(advancement));
            }
            else
            {
                waiting.push_back(std::move(advancement));
            }
        }
        added = std::move(waiting);
        if (added.size() == before)
        {
            Log::Warn("[NET] " + std::to_string(before) + " advancements have no parent, such as " + added.front().id);
            return;
        }
    }
}

// Its children go with it.
void AdvancementTracker::Remove(const std::string& id)
{
    if (advancements.erase(id) == 0) return;
    progress.erase(id);
    std::vector<std::string> children;
    for (const auto& [childId, advancement] : advancements)
    {
        if (advancement.parent == id) children.push_back(childId);
    }
    for (const std::string& child : children) Remove(child);
}

void AdvancementTracker::Clear()
{
    std::lock_guard<std::mutex> lock(advancementsMutex);
    advancements.clear();
    progress.clear();
}

std::map<std::string, Advancement> AdvancementTracker::GetAdvancements() const
{
    std::lock_guard<std::mutex> lock(advancementsMutex);
    return advancements;
}

std::optional<Advancement> AdvancementTracker::Find(const std::string& id) const
{
    std::lock_guard<std::mutex> lock(advancementsMutex);
    auto found = advancements.find(id);
    return found != advancements.end() ? std::optional(found->second) : std::nullopt;
}

AdvancementTracker::Progress AdvancementTracker::GetProgress(const std::string& id) const
{
    std::lock_guard<std::mutex> lock(advancementsMutex);
    auto found = progress.find(id);
    return found != progress.end() ? found->second : Progress{};
}

bool AdvancementTracker::IsDone(const std::string& id) const
{
    std::optional<Advancement> advancement = Find(id);
    return advancement && IsDone(*advancement, GetProgress(id));
}

bool AdvancementTracker::IsDone(const Advancement& advancement, const Progress& obtained)
{
    return !advancement.requirements.empty()
        && std::all_of(advancement.requirements.begin(), advancement.requirements.end(), [&](const auto& group)
        {
            return std::any_of(group.begin(), group.end(), [&](const std::string& name) { return obtained.contains(name); });
        });
}

} // namespace Volcano

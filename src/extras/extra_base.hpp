#pragma once

// "Base de Blender" of Extras Animados: the weapons and adornments given to animations, as an editable .blend.
// A model changed in Blender replaces the generated one in every animation that uses that type.

#include "extras/extra_shapes.hpp"
#include <atomic>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace oge {

struct AssetBase;

/// "weapon/3" or "ornament/1" for every weapon and adornment given to an animation, with the first settings that use it.
std::map<std::string, ExtraSettings> ExtrasBaseSlots(const std::vector<AnimExtra>& extras);
/// "weapon/3" -> weapon, 3. False for anything else.
bool SplitExtrasKey(const std::string& key, bool& weapon, int& index);
/// Name of a slot as the .blend shows it ("Espada", "Alas").
std::string ExtrasSlotName(const std::string& key);

/// Writes base.json and base.bin (same format as the generators' bases) with one collection per slot.
bool WriteExtrasBaseTemplate(const std::map<std::string, ExtraSettings>& slots, const std::filesystem::path& dir, std::string* outError);
/// New .blend with those slots. Never replaces a file. Slow: call it from a thread.
bool CreateExtrasBlenderBase(const std::map<std::string, ExtraSettings>& slots, const std::filesystem::path& blend, std::string* outError, const std::atomic<bool>* cancel = nullptr);
/// Adds the slots the .blend still lacks; the previous file is kept as .blend1. Slow too.
bool AddToExtrasBlenderBase(const std::map<std::string, ExtraSettings>& slots, const std::filesystem::path& blend, std::string* outError, const std::atomic<bool>* cancel = nullptr);
/// What the user changed, plus the list of slots of the file (AssetBase::keys). Null if it fails.
std::shared_ptr<const AssetBase> ReadExtrasBlenderBase(const std::filesystem::path& blend, std::string* outError, const std::atomic<bool>* cancel = nullptr);

/// The user's models, ready to draw. Immutable.
struct ExtraKit {
    uint32_t id = 0;                        // Never repeats
    std::shared_ptr<const AssetBase> base;
    struct Slot {
        uint32_t native = 1;                // 1 while the generated model is still in the collection
        std::vector<ExtraShape> own;
    };
    std::map<std::string, Slot> slots;
    int models = 0;
    std::vector<std::string> messages;
};

/// Same base, same kit. Null base or nothing changed: null.
std::shared_ptr<const ExtraKit> GetExtraKit(const std::shared_ptr<const AssetBase>& base);
/// The generated weapon or adornment, or the user's model of its type when there is one.
ExtraShape MakeExtraShape(const ExtraKit* kit, bool weapon, const ExtraSettings& s);

} // namespace oge

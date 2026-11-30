#pragma once

#include "character/character_data.hpp"
#include <string>
#include <vector>

namespace oge {

/// Imports a rigged FBX character (skeleton + inverse bind matrices + skin weights + materials)
/// via Blender's FBX importer into Z-up metric coordinates.
bool ImportRiggedCharacterFbx(
    const std::string& fbxPath,
    CharacterAsset& outCharacter,
    std::string* outError = nullptr
);

/// Imports all .fbx animation clips inside `folderPath`, auto-mapping them onto `targetCharacter`,
/// classifying roles/defaults, and detecting intelligent aim-hold frames.
bool ImportMixamoAnimationsFolder(
    const std::string& folderPath,
    CharacterAsset& targetCharacter,
    int& outImportedCount,
    std::string* outError = nullptr
);

/// Resolves semantic bone indices (Hips, Spine, Legs, Arms) from Mixamo or standard bone names.
void ResolveSemanticBones(CharacterAsset& character);

} // namespace oge

#pragma once

#include "scene/scene.hpp"

/// Plays an animation with its "Extras Animados" in the editor viewport.
class ExtrasPreview {
public:
    /// Once per frame, before the simulation. Zero: nothing to show (the character goes back to rest).
    void Update(oge::Scene& scene, uint32_t objectId, uint32_t clipId, bool playMode, float dt);

private:
    uint32_t object_ = 0, clip_ = 0;
    float time_ = 0.0f;
};

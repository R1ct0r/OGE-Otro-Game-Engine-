#pragma once

#include "scene/scene.hpp"
#include <glm/glm.hpp>
#include <vector>

namespace oge {

struct BakedFrameData {
    float frame = 1.0f;
    std::vector<glm::vec3> colors;
};

/// Bakes static or animated direct lighting and raytraced shadows from scene Light objects
/// into per-vertex PS2-style baked lightmaps for objects using a Base material with LightBaker.
class LightBaker {
public:
    /// Computes per-vertex baked illumination at the scene's current state.
    static std::vector<glm::vec3> BakeObjectVertices(const Scene& scene, const SceneObject& obj);

    /// Returns true if any object or light in the scene has timeline animation.
    static bool SceneHasAnimation(const Scene& scene);

    /// Bakes static or multi-frame animated lighting/shadows across [frameStart .. frameEnd].
    static std::vector<BakedFrameData> BakeObjectAnimated(const Scene& scene, uint32_t objectId);

    /// Linearly interpolates baked vertex colors for `frame` from a sequence of BakedFrameData.
    static void SampleBakedFrame(
        const std::vector<BakedFrameData>& frames,
        float frame,
        std::vector<glm::vec3>& outColors
    );
};

} // namespace oge

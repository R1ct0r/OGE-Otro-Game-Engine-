#pragma once

// Semi-Auto cinematics: reads the surroundings (floor, stairs, ledges, gaps, low ceilings, water, walls) and works out
// how the character gets from one action to the next and with which animation.

#include "cinematics/cinematic_data.hpp"
#include "scene/scene.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace oge {

/// Movement a connecting clip is meant for, from its file name ("Walking", "Swimming", "correr"...).
/// None = the name says nothing (used as a way of walking).
CinematicMove ClassifyTravelClip(const std::string& clipName);
/// "3_Sitting" -> 3. 0 when the file is not numbered (connecting clip).
int CinematicActionNumber(const std::string& clipName);
/// "3_Sitting" -> "Sitting"
std::string CinematicClipLabel(const std::string& clipName);
const char* CinematicMoveLabel(CinematicMove move);

/// Walkable map of the scene around the cinematic.
class CinematicNavMap {
public:
    struct Node {
        float z = 0.0f;          // Height of the character's feet here
        float clearance = 99.0f; // Free height above the floor
        bool swim = false;
        float wallPenalty = 0.0f;
        uint32_t cell = 0;
    };
    struct PathPoint {
        glm::vec3 position{0.0f};
        CinematicMove move = CinematicMove::Walk; // How this point is reached from the previous one
    };
    struct Abilities {
        float height = 1.8f;
        float stepUp = 0.45f;
        bool canClimb = false;
    };

    void Build(const Scene& scene, const glm::vec3& boundsMin, const glm::vec3& boundsMax, float characterHeight);
    bool Covers(const glm::vec3& boundsMin, const glm::vec3& boundsMax) const;
    bool Empty() const { return nodes_.empty(); }
    void Clear();

    bool FindPath(const glm::vec3& from, const glm::vec3& to, const Abilities& who, std::vector<PathPoint>& outPath) const;
    /// Floor (or swimming height) under a point, searching from a little above it.
    bool GroundAt(const glm::vec3& p, float up, float down, float& outZ) const;

private:
    struct Triangle {
        glm::vec3 a, b, c;
    };
    struct Water {
        glm::vec3 center{0.0f};
        glm::quat invRotation{1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3 half{1.0f};
        float surfaceZ = 0.0f;
    };
    int FindNode(const glm::vec3& p, float radius) const;
    bool WalkLine(int from, int to, const Abilities& who) const;
    glm::vec2 CellCenter(uint32_t cell) const;
    float WaterSurface(const glm::vec3& p) const;

    float cell_ = 0.25f;
    int nx_ = 0, ny_ = 0;
    glm::vec3 min_{0.0f}, max_{0.0f};
    float swimDepth_ = 1.2f;
    std::vector<Triangle> tris_;
    std::vector<std::vector<uint32_t>> cellTris_;
    std::vector<std::vector<glm::vec2>> solids_; // Per cell: occupied height ranges
    std::vector<uint32_t> nodeStart_;            // Per cell, into nodes_ (size cells + 1)
    std::vector<Node> nodes_;
    std::vector<Water> waters_;
};

/// Plans the whole Semi-Auto cinematic: travel between actions, spans, root keys and length.
/// `nav` is reused between calls and rebuilt only when the actions leave the mapped area.
void PlanCinematic(Cinematic& cin, const Scene& scene, const CharacterAsset& ch, CinematicNavMap& nav);

/// Speed (m/s) at which the clip's feet do not slide.
float ClipNaturalSpeed(const CinematicClipSet& set, const CharacterAnimClip& clip, const CharacterAsset& ch, CinematicMove move);

} // namespace oge

#pragma once

#include "scene/scene.hpp"
#include <glm/glm.hpp>
#include <vector>

namespace oge {

/// Z-up orbit camera with Blender-style turntable orbit, pan, zoom, and ray picking.
class Camera {
public:
    static constexpr glm::vec3 WorldUp{0.0f, 0.0f, 1.0f};

    Camera();

    void Orbit(float deltaX, float deltaY);
    void Pan(float deltaX, float deltaY);
    void Zoom(float scrollDelta);
    void MoveLocal(float forwardMeters, float rightMeters, float upMeters);

    void FrameScene(const glm::vec3& target, float distance, float yaw, float pitch);

    glm::vec3 Position() const;
    glm::vec3 Target() const { return target_; }
    float Distance() const { return distance_; }
    float Yaw() const { return yaw_; }
    float Pitch() const { return pitch_; }

    /// Camera basis. Valid at every pitch, also the exact top/bottom views (pitch = +-90 degrees).
    glm::vec3 Forward() const;
    glm::vec3 Right() const;
    glm::vec3 Up() const;

    /// Orthographic ("flattened", no perspective) projection like Blender's Numpad 5 / axis views.
    /// The visible area at the target matches the perspective view, so switching does not jump.
    void SetOrthographic(bool on) { orthographic_ = on; }
    bool IsOrthographic() const { return orthographic_; }
    /// Half height (meters) of the area seen at the target distance.
    float OrthoHalfHeight() const;

    glm::mat4 ViewMatrix() const;
    glm::mat4 ProjectionMatrix(float aspectRatio) const;

    void ScreenToRay(
        float mouseX,
        float mouseY,
        float viewportWidth,
        float viewportHeight,
        glm::vec3& outOrigin,
        glm::vec3& outDir
    ) const;

    /// How far the camera sees (grows with the procedural terrain).
    void SetFarPlane(float meters) { farPlane_ = meters; }

private:
    glm::vec3 target_{0.0f, 0.0f, 0.0f};
    float distance_ = 7.5f;
    float yaw_ = -0.95f;
    float pitch_ = 0.45f;
    float fovDegrees_ = 45.0f;
    float nearPlane_ = 0.1f;
    float farPlane_ = 300.0f;
    bool orthographic_ = false;
};

/// Ray vs SceneObject intersection in metric Z-up space, returning hit distance and optional hit points in meters.
/// Editor-only figure of the 3rd-person camera (like Blender's camera object): a pyramid from the lens to the
/// picture frame plus the "up" triangle, placed where the game camera starts behind the player character.
/// Returns false when there is nothing to draw (no 3rd-person camera or no character). Line list (pairs).
bool BuildThirdPersonCameraGizmo(const Scene& scene, float aspectRatio, std::vector<glm::vec3>& outLines,
                                 glm::vec3* outCameraPos = nullptr, glm::vec3* outFocus = nullptr);

bool IntersectRaySceneObject(
    const glm::vec3& rayOrigin,
    const glm::vec3& rayDir,
    const Scene& scene,
    const SceneObject& object,
    float& outDistanceMeters,
    glm::vec3* outWorldHit = nullptr,
    glm::vec3* outLocalHit = nullptr
);

} // namespace oge

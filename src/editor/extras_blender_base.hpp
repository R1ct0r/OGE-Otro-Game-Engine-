#pragma once

// "Base de Blender" of Extras Animados in the editor: "<project> - Base Extras.blend" next to the project.

#include "scene/scene.hpp"
#include "ui/editor_ui.hpp"
#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

namespace oge {

class ExtrasBlenderBase {
public:
    ExtrasBlenderBase();
    ~ExtrasBlenderBase();

    static std::filesystem::path FileOf(const std::string& ogePath);

    /// The project was just saved. previous: where it came from (its base is copied too).
    void Saved(const Scene& scene, const std::string& ogePath, const std::string& previous);
    /// Every frame. True when the models of the scene changed.
    bool Update(Scene& scene, const std::string& ogePath, bool playing, float dt, std::string& message, bool& isError);
    /// other: for UseOther, the .blend chosen.
    void Request(Scene& scene, const std::string& ogePath, BlenderBaseAction what, const std::string& other, std::string& message, bool& isError);
    void FillStatus(const Scene& scene, const std::string& ogePath, BlenderBaseStatus& out) const;
    bool Busy() const { return job_ != nullptr; }

private:
    struct Job;
    enum class Work { Create, Read, Add };
    void Start(const Scene& scene, const std::filesystem::path& file, Work work);

    std::unique_ptr<Job> job_;
    std::string project_, error_, news_;
    int64_t tried_ = 0, seen_ = 0;
    bool openAfter_ = false;
    float wait_ = 0.0f;
};

} // namespace oge

#pragma once

// "Bases de Blender" in the editor: creates the .blend next to the project, notices when it changes and reads it again.

#include "scene/scene.hpp"
#include "ui/editor_ui.hpp"
#include <array>
#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

namespace oge {

struct AssetKit;

class BlenderBases {
public:
    BlenderBases();
    ~BlenderBases();

    /// "<project> - Base Terreno.blend" next to the project.
    static std::filesystem::path FileOf(const std::string& ogePath, bool city);

    /// The project was just saved. previous: where it came from (its bases are copied too).
    void Saved(Scene& scene, const std::string& ogePath, const std::string& previous);
    /// Every frame. Returns true when the assets of the scene changed. message: filled when there is news.
    bool Update(Scene& scene, const std::string& ogePath, bool playing, float dt, std::string& message, bool& isError);
    void Request(Scene& scene, const std::string& ogePath, BlenderBaseAction what, bool city, std::string& message, bool& isError);
    void FillStatus(const Scene& scene, const std::string& ogePath, std::array<BlenderBaseStatus, 2>& out) const;

private:
    struct Job;
    struct Side {
        std::unique_ptr<Job> job;
        std::shared_ptr<const AssetKit> kit; // Keeps the last one read ready to use
        std::string error, news;
        int64_t tried = 0;                   // Version of the file that was last read, even if it failed
        int64_t seen = 0;                    // It must stay the same for a moment: Blender may be writing it
        bool openAfter = false;
    };
    void Start(const Scene& scene, const std::filesystem::path& file, bool city, bool create);

    std::array<Side, 2> sides_; // Land, city
    std::string project_;
    float wait_ = 0.0f;
};

} // namespace oge

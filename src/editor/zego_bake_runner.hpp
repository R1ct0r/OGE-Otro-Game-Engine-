#pragma once

// Runs a ZEGO cloth bake in the background with the bundled ZOZO ppf-contact-solver (Python + GPU),
// reports progress and loads the result into the scene when it finishes.

#include "physics/zego_cloth.hpp"

#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace oge {

class ZegoBakeRunner {
public:
    ZegoBakeRunner() = default;
    ~ZegoBakeRunner();
    ZegoBakeRunner(const ZegoBakeRunner&) = delete;
    ZegoBakeRunner& operator=(const ZegoBakeRunner&) = delete;

    // Re-detects the solver folder (cheap; rate limited unless forced).
    void RefreshSolver(const std::string& overridePath, bool force = false);
    bool SolverFound() const { return !solverDir_.empty(); }
    const std::string& SolverDir() const { return solverDir_; }

    // Builds the job from the scene and launches the solver. False + message if it cannot start.
    bool Start(const Scene& scene, std::string* outMessage);
    void Cancel();
    bool IsRunning() const { return running_; }

    // Checks the background process; true when a finished bake is ready to be applied.
    bool Poll();
    // Applies a ready bake to the scene. Returns how many cloths were updated.
    int ApplyResult(Scene& scene);

    // Progress / messages for the panel
    const std::string& Stage() const { return stage_; }
    int CurrentFrame() const { return currentFrame_; }
    int TotalFrames() const { return totalFrames_; }
    float ElapsedSeconds() const;
    float EstimatedRemainingSeconds() const;
    const std::string& LastMessage() const { return lastMessage_; }
    bool LastMessageIsError() const { return lastIsError_; }
    const std::string& JobSummary() const { return jobSummary_; }

private:
    void CloseProcess(bool kill);
    void ReadProgress();
    void Finish();

    std::string solverDir_;
    std::string lastSolverOverride_;
    std::chrono::steady_clock::time_point lastSolverCheck_{};
    bool solverChecked_ = false;

    ZegoJob job_;
    std::string workDir_;
    bool running_ = false;
    bool resultReady_ = false;
    std::vector<std::shared_ptr<ZegoBakeCache>> pendingCaches_;
    std::chrono::steady_clock::time_point startTime_{};
    std::chrono::steady_clock::time_point simStartTime_{};
    std::chrono::steady_clock::time_point endTime_{};
    std::chrono::steady_clock::time_point lastProgressRead_{};
    bool simStarted_ = false;
    std::string stage_;
    int currentFrame_ = 0;
    int totalFrames_ = 0;
    std::string lastMessage_;
    bool lastIsError_ = false;
    std::string jobSummary_;

    void* processHandle_ = nullptr;
    void* jobHandle_ = nullptr;
};

} // namespace oge

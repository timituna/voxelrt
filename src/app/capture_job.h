// A capture from its start to the file (design v4 4): the renderer makes the picture, this says how long it still takes and
// writes it, in the background, because packing a large PNG takes many seconds.
#pragma once

#include "core/settings.h"
#include "render/renderer.h"

#include <chrono>
#include <filesystem>
#include <future>
#include <optional>
#include <string>

namespace vx::app {

render::Renderer::CaptureDesc captureDesc(const CaptureSettings& settings);
void writeCaptured(const std::filesystem::path& file, const CaptureSettings& settings, const std::vector<uint32_t>& pixels); // throws std::runtime_error

class CaptureJob {
public:
    ~CaptureJob(); // waits for the file

    void start(render::Renderer& renderer, const CaptureSettings& settings, const std::string& name); // problem() says if it did not work
    void stop(render::Renderer& renderer);
    void goOn(render::Renderer& renderer);   // with as many samples again
    void save(render::Renderer& renderer, const std::filesystem::path& folder); // what there is
    void update(render::Renderer& renderer, const std::filesystem::path& folder); // once per frame. Saves a finished picture

    bool isRunning() const { return isRunning_; }
    bool isSaving() const { return writing_.valid(); }
    const std::string& problem() const { return problem_; }
    const std::string& savedAs() const { return savedAs_; } // the last file
    double seconds() const { return seconds_; }             // that it has taken so far
    std::optional<double> secondsLeft() const;
    std::optional<render::Renderer::CaptureProgress> progress() const { return progress_; }

private:
    using Clock = std::chrono::steady_clock;
    CaptureSettings settings_;
    std::string name_;
    bool isRunning_ = false, isSaved_ = false;
    std::string problem_, savedAs_, writingTo_;
    std::future<std::string> writing_; // what went wrong, if anything
    std::optional<render::Renderer::CaptureProgress> progress_;
    double seconds_ = 0.0;
    Clock::time_point last_;
};

} // namespace vx::app

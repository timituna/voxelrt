#include "app/capture_job.h"

#include "core/log.h"
#include "gpu/context.h"
#include "io/image_io.h"

#include <format>
#include <stdexcept>

namespace vx::app {
namespace {

std::filesystem::path unusedFile(const std::filesystem::path& folder, const std::string& name, const char* extension) {
    std::string clean = name.empty() ? "Capture" : name;
    for (char& c : clean)
        if (static_cast<unsigned char>(c) < 32 || std::string_view("/\\:*?\"<>|").find(c) != std::string_view::npos) c = '_';
    for (int i = 1;; ++i)
        if (const std::filesystem::path file = folder / std::format("{} {}{}", clean, i, extension); !std::filesystem::exists(file)) return file;
}

} // namespace

render::Renderer::CaptureDesc captureDesc(const CaptureSettings& settings) {
    return {.size = {settings.width, settings.height}, .samples = settings.samples, .bounces = settings.bounces, .denoise = settings.denoise, .settings = settings.render};
}

void writeCaptured(const std::filesystem::path& file, const CaptureSettings& settings, const std::vector<uint32_t>& pixels) {
    (settings.format == CaptureFormat::Hdr ? io::writeCapturedHdr : io::writeCapturedPng)(file, settings.width, settings.height, pixels);
}

CaptureJob::~CaptureJob() {
    if (writing_.valid()) writing_.wait();
}

void CaptureJob::start(render::Renderer& renderer, const CaptureSettings& settings, const std::string& name) {
    problem_.clear();
    savedAs_.clear();
    settings_ = settings;
    name_ = name;
    isSaved_ = false;
    seconds_ = 0.0;
    progress_.reset();
    last_ = Clock::now();
    try {
        renderer.startCapture(captureDesc(settings));
        isRunning_ = true;
    } catch (const gpu::Error& error) {
        renderer.stopCapture();
        problem_ = error.what();
    }
}

void CaptureJob::stop(render::Renderer& renderer) {
    renderer.stopCapture();
    isRunning_ = false;
    progress_.reset();
}

void CaptureJob::goOn(render::Renderer& renderer) {
    settings_.samples *= 2;
    renderer.extendCapture(settings_.samples);
    isSaved_ = false;
    last_ = Clock::now();
}

void CaptureJob::save(render::Renderer& renderer, const std::filesystem::path& folder) {
    if (isSaving()) return;
    problem_.clear();
    try {
        std::filesystem::create_directories(folder);
        const std::filesystem::path file = unusedFile(folder, name_, settings_.format == CaptureFormat::Hdr ? ".hdr" : ".png");
        std::vector<uint32_t> pixels;
        pixels.reserve(std::size_t(settings_.width) * settings_.height);
        renderer.readCapture(settings_.format == CaptureFormat::Hdr, [&](std::span<const uint32_t> rows) { pixels.insert(pixels.end(), rows.begin(), rows.end()); });
        writingTo_ = file.string();
        writing_ = std::async(std::launch::async, [file, settings = settings_, pixels = std::move(pixels)]() -> std::string {
            try {
                writeCaptured(file, settings, pixels);
                return {};
            } catch (const std::exception& error) {
                return error.what();
            }
        });
    } catch (const std::exception& error) { // no space, no right to write there
        problem_ = std::format("The picture could not be saved: {}", error.what());
    }
}

void CaptureJob::update(render::Renderer& renderer, const std::filesystem::path& folder) {
    if (writing_.valid() && writing_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        if (const std::string error = writing_.get(); error.empty()) {
            savedAs_ = writingTo_;
            log::info("saved {}", savedAs_);
        } else {
            problem_ = std::format("The picture could not be saved: {}", error);
        }
    }
    if (!isRunning_) return;
    progress_ = renderer.captureProgress();
    const Clock::time_point now = Clock::now();
    if (progress_ && !progress_->isPreparing && !progress_->isDone) seconds_ += std::chrono::duration<double>(now - last_).count();
    last_ = now;
    if (progress_ && progress_->isDone && !isSaved_ && !isSaving()) {
        isSaved_ = true; // once, also if it fails: the user can try again
        save(renderer, folder);
    }
}

std::optional<double> CaptureJob::secondsLeft() const {
    if (!progress_ || progress_->part <= 0.0 || seconds_ < 2.0) return std::nullopt; // the first moments say little
    return seconds_ * (1.0 - progress_->part) / progress_->part;
}

} // namespace vx::app

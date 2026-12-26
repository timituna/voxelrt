// The window loop: wiring and the frame phases (design 4.1). This file has one owner; other modules add a
// flag in options.cpp and a construction call here.
#include "app/windowed.h"

#include "app/capture_job.h"
#include "app/game.h"
#include "app/gui_test.h"
#include "app/paths.h"
#include "app/script_library.h"
#include "app/session.h"
#include "app/settings_control.h"
#include "core/log.h"
#include "core/systems.h"
#include "core/water.h"
#include "io/image_import.h"
#include "io/image_io.h"
#include "io/project_file.h"
#include "io/settings_file.h"
#include "io/recent_projects.h"
#include "io/vox_import.h"
#include "present/display.h"
#include "present/file_dialog.h"
#include "present/window.h"
#include "render/extract.h"
#include "render/renderer.h"

#if VX_HAS_EDITOR
#include "editor/editor.h"
#include "editor/launcher.h"
#endif

#include <chrono>
#include <ctime>
#include <deque>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

namespace vx::app {
namespace {

namespace fs = std::filesystem;

// Turns the resolution setting into pixels. "Match viewport" waits until the panel stops being resized.
class ResolutionControl {
public:
    glm::uvec2 resolve(std::optional<glm::uvec2> custom, RenderResolution wanted, glm::uvec2 viewport, VkExtent2D current) {
        if (custom) return *custom;
        switch (wanted) {
        case RenderResolution::R720p: return {1280, 720};
        case RenderResolution::R1080p: return {1920, 1080};
        case RenderResolution::R1440p: return {2560, 1440};
        case RenderResolution::R4K: return {3840, 2160};
        case RenderResolution::MatchViewport: break;
        }
        const glm::uvec2 now(current.width, current.height);
        if (viewport.x < 16 || viewport.y < 16) return now;
        if (viewport != lastViewport_) {
            lastViewport_ = viewport;
            stableSince_ = std::chrono::steady_clock::now();
        }
        constexpr auto kSettleTime = std::chrono::milliseconds(150);
        return std::chrono::steady_clock::now() - stableSince_ >= kSettleTime ? viewport : now;
    }

private:
    glm::uvec2 lastViewport_{0};
    std::chrono::steady_clock::time_point stableSince_{};
};

int64_t secondsSince1970() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

[[maybe_unused]] std::string dateAndTime(int64_t since1970) {
    char text[32] = "";
    const auto time = static_cast<std::time_t>(since1970);
    if (const std::tm* local = std::localtime(&time)) std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M", local);
    return text;
}

class WindowedApp {
public:
    explicit WindowedApp(const Options& options)
        : options_(options), window_("voxel-app", 1600, 900), context_(contextDesc()), validation_(context_.validationStats()),
          surface_(window_, context_.instance()), preferences_(preferencesFolder()), settings_(preferenceFile("settings.json"), options),
          deviceSelected_(selectDevice()), frames_(context_), timer_(context_),
          display_(context_, window_, surface_.handle(),
                   {.vsync = settings_.current().display.vsync, .layoutFile = preferenceFile("layout.ini").string()}) {
        if (!preferences_.empty()) recent_ = io::loadRecentProjects(preferenceFile("recent.json"));
#if VX_HAS_EDITOR
        frameInfo_.deviceName = context_.deviceReport().name;
        frameInfo_.deviceDriver = context_.deviceReport().driver;
        frameInfo_.deviceWarning = context_.deviceChoice().warning;
        frameInfo_.validationActive = context_.validationActive();
        if (!display_.canDisableVsync())
            frameInfo_.unavailableSettings["vsync"] = "This display always waits for the refresh (no other present mode).";
        const char* home = std::getenv("HOME");
        launcher_ = std::make_unique<editor::Launcher>(home ? home : fs::current_path().string());
        refreshRecentList();
#endif
        if (!options.project.empty()) {
            if (!askAboutRecovery(options.project)) setSession(openProject(options.project, false));
        }
        else if (options.scene || !kHasEditor) setSession(Session::builtIn(options.scene.value_or(SceneKind::Default)));
    }
    ~WindowedApp() {
        settings_.saveIfChanged();
        context_.waitIdle();
    }

    // Returns the number of failed checks of a scripted run.
    std::size_t run() {
        try {
            for (uint32_t frame = 0; running_ && (options_.frames == 0 || frame < options_.frames); ++frame) runFrame();
        } catch (...) {
            rescue();
            throw;
        }
        if (!guiTest_) return 0;
        return guiTest_->failures().size() + (guiTestDone_ ? 0 : 1); // not done = cut short
    }
    std::shared_ptr<const gpu::ValidationStats> validation() const { return validation_; }

private:
#if VX_HAS_EDITOR
    static constexpr bool kHasEditor = true;
#else
    static constexpr bool kHasEditor = false;
#endif

    // ---- wiring -----------------------------------------------------------------------------

    gpu::ContextDesc contextDesc() const {
        gpu::ContextDesc desc;
        desc.validation = options_.validation;
        desc.debugPrintf = options_.debugPrintf;
        desc.instanceExtensions = window_.vulkanExtensions();
        return desc;
    }
    bool selectDevice() {
        context_.selectDevice(surface_.handle(), options_.device);
        return true;
    }
    fs::path preferencesFolder() const {
        // A scripted run must not depend on, or change, what the user has set up.
        fs::path folder = options_.preferences;
        if (folder.empty() && !options_.guiTest) folder = present::preferencesPath();
        if (!folder.empty()) fs::create_directories(folder);
        return folder;
    }
    fs::path preferenceFile(const char* name) const { return preferences_.empty() ? preferences_ : preferences_ / name; }

    // ---- the open project -------------------------------------------------------------------

    std::unique_ptr<Session> openProject(const fs::path& folder, bool useRecovery) {
        std::unique_ptr<Session> session = Session::open(folder, useRecovery);
        for (const std::string& warning : session->warnings()) log::warn("{}", warning);
        return session;
    }

    // Phase 1 only: the renderer goes away together with the project it shows.
    void setSession(std::unique_ptr<Session> session) {
        context_.waitIdle();
        if (renderer_) capture_.stop(*renderer_);
        captureFolder_.clear();
        stopPlaying();
        lastConsole_.clear();
        library_.reset();
        display_.setSceneImage(VK_NULL_HANDLE);
        sceneTexture_ = ImTextureID_Invalid;
        renderer_.reset();
        lastPick_.reset();
        session_ = std::move(session);
#if VX_HAS_EDITOR
        editor_.reset();
#endif
        if (!session_) {
            window_.setTitle("voxel-app");
            return;
        }
        updateDerived(session_->world()); // the UI phase of the first frame already reads it
        const glm::uvec2 size = resolution_.resolve(settings_.customSize(), settings_.current().render().resolution, viewport_, {1280, 720});
        renderer_ = std::make_unique<render::Renderer>(
            context_, render::RendererDesc{.shaderDir = baseDir() / "shaders", .extent = {size.x, size.y},
                                           .settings = settings_.current().render(), .decodeImage = io::decodeImage,
                                           .debugPrintf = options_.debugPrintf, .compileInBackground = !options_.guiTest});
        sceneTexture_ = display_.setSceneImage(renderer_->output().view());
        session_->history().setChunkLimit(renderer_->maxChunks());
        window_.setTitle((session_->name() + " - voxel-app").c_str());
        if (options_.guiTest) guiTest_ = std::make_unique<GuiTest>(window_, *session_, *renderer_, display_);
#if VX_HAS_EDITOR
        session_->world().events().sink<EntityDestroyed>().connect<&editor::Editor::onEntityDestroyed>(editor_);
        std::vector<std::string> notes = session_->warnings();
        const bool isOlder = session_->format() < io::kProjectFormatVersion;
        if (isOlder)
            notes.push_back(std::format("This project was made with an older version. The next save converts it to the new format, which older versions "
                                        "cannot open. The old files are then kept in the folder \"{}\".", io::backupFolder(session_->format())));
        if (!session_->warnings().empty()) editor_.showProblems("Some parts of this project could not be loaded:", notes);
        else if (isOlder) editor_.showProblems("About this project:", notes);
#endif
        openScripts();
        rememberSession();
    }

    // The folder scripts/ of the project, and the files that help with writing them.
    void openScripts() {
        library_ = std::make_unique<ScriptLibrary>(session_->folder());
        if (session_->format() == io::kProjectFormatVersion) writeScriptHelp(session_->folder()); // else with the first save
#if VX_HAS_EDITOR
        std::vector<std::string> notes;
        for (const std::string& path : missingScripts(session_->world(), library_->files()))
            notes.push_back(std::format("{} is not in the folder scripts. If it was renamed, select an object that uses it: the inspector asks where it is now.", path));
        if (session_->scriptApi() != kScriptApiVersion)
            notes.push_back(std::format("The scripts of this project were written for version {} of the functions for scripts, and this program has version {}. "
                                        "Some of them may have to be changed.", session_->scriptApi(), kScriptApiVersion));
        if (!notes.empty()) editor_.addProblems("About the scripts of this project:", notes);
#endif
    }

    // ---- play (design v3 3) -------------------------------------------------------------------

    World& shownWorld() { return game_ ? game_->world() : session_->world(); }

    void play() {
        if (playState_ == PlayState::Edit) {
            library_->refresh();
            updateDerived(session_->world());
            try {
                game_ = std::make_unique<Game>(session_->world(), Game::Desc{.scripts = library_->texts(), .graphics = settings_.current().render()});
            } catch (const std::runtime_error& error) {
                log::error("{}", error.what());
#if VX_HAS_EDITOR
                editor_.showProblems("The scene cannot be played.", {error.what()});
#endif
                return;
            }
#if VX_HAS_EDITOR
            editor_.beginPlay();
#endif
            linesBefore_ += lastLines_;
        } else if (playState_ == PlayState::Paused) {
            game_->dropFreeCamera();
        }
        playState_ = PlayState::Playing;
        lastFrame_ = std::chrono::steady_clock::now();
    }
    void stopPlaying() {
        if (!game_) return;
        game_->stop();
        lastConsole_ = game_->console();
        lastLines_ = game_->linesWritten();
        game_.reset();
        gate_ = {};
        playState_ = PlayState::Edit;
        lastPick_.reset();
#if VX_HAS_EDITOR
        editor_.endPlay();
#endif
    }
    // Phases 4 to 6 of the game.
    void advanceGame() {
        const auto now = std::chrono::steady_clock::now();
        const float seconds = isScripted() ? Game::kStep : std::chrono::duration<float>(now - lastFrame_).count();
        lastFrame_ = now;
        const InputState input = gate_.pass(window_.input(), window_.gameHasInput() && playState_ == PlayState::Playing);
        if (playState_ == PlayState::Playing) game_->advance(seconds, input);
        else if (std::exchange(stepsOnce_, false)) game_->advance(Game::kStep);
        else game_->play().updateDerived(); // what the user changes is seen at once
    }

    // True if the user has to choose first; the answer arrives in launcherUi().
    bool askAboutRecovery([[maybe_unused]] const fs::path& folder) {
        const std::optional<Session::Recovery> found = Session::newerRecovery(folder);
        if (!found) return false;
#if VX_HAS_EDITOR
        const auto text = [](fs::file_time_type time) {
            const auto system = std::chrono::time_point_cast<std::chrono::seconds>(std::chrono::file_clock::to_sys(time));
            return dateAndTime(system.time_since_epoch().count());
        };
        setSession(nullptr);
        recoveryOf_ = folder;
        const fs::path name = folder.has_filename() ? folder.filename() : folder.parent_path().filename(); // "project/"
        launcher_->askAboutRecovery(name.string(), text(found->savedAt), text(found->recoveredAt));
        return true;
#else
        log::warn("there is an automatic copy that is newer than the last save; open the project with the editor to use it");
        return false;
#endif
    }

    void autosaveIfDue() {
#if VX_HAS_EDITOR
        if (!session_ || editor_.isBusy()) return;
        try {
            if (session_->autosaveIfDue(std::chrono::steady_clock::now(), storage_, unfinishedMove())) log::info("automatic copy written");
        } catch (const std::runtime_error& error) {
            log::error("automatic copy: {}", error.what());
            editor_.showMessage(std::string("The automatic copy could not be written: ") + error.what());
        }
#endif
    }
    std::optional<Edit> unfinishedMove() const {
#if VX_HAS_EDITOR
        return editor_.unfinishedMove(session_->world());
#else
        return {};
#endif
    }
    // The GPU is lost or something else ends the program in the middle of the work.
    void rescue() noexcept {
        try {
            if (!session_ || !session_->hasUnsavedChanges()) return;
            session_->autosave(storage_, unfinishedMove());
            log::info("wrote a copy with the unsaved changes; it is offered the next time the project is opened");
        } catch (const std::exception& error) {
            log::error("the unsaved changes are lost: {}", error.what());
        }
    }

    void rememberSession() {
        if (session_->folder().empty()) return;
        io::rememberProject(recent_, {session_->name(), session_->folder(), secondsSince1970()});
        storeRecentList();
    }
    void storeRecentList() {
        if (!preferences_.empty()) io::saveRecentProjects(preferenceFile("recent.json"), recent_);
#if VX_HAS_EDITOR
        refreshRecentList();
#endif
    }

    bool save() {
        try {
            session_->save(storage_);
            log::info("saved {}", session_->folder().string());
            return true;
        } catch (const std::runtime_error& error) {
            log::error("{}", error.what());
#if VX_HAS_EDITOR
            editor_.showProblems("The project could not be saved. The previous save is untouched.", {error.what()});
#endif
            return false;
        }
    }

    // Something that ends the current session. Unsaved changes are never dropped without asking (E4).
    void leave([[maybe_unused]] std::string before, std::function<void()> then) {
        const auto action = [this, then = std::move(then)] {
            if (session_) session_->discardRecovery();
            then();
        };
        if (!session_ || !session_->hasUnsavedChanges()) {
            atFrameStart_ = action;
            return;
        }
#if VX_HAS_EDITOR
        if (leaveAction_) return; // already asking
        leaveAction_ = action;
        editor_.askAboutUnsavedChanges(std::move(before));
#else
        atFrameStart_ = action; // nothing here can change the project
#endif
    }
    void quit() {
#if VX_HAS_EDITOR
        if (session_) // the window can be closed in the middle of a move
            if (const std::optional<Edit> move = editor_.finishMove(session_->world()); move && !perform(*move)) return;
#endif
        leave("quitting", [this] { running_ = false; });
    }

    bool perform(const Edit& edit) {
        const std::string error = session_->history().perform(session_->world(), edit);
        if (error.empty()) return true;
        log::warn("rejected: {}: {}", edit.name, error);
#if VX_HAS_EDITOR
        editor_.onEditRefused(edit, error);
#endif
        return false;
    }

    bool changeGame(const Edit& edit) {
        const std::string error = game_->change(edit);
#if VX_HAS_EDITOR
        if (!error.empty()) editor_.showMessage("Not possible: " + error);
#endif
        return error.empty();
    }

    // ---- the frame --------------------------------------------------------------------------

    void runFrame() {
        // ---- 1. platform: events, then everything that needs the device idle ---------------------
        // In the background ten frames per second are enough, unless the game runs. Any event ends the wait.
        if (!isScripted() && !window_.hasFocus() && playState_ != PlayState::Playing) window_.waitForEvent(100);
        const present::Window::Events events = window_.pollEvents();
        if (events.quit || (events.escape && !kHasEditor)) quit();
        if (const auto action = std::exchange(atFrameStart_, nullptr)) action();
        if (!running_) return;
        if (window_.isHidden() || window_.pixelSize().width == 0) { // the GPU rests, but nothing gets lost
            autosaveIfDue();
            if (guiTest_) guiTest_->whileHidden();
            window_.waitForEvent(250);
            return;
        }
        if (!ImGui::IsAnyItemActive()) settings_.saveIfChanged(); // not on every step of a drag
        display_.setVsync(settings_.current().display.vsync);
        if (renderer_) applyRenderSettings();

        // ---- 2. ui: panels read the World and return Edits and requests ----------------------------
        std::vector<Edit> edits;
        std::optional<render::PickRequest> pick;
        if (library_ && playState_ == PlayState::Edit) library_->refreshIfDue(std::chrono::steady_clock::now());
        display_.beginGui();
#if VX_HAS_EDITOR
        editor::Output ui;
        if (session_) ui = editorUi(edits, pick);
        else launcherUi();
        pollFileDialog();
#else
        viewport_ = drawPlainView();
#endif
        if (guiTest_) {
            const bool more = guiTest_->step({.edits = edits,
                                              .changeSettings =
                                                  [&](const GraphicsSettings& next) {
                                                      settings_.change(next);
                                                      settings_.dropCustomSize();
                                                  },
                                              .play = [&](bool wanted) { wanted ? play() : stopPlaying(); },
                                              .capture = [&](bool wanted) {
                                                  if (!wanted) return capture_.stop(*renderer_);
                                                  capture_.start(*renderer_, settings_.current().capture, session_->name());
                                              },
                                              .game = game_.get()});
            guiTestDone_ = !more;
            running_ = more;
            pick = guiTest_->pickRequest();
        }
        display_.endGui();

        // ---- 3. commands: the only place where intent changes the World --------------------------
        if (session_) {
            bool isAllDone = true;
            for (const Edit& edit : edits) isAllDone &= game_ ? changeGame(edit) : perform(edit);
#if VX_HAS_EDITOR
            handleRequests(ui, isAllDone);
#endif
            session_->world().events().update();
            autosaveIfDue();
        }

        // ---- 4. scripts, 5. simulation, 6. derived ------------------------------------------------
        if (playState_ != PlayState::Playing) window_.giveInputToGame(false);
        if (game_) advanceGame();
        else if (session_) updateDerived(session_->world());

        // ---- 7. extract -----------------------------------------------------------------------------
        std::optional<render::SceneView> view;
        if (session_) {
            render::ViewOptions options;
#if VX_HAS_EDITOR
            if (!game_ && !capture_.isRunning()) {
                const editor::ViewAdditions additions = editor_.additions(session_->world());
                options = {additions.openGroup, additions.selection, additions.selectionOrigin, {}, additions.cameraEffects};
            }
#endif
            const auto now = std::chrono::steady_clock::now();
            options.seconds = isScripted() ? Game::kStep : std::chrono::duration<float>(now - std::exchange(lastView_, now)).count();
            if (game_) options.particles = game_->particles();
            view = render::extract(shownWorld(), options);
            view->spreadUploads = game_ != nullptr;
            instancesLeftOut_ = view->instancesLeftOut;
            renderer_->prepare(*view);
        }

        // ---- 8. render -----------------------------------------------------------------------------
        gpu::FrameSlot& slot = frames_.waitForSlot();
        if (std::vector<gpu::PassTime> times = timer_.collect(slot.index); !times.empty()) {
            passTimes_ = std::move(times);
            if (renderer_) renderer_->addGpuTimes(passTimes_, window_.refreshRate());
        }
        if (renderer_) lastPick_ = renderer_->collectPick(slot.index);
        if (lastPick_ && guiTest_) guiTest_->onPick(*lastPick_);
        const std::optional<uint32_t> image = display_.acquire(slot);
        if (!image) {
            if (renderer_) renderer_->skip();
            return;
        }
        frames_.begin(slot);
        timer_.begin(slot.cmd, slot.index);
        if (renderer_) renderer_->record(slot.cmd, slot.index, *view, timer_, pick);
        display_.recordGui(slot.cmd, *image);
        timer_.endPass(slot.cmd, slot.index, "gui");
        frames_.submit(slot, display_.renderDone(*image));
        display_.present(*image);
    }

    bool isScripted() const { return options_.guiTest || options_.frames > 0; }

    const RenderSettings& renderSettings() const { return game_ ? game_->graphics() : settings_.current().render(); }

    void applyRenderSettings() {
        renderer_->apply(renderSettings());
        const glm::uvec2 wanted = resolution_.resolve(settings_.customSize(), renderSettings().resolution, viewport_, renderer_->extent());
        if (wanted != glm::uvec2(renderer_->extent().width, renderer_->extent().height)) {
            renderer_->setExtent({wanted.x, wanted.y});
            sceneTexture_ = display_.setSceneImage(renderer_->output().view());
        }
#ifndef NDEBUG
        renderer_->reloadShaderIfChanged();
#endif
    }

#if VX_HAS_EDITOR
    // ---- editor and launcher ----------------------------------------------------------------

    void fillFrameInfo() {
        const gpu::MemoryUsage memory = context_.memoryUsage();
        const UndoStack& history = session_->history();
        editor::FrameInfo& info = frameInfo_;
        info.project = {.name = session_->name(), .path = session_->folder().string(), .unsaved = session_->hasUnsavedChanges(),
                        .undo = {}, .redo = {}, .undoBytes = history.memoryUsed()};
        if (history.canUndo()) info.project.undo = history.undoName();
        if (history.canRedo()) info.project.redo = history.redoName();
        info.play = playState_;
        info.playTime = game_ ? game_->time() : 0.0;
        info.gameHasInput = window_.gameHasInput();
        info.input = &window_.input();
        info.console = game_ ? &game_->console() : &lastConsole_;
        info.consoleLines = linesBefore_ + (game_ ? game_->linesWritten() : lastLines_);
        info.scripts = &library_->files();
        info.sceneTexture = sceneTexture_;
        info.renderSize = {renderer_->extent().width, renderer_->extent().height};
        info.settings = settings_.current();
        info.settings.render() = renderSettings();
        info.scaledSize = renderer_->renderSize();
        info.isCompiling = renderer_->isCompiling();
        info.customSize = settings_.customSize();
        info.samples = renderer_->samples();
        fillCaptureInfo();
        info.pick.reset();
        if (lastPick_) info.pick = editor::PickAnswer{lastPick_->request.id, lastPick_->request.pixel, lastPick_->hit, lastPick_->entity, lastPick_->cell, lastPick_->normal};
        info.instancesLeftOut = instancesLeftOut_;
        info.renderProblem = renderer_->problem();
        info.memoryUsed = memory.used;
        info.memoryBudget = memory.budget;
        info.voxelMemory = renderer_->voxelMemory();
        info.imageMemory = renderer_->imageMemory();
        info.lampsMarked = renderer_->lamps().marked();
        info.lampsUsed = renderer_->lamps().used();
        info.validationMessages = validation_->messages;
        info.gpuPasses.clear();
        for (const gpu::PassTime& pass : passTimes_) info.gpuPasses.push_back({pass.name, pass.ms});
    }

    void fillCaptureInfo() {
        capture_.update(*renderer_, captureFolder());
        const std::optional<render::Renderer::CaptureProgress> progress = capture_.progress();
        const CaptureSettings& wanted = settings_.current().capture;
        frameInfo_.capture = {.isRunning = capture_.isRunning(), .isPreparing = !progress || progress->isPreparing, .isDone = progress && progress->isDone,
                              .isSaving = capture_.isSaving(), .samples = progress ? progress->samples : 0, .wanted = progress ? progress->wanted : 0,
                              .part = progress ? progress->part : 0.0, .seconds = capture_.seconds(), .secondsLeft = capture_.secondsLeft(),
                              .folder = captureFolder().string(), .savedAs = capture_.savedAs(), .problem = capture_.problem(),
                              .bytesNeeded = render::Renderer::captureMemory({wanted.width, wanted.height}, wanted.denoise)};
    }
    // The one of the project, unless the user has chosen another one.
    fs::path captureFolder() const {
        if (!captureFolder_.empty()) return captureFolder_;
        if (!session_->folder().empty()) return session_->folder() / "captures";
        const char* const home = std::getenv("HOME");
        return (home ? fs::path(home) : fs::current_path()) / "captures";
    }
    void handleCapture(editor::CaptureRequest request) {
        switch (request) {
        case editor::CaptureRequest::Start: capture_.start(*renderer_, settings_.current().capture, session_->name()); break;
        case editor::CaptureRequest::Save: capture_.save(*renderer_, captureFolder()); break;
        case editor::CaptureRequest::Continue: capture_.goOn(*renderer_); break;
        case editor::CaptureRequest::Stop: capture_.stop(*renderer_); break;
        }
    }

    editor::Output editorUi(std::vector<Edit>& edits, std::optional<render::PickRequest>& pick) {
        fillFrameInfo();
        if (game_) game_->showProperties(editor_.selectedEntity());
        editor::Output ui = editor_.draw(shownWorld(), frameInfo_);
        viewport_ = editor_.viewportPixels();
        edits = std::exchange(ui.edits, {});
        if (ui.pick) pick = render::PickRequest{ui.pick->pixel, ui.pick->id};
        if (ui.settings && game_) {
            game_->setGraphics(ui.settings->render());
            GraphicsSettings kept = settings_.current(); // those of the display are the user's, also now
            kept.display = ui.settings->display;
            kept.presets = ui.settings->presets;
            kept.capture = ui.settings->capture;
            settings_.change(kept);
        } else if (ui.settings) settings_.change(*ui.settings);
        if (ui.cameraMove && playState_ == PlayState::Paused) game_->moveFreeCamera(*ui.cameraMove);
        else if (ui.cameraMove && game_) game_->moveCamera(*ui.cameraMove);
        if (ui.resolutionPicked) settings_.dropCustomSize();
        if (ui.giveInputToGame) window_.giveInputToGame(true);
        if (!capture_.isRunning()) { // then they stay where they are
            if (ui.previewWaves) moveWaves(session_->world(), ImGui::GetIO().DeltaTime);
            else stopWaves(session_->world());
        }
        return ui;
    }

    // In phase 3, after the edits of the frame: what is saved, undone or left includes them.
    void handleRequests(const editor::Output& ui, bool isAllDone) {
        for (const editor::Request request : ui.requests) {
            const bool needsEdits = request == editor::Request::Save || request == editor::Request::CloseProject || request == editor::Request::Quit ||
                                    request == editor::Request::Play;
            if (isAllDone || !needsEdits) handle(request); // otherwise the user is told why it was not possible
        }
        if (ui.capture) handleCapture(*ui.capture);
        if (ui.createScript) createScript(*ui.createScript);
        if (ui.openScript) openScript(*ui.openScript);
        if (!isAllDone) return;
        if (ui.openProject) leave("opening another project", [this, path = *ui.openProject] { tryToOpen(path); });
        if (ui.importVox) importVox(*ui.importVox);
        if (ui.exportPreset && fileDialog_.chooseFolder(window_.handle()))
            dialogAnswer_ = [this, preset = *ui.exportPreset](const std::string& path) { exportPreset(preset, path); };
        if (ui.importImage) importImage(*ui.importImage);
        if (ui.unsavedAnswer) {
            const auto action = std::exchange(leaveAction_, nullptr);
            if (*ui.unsavedAnswer == editor::UnsavedAnswer::Discard || (*ui.unsavedAnswer == editor::UnsavedAnswer::Save && save()))
                atFrameStart_ = action;
        }
    }

    void handle(editor::Request request) {
        switch (request) {
        case editor::Request::Undo: session_->history().undo(session_->world()); break;
        case editor::Request::Redo: session_->history().redo(session_->world()); break;
        case editor::Request::Save:
            if (save()) editor_.showMessage("Saved.");
            break;
        case editor::Request::CloseProject:
            leave("closing the project", [this] { setSession(nullptr); });
            break;
        case editor::Request::Quit: quit(); break;
        case editor::Request::BrowseForProject:
            if (fileDialog_.chooseFolder(window_.handle()))
                dialogAnswer_ = [this](const std::string& path) { if (session_) editor_.onFolderChosen(path); };
            break;
        case editor::Request::BrowseForVoxFile:
            if (fileDialog_.chooseFile(window_.handle(), "MagicaVoxel scenes", "vox"))
                dialogAnswer_ = [this](const std::string& path) { if (session_) editor_.onVoxFileChosen(path); };
            break;
        case editor::Request::BrowseForImage:
            if (fileDialog_.chooseFile(window_.handle(), "Images", "png;jpg;jpeg;hdr"))
                dialogAnswer_ = [this](const std::string& path) { if (session_) editor_.onImageChosen(path); };
            break;
        case editor::Request::BrowseForPreset:
            if (fileDialog_.chooseFile(window_.handle(), "Graphics presets", "json"))
                dialogAnswer_ = [this](const std::string& path) { importPreset(path); };
            break;
        case editor::Request::BrowseForCaptures:
            if (fileDialog_.chooseFolder(window_.handle())) dialogAnswer_ = [this](const std::string& path) { captureFolder_ = path; };
            break;
        case editor::Request::Play: play(); break;
        case editor::Request::Pause:
            if (game_) playState_ = PlayState::Paused;
            break;
        case editor::Request::Step: stepsOnce_ = playState_ == PlayState::Paused; break;
        case editor::Request::Stop: stopPlaying(); break;
        }
    }

    void createScript(const std::string& path) {
        try {
            library_->create(path);
            openScript(path);
        } catch (const std::runtime_error& error) {
            log::error("{}", error.what());
            editor_.showProblems("The script could not be created.", {error.what()});
        }
    }
    void openScript(const std::string& path) {
        const fs::path file = library_->fileOf(path);
        if (const std::string error = present::openInDefaultProgram(file); !error.empty())
            editor_.showProblems("No program could be started for this kind of file.", {error, "Open this file in a text editor of your choice: " + file.string()});
    }

    void importImage(const editor::ImageChoice& choice) {
        const std::string name = fs::path(choice.path).filename().string();
        std::string error;
        try {
            World& world = session_->world();
            error = session_->history().perform(world, {"Add " + name, choice.material.isNull() ? io::importSkyImage(choice.path, world) : io::importImage(choice.path, world, choice.material, choice.side, choice.kind), 0, true});
        } catch (const std::exception& failure) {
            error = failure.what();
        }
        if (!error.empty()) editor_.showProblems("The image was not added.", {error});
    }

    void importPreset(const std::string& path) {
        try {
            GraphicsSettings settings = settings_.current();
            UserPreset preset = io::loadPreset(path);
            std::erase_if(settings.presets, [&](const UserPreset& p) { return p.name == preset.name && p.mode == preset.mode; });
            const std::string name = preset.name;
            settings.presets.push_back(std::move(preset));
            settings_.change(settings);
            if (session_) editor_.showMessage(std::format("Imported the preset \"{}\".", name));
        } catch (const std::exception& error) {
            if (session_) editor_.showProblems("The preset could not be imported", {error.what()});
        }
    }

    void exportPreset(const UserPreset& preset, const std::string& folder) {
        std::string name = preset.name;
        for (char& c : name)
            if (static_cast<unsigned char>(c) < 32 || std::string_view("/\\:*?\"<>|.").find(c) != std::string_view::npos) c = '_';
        const std::filesystem::path file = std::filesystem::path(folder) / (name + ".json");
        try {
            if (std::filesystem::exists(file)) throw std::runtime_error(std::format("{} exists already.", file.string()));
            io::savePreset(file, preset);
            if (session_) editor_.showMessage(std::format("Saved as {}.", file.string()));
        } catch (const std::exception& error) {
            if (session_) editor_.showProblems("The preset could not be exported", {error.what()});
        }
    }

    void importVox(const std::string& path) {
        const std::string name = fs::path(path).filename().string();
        try {
            World& world = session_->world();
            const io::VoxImport import = io::importVox(path, world);
            const std::string error = session_->history().perform(world, {"Import " + name, import.commands, 0, true});
            if (!error.empty()) throw std::runtime_error(error);
            editor_.select(import.root);
            if (import.objects > gpu::kMaxInstances)
                editor_.showProblems(name + " was imported.", {std::format("It has {} objects, and only the {} groups nearest to the camera are drawn.",
                                                                           import.objects, gpu::kMaxInstances)});
            else editor_.showMessage(std::format("Imported {}: {}.", name, import.objects == 1 ? "1 object" : std::format("{} objects", import.objects)));
        } catch (const std::exception& error) {
            log::warn("{}", error.what());
            editor_.showProblems("Nothing was imported.", {error.what()});
        }
    }

    void tryToOpen(const std::string& path, std::optional<bool> useRecovery = {}) {
        try {
            if (useRecovery || !askAboutRecovery(path)) setSession(openProject(path, useRecovery.value_or(false)));
        } catch (const std::exception& error) { // whatever is wrong with one project must not end the program
            reportOpenError(error.what());
        }
    }
    void reportOpenError(const std::string& error) {
        log::error("{}", error);
        if (session_) editor_.showProblems("The project could not be opened.", {error});
        else launcher_->showError(error);
    }

    void launcherUi() {
        const editor::LauncherOutput ui = launcher_->draw(recentList_);
        if (ui.quit) running_ = false;
        if (ui.open) atFrameStart_ = [this, path = *ui.open] { tryToOpen(path); };
        if (ui.useRecovery) atFrameStart_ = [this, use = *ui.useRecovery] { tryToOpen(recoveryOf_.string(), use); };
        if (ui.create) {
            atFrameStart_ = [this, wanted = *ui.create] {
                try {
                    setSession(Session::create(wanted.location, wanted.name, wanted.voxelSize, storage_));
                } catch (const std::exception& error) {
                    reportOpenError(error.what());
                }
            };
        }
        if (ui.forget) {
            std::erase_if(recent_, [&](const io::RecentProject& p) { return p.path.string() == *ui.forget; });
            storeRecentList();
        }
        if (ui.browse && fileDialog_.chooseFolder(window_.handle())) {
            dialogAnswer_ = [this, purpose = *ui.browse](const std::string& path) {
                if (session_) return; // opened in the meantime
                launcher_->onFolderChosen(purpose, path);
                if (purpose != editor::FolderPurpose::NewProjectLocation) atFrameStart_ = [this, path] { tryToOpen(path); };
            };
        }
    }

    void refreshRecentList() {
        recentList_.clear();
        for (const io::RecentProject& project : recent_)
            recentList_.push_back({project.name, project.path.string(), dateAndTime(project.lastOpened), !io::isProjectFolder(project.path)});
    }

    void pollFileDialog() {
        const auto result = fileDialog_.poll();
        if (!result) return;
        if (!result->error.empty()) {
            const std::string text = "This desktop offers no file dialog (" + result->error + "). Type the path instead.";
            if (session_) editor_.showProblems("Browse", {text});
            else launcher_->showError(text);
        } else if (!result->path.empty()) {
            dialogAnswer_(result->path);
        }
    }
#else
    // Without vx_editor the image simply fills the window.
    glm::uvec2 drawPlainView() {
        const VkExtent2D size = renderer_->extent();
        const ImVec2 area = ImGui::GetMainViewport()->Size;
        const float zoom = std::min(area.x / float(size.width), area.y / float(size.height));
        const ImVec2 lo((area.x - float(size.width) * zoom) * 0.5f, (area.y - float(size.height) * zoom) * 0.5f);
        const ImVec2 hi(lo.x + float(size.width) * zoom, lo.y + float(size.height) * zoom);
        ImGui::GetBackgroundDrawList()->AddImage(ImTextureRef(sceneTexture_), lo, hi);
        const ImVec2 density = ImGui::GetIO().DisplayFramebufferScale;
        return {uint32_t(area.x * density.x), uint32_t(area.y * density.y)};
    }
#endif

    // Construction order is destruction order reversed.
    const Options& options_;
    present::Window window_;
    gpu::Context context_;
    std::shared_ptr<const gpu::ValidationStats> validation_;
    present::Surface surface_;
    fs::path preferences_;
    SettingsControl settings_;
    bool deviceSelected_; // everything below needs the device
    gpu::FrameRing frames_;
    gpu::GpuTimer timer_;
    present::Display display_;
    ResolutionControl resolution_;
    DiskStorage storage_;
    std::vector<io::RecentProject> recent_;
#if VX_HAS_EDITOR
    editor::Editor editor_;
    std::unique_ptr<editor::Launcher> launcher_;
    std::vector<editor::LauncherProject> recentList_;
    editor::FrameInfo frameInfo_;
    present::FileDialog fileDialog_;
    fs::path recoveryOf_;                                // the project that askAboutRecovery() asks about
    std::function<void(const std::string&)> dialogAnswer_; // what to do with the path from the dialog
#endif
    std::unique_ptr<Session> session_;
    std::unique_ptr<ScriptLibrary> library_; // like renderer_
    std::unique_ptr<Game> game_;             // exists unless playState_ is Edit
    InputGate gate_; // between the user and the game
    PlayState playState_ = PlayState::Edit;
    bool stepsOnce_ = false;
    std::chrono::steady_clock::time_point lastFrame_{}, lastView_{};
    std::deque<ConsoleLine> lastConsole_; // of the last game
    uint64_t lastLines_ = 0, linesBefore_ = 0;
    std::unique_ptr<render::Renderer> renderer_; // exists exactly while a session does
    CaptureJob capture_;
    fs::path captureFolder_; // that the user has chosen
    std::unique_ptr<GuiTest> guiTest_;

    ImTextureID sceneTexture_ = ImTextureID_Invalid;
    glm::uvec2 viewport_{0};
    std::vector<gpu::PassTime> passTimes_;
    std::optional<render::Pick> lastPick_;
    uint32_t instancesLeftOut_ = 0;
    std::function<void()> atFrameStart_; // needs the device idle, so it runs in phase 1 of the next frame
    std::function<void()> leaveAction_;  // waits for the answer about unsaved changes
    bool running_ = true, guiTestDone_ = false;
};

} // namespace

int runWindowed(const Options& options) {
    std::shared_ptr<const gpu::ValidationStats> validation;
    std::size_t failures = 0;
    {
        WindowedApp app(options);
        validation = app.validation();
        failures = app.run();
    }
    if (failures > 0) {
        log::error("gui-test: {} checks failed", failures);
        return 1;
    }
    return exitCodeFor(*validation);
}

} // namespace vx::app

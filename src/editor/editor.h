// The editor service: draws all panels and turns what the user does into Edits (design 6.4, 9). It never
// touches files or the GPU: it returns requests, and vx_app carries them out (design v2 9).
#pragma once

#include "core/input.h"
#include "core/play_info.h"
#include "core/settings.h"
#include "core/undo.h"
#include "core/world.h"

#include <imgui.h>

#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vx::editor {

struct ProjectInfo {
    std::string name;
    std::string path; // empty: a built-in scene, which cannot be saved
    bool unsaved = false;
    std::optional<std::string> undo, redo; // names of the steps, if there are any
    std::size_t undoBytes = 0;
};

// What was under a pixel of the render image, in the frame in which the editor asked (design v2 6.3).
struct PickAnswer {
    uint64_t id = 0;       // of the question
    glm::uvec2 pixel{0};
    bool hit = false;      // false: only the sky
    Uuid entity;           // the group or the loose voxels; null: the selected voxels, see ViewAdditions
    glm::ivec3 cell{0};    // of the world
    glm::ivec3 normal{0};
};
struct PickQuestion {
    uint64_t id = 0;
    glm::uvec2 pixel{0};
};

// A large still picture that is being made (design v4 4).
struct CaptureInfo {
    bool isRunning = false;          // from Start to Stop, also when it is finished
    bool isPreparing = false, isDone = false, isSaving = false;
    uint32_t samples = 0, wanted = 0; // of each pixel; 0: until the user stops it
    double part = 0.0;               // from 0 to 1
    double seconds = 0.0;            // so far
    std::optional<double> secondsLeft;
    std::string folder, savedAs, problem;
    uint64_t bytesNeeded = 0;        // on the GPU, for the size that is chosen now
};
enum class CaptureRequest { Start, Save, Continue, Stop };

// Facts from the other modules.
struct FrameInfo {
    ProjectInfo project;

    ImTextureID sceneTexture = ImTextureID_Invalid;
    glm::uvec2 renderSize{0};              // of the picture
    glm::uvec2 scaledSize{0};              // what the upscaler makes it from
    bool isCompiling = false;              // the picture still has the settings from before
    GraphicsSettings settings;             // in use, including command-line overrides
    std::optional<glm::uvec2> customSize;  // --size WxH replaces settings.render().resolution
    std::map<std::string, std::string, std::less<>> unavailableSettings; // field name -> why
    uint32_t samples = 0;
    std::optional<PickAnswer> pick;
    uint32_t instancesLeftOut = 0;         // beyond the number of groups that can be visible at once

    struct Pass {
        const char* name;
        double ms;
    };
    std::vector<Pass> gpuPasses;

    CaptureInfo capture;

    PlayState play = PlayState::Edit;      // unless Edit, the World is the running copy of the scene (design v3 3)
    double playTime = 0.0;                 // seconds
    bool gameHasInput = false;             // the keyboard and the mouse belong to the game at the moment
    const InputState* input = nullptr;     // what the user does with them, whoever they belong to
    const std::deque<ConsoleLine>* console = nullptr; // of this or the last time
    uint64_t consoleLines = 0;             // so many were written
    const ScriptFiles* scripts = nullptr;  // in the project's folder

    std::string deviceName, deviceDriver;
    std::string deviceWarning; // e.g. software rendering
    std::string renderProblem; // why some voxels are not shown
    uint64_t memoryUsed = 0, memoryBudget = 0; // bytes
    uint64_t voxelMemory = 0;                  // of these, for voxels
    uint64_t imageMemory = 0;                  // and for the images of materials and the sky
    uint32_t lampsMarked = 0, lampsUsed = 0;   // as important, and those that are main lights
    bool validationActive = false;
    uint32_t validationMessages = 0;
};

enum class Request { Undo, Redo, Save, CloseProject, Quit, BrowseForProject, BrowseForVoxFile, BrowseForImage, Play, Pause, Step, Stop, BrowseForPreset, BrowseForCaptures };
enum class UnsavedAnswer { Save, Discard, Cancel };

struct ImageChoice { // a file for one side of a material, or for the sky
    std::string path;
    Uuid material; // null: the sky
    Side side = Side::Top;
    ImageKind kind = ImageKind::Colour;
};

struct Output {
    std::vector<Edit> edits;                     // performed in phase 3
    std::vector<Request> requests;
    std::optional<std::string> openProject;      // folder
    std::optional<std::string> importVox;        // file
    std::optional<ImageChoice> importImage;
    std::optional<UnsavedAnswer> unsavedAnswer;
    std::optional<GraphicsSettings> settings;    // not part of the World, not undoable
    bool resolutionPicked = false;               // drop customSize
    std::optional<UserPreset> exportPreset;      // as a file: the user chooses the folder
    std::optional<CaptureRequest> capture;
    std::optional<PickQuestion> pick;
    std::optional<Transform> cameraMove;         // during play, by flying around
    bool previewWaves = false;                   // the water moves, also while the scene is edited
    bool giveInputToGame = false;                // the user has clicked on the running game
    std::optional<std::string> createScript;     // a new file below scripts/
    std::optional<std::string> openScript;       // in the user's own editor
};

// What the renderer adds to the picture for the editor (design v2.5 3.3, 7.3).
struct ViewAdditions {
    Uuid openGroup;                    // seen first; everything else is dimmed
    VoxelVolume* selection = nullptr;  // the selected voxels, also while they are moved; null = there are none
    glm::ivec3 selectionOrigin{0};
    bool cameraEffects = true;         // of the active camera
};

class Editor {
public:
    Editor();
    ~Editor();

    // Phase 2. Reads the world, never changes it.
    Output draw(const World& world, const FrameInfo& frame);

    void reset();                                       // another project was opened
    void showMessage(std::string message);              // over the viewport, for a few seconds
    void showProblems(std::string title, std::vector<std::string> lines); // until the user closes it
    void addProblems(std::string title, std::vector<std::string> lines); // the same, together with what is shown already
    void askAboutUnsavedChanges(std::string before);    // "Save changes before <before>?"
    void onFolderChosen(std::string path);              // the answer to BrowseForProject
    void onVoxFileChosen(std::string path);             // the answer to BrowseForVoxFile
    void onImageChosen(std::string path);               // the answer to BrowseForImage
    void onEntityDestroyed(const EntityDestroyed& event); // connected to World::events()

    // The app could not perform one of the edits.
    void onEditRefused(const Edit& edit, const std::string& reason);

    // True while a drag is in progress: not a moment for undo or autosave.
    bool isBusy() const;

    // Voxels that are being moved are missing from the World until they are put down. This edit would do that: an
    // automatic copy of the project has to include it.
    std::optional<Edit> unfinishedMove(const World& world) const;
    std::optional<Edit> finishMove(const World& world); // the caller has to perform it

    // Size of the viewport panel's image area in framebuffer pixels, for "match viewport".
    glm::uvec2 viewportPixels() const;

    ViewAdditions additions(const World& world); // valid until the next draw()

    void select(Uuid entity); // of the scene itself: closes the open group
    Uuid selectedEntity() const; // null: none, or several

    // From now on draw() gets the World in which the user plays. What is selected and open in the edited one is put
    // aside until endPlay() (design v3 3.1).
    void beginPlay();
    void endPlay();

    struct State; // internal, see panels.h
    const State& state() const { return *state_; } // for tests

private:
    std::unique_ptr<State> state_, edited_; // edited_: exists while the user plays
};

} // namespace vx::editor

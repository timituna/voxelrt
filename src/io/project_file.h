// Projects on disk (design v2 8, ADR-0030): a folder with JSON files and one binary file per model.
//
//   project.vxproj          format version, name, voxel size, model list, scene list
//   materials.json          every material, by Uuid
//   scenes/main.vxscene     entities and their components
//   models/<uuid>.vxm       one per model, see core/model_codec.h
#pragma once

#include "core/world.h"
#include "io/files.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace vx::io {

inline constexpr int kProjectFormatVersion = 2; // 1: models had a size, and there were no loose voxels
inline constexpr const char* kProjectFileName = "project.vxproj";

// Which model contents are on disk already, so that saving writes only what changed.
using SavedModels = std::unordered_map<Uuid, uint64_t>; // model -> AssetInfo::revision

// Writes everything under temporary names first and renames only when that worked, project.vxproj last. If
// it throws std::runtime_error while writing, the previous save is untouched. `saved` belongs to this folder.
void saveProject(const std::filesystem::path& folder, const World& world, const std::string& name, SavedModels& saved,
                 Storage& storage);

struct LoadedProject {
    std::unique_ptr<World> world;
    std::string name;
    SavedModels saved;
    std::vector<std::string> warnings; // what was damaged or missing, for the user
};

// Throws std::runtime_error if the project cannot be opened at all. Smaller damage becomes a warning.
LoadedProject loadProject(const std::filesystem::path& folder);

bool isProjectFolder(const std::filesystem::path& folder);

} // namespace vx::io

// Projects on disk (design v2 8, design v2.5 8, ADR-0030): a folder with JSON files, and binary files with voxels.
//
//   project.vxproj          format version, name, voxel size, list of groups, list of scenes
//   materials.json          every material, with the number that voxels store
//   scenes/main.vxscene     the entities of the scene
//   scenes/main.vxm         the loose voxels, see core/volume_codec.h
//   groups/<uuid>.json      name and children of a group definition
//   groups/<uuid>.vxm       its voxels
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

// 1: models had a size, and there were no loose voxels. 2: palettes, and entities with parents.
inline constexpr int kProjectFormatVersion = 4;
inline constexpr const char* kProjectFileName = "project.vxproj";

// What is known about the files of a project.
struct SavedFiles {
    // What is on disk already, so that saving writes only what changed: file -> a number that stands for its contents.
    std::unordered_map<std::string, uint64_t> states;
    // Something was damaged when the project was opened. What it said is not known, so a group or an image that nothing
    // seems to use may belong to it: no files of them are deleted.
    bool keepUnused = false;
};

// Writes everything under temporary names first and renames only when that worked, project.vxproj last. If
// it throws std::runtime_error while writing, the previous save is untouched. `saved` belongs to this folder.
// Definitions that nothing uses are left out, and their files are deleted. Files that cannot be read are never
// overwritten or deleted, except those of groups that the user has deleted. A project of an older version that is in
// the folder is copied to backupFolder() first.
void saveProject(const std::filesystem::path& folder, const World& world, const std::string& name, SavedFiles& saved,
                 Storage& storage);

struct LoadedProject {
    std::unique_ptr<World> world;
    std::string name;
    SavedFiles saved;
    std::vector<std::string> warnings; // what was damaged or missing, for the user
    int format = kProjectFormatVersion; // an older one: saving keeps the old files in backupFolder(format)
    int scriptApi = kScriptApiVersion;  // for which its scripts were written
};

std::string backupFolder(int format); // within the project's folder

// Throws std::runtime_error if the project cannot be opened at all. Smaller damage becomes a warning.
LoadedProject loadProject(const std::filesystem::path& folder);

bool isProjectFolder(const std::filesystem::path& folder);

} // namespace vx::io

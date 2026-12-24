// Projects on disk (design v2 8, design v2.5 8, ADR-0030): a folder with JSON files, and binary files with voxels.
//
//   project.vxproj          format version, name, voxel size, list of groups, list of scenes
//   materials.json          every material, with the number that voxels store
//   scenes/main.vxscene     the entities of the scene
//   scenes/main.vxm         the loose voxels, see core/volume_codec.h
//   groups/<uuid>.json      name and children of a group definition
//   groups/<uuid>.vxm       its voxels
#pragma once

#include "core/volume_codec.h"
#include "core/world.h"
#include "io/files.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace vx::io {

// 1: models had a size, and there were no loose voxels. 2: palettes, and entities with parents.
inline constexpr int kProjectFormatVersion = 4;
inline constexpr const char* kProjectFileName = "project.vxproj";

// What is known about the files of a project. All names are relative to its folder.
struct SavedFiles {
    // The files that were loaded or saved, each with a number that stands for its contents, so that saving writes only
    // what changed. Only these are ever deleted: any other file was not made here, or came from somewhere else.
    std::unordered_map<std::string, uint64_t> states;
    // These say more than what could be loaded from them. Before something else takes their place, they are kept with
    // ".damaged" added to their names.
    std::set<std::string> damaged;
    // What a damaged file said is not known, so a group or an image that nothing seems to use may belong to it: nothing
    // is deleted.
    bool keepUnused = false;
};

// Writes everything under temporary names first and renames only when that worked, project.vxproj last. If
// it throws std::runtime_error while writing, the previous save is untouched. `saved` belongs to this folder.
// Definitions that nothing uses are left out, and their files are deleted. No contents that could not be loaded are
// ever overwritten or deleted, see SavedFiles. A project of an older version that is in the folder is copied to
// backupFolder() first.
void saveProject(const std::filesystem::path& folder, const World& world, const std::string& name, SavedFiles& saved,
                 Storage& storage);

struct LoadedProject {
    std::unique_ptr<World> world;
    std::string name;
    SavedFiles saved;
    std::vector<std::string> warnings; // what was damaged or missing, for the user
    std::set<Uuid> unlistedGroups;     // that were found in the folder although project.vxproj does not list them
    int format = kProjectFormatVersion; // an older one: saving keeps the old files in backupFolder(format)
    int scriptApi = kScriptApiVersion;  // for which its scripts were written
};

std::string backupFolder(int format); // within the project's folder

// Throws std::runtime_error if the project cannot be opened at all. Smaller damage becomes a warning. `mostMixed`:
// how many stored chunks all volumes together may have.
LoadedProject loadProject(const std::filesystem::path& folder, std::size_t mostMixed = kMostMixedChunks);

// For saving another version of the project into this folder, for example an automatic copy: what has to be known about
// the files that are there.
SavedFiles savedFilesIn(const std::filesystem::path& folder);
// `copy` was loaded from an automatic copy of the project in `folder`, and from now on it is saved there. A group that is
// there without being listed is unknown to the user, who has not deleted it: it stays, with a warning.
void continueCopyIn(const std::filesystem::path& folder, LoadedProject& copy);

bool isProjectFolder(const std::filesystem::path& folder);

} // namespace vx::io

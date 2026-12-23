// MagicaVoxel's z points up, ours is y: (x, y, z) becomes (x, z, -y). Its objects can be rotated and ours
// cannot, so every rotation of a model that occurs becomes a definition of its own.
#include "io/vox_import.h"

#include "core/volume_codec.h"
#include "core/voxel_ops.h"
#include "io/files.h"

#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

// The library stops the program when something is wrong with a file. Here that is an error like any other.
#define ogt_assert(condition, message)                                                                              \
    do {                                                                                                            \
        if (!(condition)) throw std::runtime_error(message);                                                        \
    } while (false)
#define ogt_assert_warn(condition, message) static_cast<void>(condition)
#define OGT_VOX_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include <ogt_vox.h>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace vx::io {
namespace {

// ---- before the library sees the file ------------------------------------------------------------
// ogt_vox trusts sizes and references, and a damaged file could make it write out of bounds or never
// return. So it only gets the chunks that matter here, and only after they have been checked.

constexpr uint32_t kMaxNodes = 100'000, kMaxDepth = 256, kMaxLayers = 1024;

[[noreturn]] void damaged(std::string_view what) {
    throw std::runtime_error(std::format("the file is damaged: {}", what));
}

class Reader { // never beyond the end
public:
    explicit Reader(std::span<const std::byte> bytes) : bytes_(bytes) {}
    std::size_t left() const { return bytes_.size(); }
    std::span<const std::byte> take(std::size_t count) {
        if (count > left()) damaged("it ends too early");
        const std::span<const std::byte> result = bytes_.first(count);
        bytes_ = bytes_.subspan(count);
        return result;
    }
    uint32_t number() {
        uint32_t value = 0;
        std::memcpy(&value, take(sizeof(value)).data(), sizeof(value));
        return value;
    }
    std::string_view text() {
        const std::span<const std::byte> bytes = take(number());
        return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    }

private:
    std::span<const std::byte> bytes_;
};

void checkRotation(std::string_view text) { // the columns of the first two rows, and three signs
    const int bits = std::atoi(std::string(text).c_str());
    const int first = bits & 3, second = (bits >> 2) & 3;
    if (first == 3 || second == 3 || first == second) damaged("an impossible rotation");
}

void checkDictionary(Reader& chunk) {
    const uint32_t count = chunk.number();
    std::size_t length = 0;
    if (count > 256) damaged("too many properties");
    for (uint32_t i = 0; i < count; ++i) {
        const std::string_view key = chunk.text(), value = chunk.text();
        if (key.find('\0') != key.npos || value.find('\0') != value.npos) damaged("a broken text");
        if (key == "_r" || key == "_frm_r") checkRotation(value);
        length += key.size() + value.size() + 2;
    }
    if (length > 4000) damaged("the properties are too long");
}

class Checker {
public:
    // Returns the same file with only the chunks that the import uses.
    std::vector<uint8_t> run(std::span<const std::byte> file) {
        Reader reader(file);
        if (reader.left() < 8 || reader.number() != id("VOX ")) throw std::runtime_error("this is not a MagicaVoxel file");
        const uint32_t version = reader.number();
        if (version != 150 && version != 200) throw std::runtime_error(std::format("version {} of the .vox format is not supported", version));
        append(file.first(8));

        while (reader.left() >= 12) {
            const uint32_t chunk = reader.number(), size = reader.number();
            reader.number(); // the size of the children: they simply follow
            const std::span<const std::byte> content = reader.take(size);
            if (!check(chunk, Reader(content))) continue;
            for (const uint32_t number : {chunk, size, 0u}) append(std::as_bytes(std::span(&number, 1)));
            append(content);
        }
        if (!nodes_.empty()) checkTree();
        return std::move(checked_);
    }

private:
    static uint32_t id(const char (&name)[5]) {
        uint32_t value = 0;
        std::memcpy(&value, name, 4);
        return value;
    }
    void append(std::span<const std::byte> bytes) {
        const auto* first = reinterpret_cast<const uint8_t*>(bytes.data());
        checked_.insert(checked_.end(), first, first + bytes.size());
    }

    bool check(uint32_t chunk, Reader content) {
        if (chunk == id("SIZE")) {
            if (content.left() != 12) damaged("a model size");
            for (int i = 0; i < 3; ++i)
                if (const uint32_t size = content.number(); size == 0 || size > 256) damaged("a model size");
            sizeIsKnown_ = true;
        } else if (chunk == id("XYZI")) {
            const uint32_t count = content.number();
            if (!sizeIsKnown_ || count > content.left() / 4) damaged("the voxels of a model");
            ++models_;
        } else if (chunk == id("RGBA")) {
            if (content.left() != 1024) damaged("the palette");
        } else if (chunk == id("IMAP")) {
            if (content.left() != 256) damaged("the order of the palette");
        } else if (chunk == id("MATL")) {
            content.number();
            checkDictionary(content);
        } else if (chunk == id("LAYR")) {
            if (content.number() >= kMaxLayers) damaged("a layer");
            checkDictionary(content);
        } else if (chunk == id("nTRN")) {
            Node& node = newNode(content);
            node.children = {content.number()};
            content.take(8);
            const uint32_t frames = content.number();
            if (frames == 0 || frames > content.left() / 4) damaged("the position of an object");
            for (uint32_t i = 0; i < frames; ++i) checkDictionary(content);
        } else if (chunk == id("nGRP")) {
            Node& node = newNode(content);
            const uint32_t count = content.number();
            if (count > content.left() / 4) damaged("a group");
            for (uint32_t i = 0; i < count; ++i) node.children.push_back(content.number());
        } else if (chunk == id("nSHP")) {
            newNode(content);
            const uint32_t count = content.number();
            if (count == 0 || count > content.left() / 8) damaged("an object");
            for (uint32_t i = 0; i < count; ++i) {
                if (content.number() >= models_) damaged("an object without a model");
                checkDictionary(content);
            }
        } else return false;
        return true;
    }

    struct Node {
        std::vector<uint32_t> children;
        uint32_t parent = ~0u;
    };
    Node& newNode(Reader& content) {
        const uint32_t index = content.number();
        if (index >= kMaxNodes || nodes_.contains(index)) damaged("the list of objects");
        checkDictionary(content);
        return nodes_[index];
    }
    // The library follows the references with a recursive function: they must form a tree that is not too deep.
    void checkTree() {
        for (auto& [index, node] : nodes_)
            for (const uint32_t child : node.children) {
                const auto found = nodes_.find(child);
                if (child == 0 || found == nodes_.end() || found->second.parent != ~0u) damaged("the tree of objects");
                found->second.parent = index;
            }
        if (!nodes_.contains(0)) damaged("the tree of objects");
        for (const auto& [index, node] : nodes_) {
            uint32_t depth = 0;
            for (uint32_t parent = node.parent; parent != ~0u; parent = nodes_.at(parent).parent)
                if (++depth > kMaxDepth) damaged("the tree of objects");
        }
    }

    std::vector<uint8_t> checked_;
    bool sizeIsKnown_ = false;
    uint32_t models_ = 0;
    std::unordered_map<uint32_t, Node> nodes_;
};

// ---- the library's memory ------------------------------------------------------------------------
// It leaks when a check in the middle of the work throws, and a tiny file can ask for a lot.

std::unordered_map<void*, std::size_t> g_blocks;
std::size_t g_allocated = 0;
constexpr std::size_t kMostMemory = kMostMixedChunks * kChunkCells; // one byte per cell

void* allocate(std::size_t size) {
    if (g_allocated + size > kMostMemory) throw std::runtime_error("the scene is too large");
    void* block = std::malloc(size);
    if (!block) throw std::bad_alloc();
    g_blocks.emplace(block, size);
    g_allocated += size;
    return block;
}
void release(void* block) {
    const auto found = g_blocks.find(block);
    if (found == g_blocks.end()) return;
    g_allocated -= found->second;
    g_blocks.erase(found);
    std::free(block);
}

class VoxScene {
public:
    explicit VoxScene(const std::vector<uint8_t>& bytes) {
        ogt_vox_set_memory_allocator(allocate, release);
        try {
            scene_ = ogt_vox_read_scene_with_flags(bytes.data(), static_cast<uint32_t>(bytes.size()), k_read_scene_flags_groups);
        } catch (...) {
            freeAll();
            throw;
        }
    }
    ~VoxScene() { freeAll(); }
    VoxScene(const VoxScene&) = delete;
    VoxScene& operator=(const VoxScene&) = delete;
    const ogt_vox_scene* operator->() const { return scene_; }
    const ogt_vox_scene* get() const { return scene_; }

private:
    static void freeAll() {
        while (!g_blocks.empty()) release(g_blocks.begin()->first);
    }
    const ogt_vox_scene* scene_ = nullptr;
};

// ---- conversion ------------------------------------------------------------------------------------

using Rotation = glm::mat<3, 3, int>; // columns: where the axes of the file end up in our space

glm::ivec3 yUp(glm::ivec3 v) {
    return {v.x, v.z, -v.y};
}

struct Placement {
    Rotation rotation;
    glm::ivec3 position;
};
Placement placementOf(const ogt_vox_transform& t) {
    const auto whole = [](float x, float y, float z) { return glm::ivec3(glm::round(glm::clamp(glm::vec3(x, y, z), -1e6f, 1e6f))); };
    return {Rotation(yUp(whole(t.m00, t.m01, t.m02)), yUp(whole(t.m10, t.m11, t.m12)), yUp(whole(t.m20, t.m21, t.m22))),
            yUp(whole(t.m30, t.m31, t.m32))};
}

// The voxels around the point that the file rotates and positions, turned.
VoxelVolume rotated(const ogt_vox_model& source, const Rotation& rotation) {
    const glm::ivec3 size(source.size_x, source.size_y, source.size_z);
    const glm::ivec3 center = size / 2;
    // A cell reaches from its corner to the next one; in our space, the lower of the two is the corner.
    const glm::ivec3 first = glm::min(rotation * (-center), rotation * (1 - center));
    VoxelVolume volume;
    std::size_t i = 0;
    for (int z = 0; z < size.z; ++z)
        for (int y = 0; y < size.y; ++y)
            for (int x = 0; x < size.x; ++x, ++i) {
                if (source.voxel_data[i] == 0) continue;
                const glm::ivec3 cell = first + rotation * glm::ivec3(x, y, z);
                writableCells(volume.chunks[chunkOf(cell)])[indexInChunk(cell)] = source.voxel_data[i];
            }
    rebuildDerived(volume);
    return volume;
}

float linear(uint8_t srgb) {
    const float x = float(srgb) / 255.0f;
    return x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
}

MaterialAsset materialOf(const ogt_vox_rgba& color, const ogt_vox_matl& m) {
    const auto valueOf = [&](uint32_t flag, float value, float otherwise) {
        return (m.content_flags & flag) && std::isfinite(value) ? glm::clamp(value, 0.0f, 1.0f) : otherwise;
    };
    MaterialAsset material;
    material.albedo = {linear(color.r), linear(color.g), linear(color.b)};
    switch (m.type) {
    case ogt_matl_type_metal:
        material.metallic = valueOf(k_ogt_vox_matl_have_metal, m.metal, 1.0f);
        material.roughness = valueOf(k_ogt_vox_matl_have_rough, m.rough, 0.2f);
        break;
    case ogt_matl_type_glass:
        material.transmission = valueOf(k_ogt_vox_matl_have_trans, m.trans, valueOf(k_ogt_vox_matl_have_alpha, m.alpha, 0.5f));
        material.roughness = valueOf(k_ogt_vox_matl_have_rough, m.rough, 0.05f);
        material.tintDistance = 8.0f;
        break;
    case ogt_matl_type_emit: // the flux is a power, 0 to 4 in the program
        material.emission = valueOf(k_ogt_vox_matl_have_emit, m.emit, 1.0f) *
                            std::exp2((m.content_flags & k_ogt_vox_matl_have_flux) && std::isfinite(m.flux) ? glm::clamp(m.flux, 0.0f, 6.0f) : 0.0f);
        break;
    default: break;
    }
    return material;
}

bool isHidden(const ogt_vox_scene& scene, const ogt_vox_instance& instance) {
    const auto layerIsHidden = [&](uint32_t layer) { return layer < scene.num_layers && scene.layers[layer].hidden; };
    if (instance.hidden || layerIsHidden(instance.layer_index)) return true;
    for (uint32_t g = instance.group_index; g < scene.num_groups; g = scene.groups[g].parent_group_index)
        if (scene.groups[g].hidden || layerIsHidden(scene.groups[g].layer_index)) return true;
    return false;
}

} // namespace

VoxImport importVox(std::span<const std::byte> bytes, const std::string& name, const World& world, std::size_t mostMixed) {
    const std::vector<uint8_t> checked = Checker().run(bytes);
    const VoxScene scene(checked);
    if (!scene.get() || scene->num_instances == 0) throw std::runtime_error("the file contains no voxels");

    VoxImport result;
    std::vector<Command> definitions;
    std::vector<MaterialNumber> numbers(256); // of the colours in the file; 0 = not used so far
    MaterialNumber last = 0;
    struct Imported {
        Uuid id;
        glm::ivec3 origin{0}; // where the group stands in the space of the file's model
        CellBox box;          // relative to that
    };
    std::map<std::pair<uint32_t, std::array<int, 9>>, Imported> models;
    std::vector<EntityRecord> objects;
    std::optional<CellBox> everything;
    std::size_t mixed = world.mixedChunks(); // every rotation of a model is one more, so a small file can become very much

    for (uint32_t i = 0; i < scene->num_instances; ++i) {
        const ogt_vox_instance& instance = scene->instances[i];
        const Placement at = placementOf(ogt_vox_sample_instance_transform_global(&instance, 0, scene.get()));
        std::array<int, 9> rotation{};
        for (int c = 0; c < 9; ++c) rotation[std::size_t(c)] = at.rotation[c / 3][c % 3];
        const auto [entry, isNew] = models.try_emplace({instance.model_index, rotation});
        Imported& imported = entry->second;
        if (isNew) {
            VoxelVolume volume = rotated(*scene->models[instance.model_index], at.rotation);
            for (const auto& [color, cells] : volume.usage) {
                if (numbers[color] != kAir) continue;
                last = world.nextMaterialNumber(uint32_t(last) + 1);
                if (last == kAir) throw std::runtime_error("the project cannot hold more materials");
                numbers[color] = last;
                result.commands.push_back(CreateMaterial{generateUuid(), std::format("{} {}", name, color), last,
                                                         materialOf(scene->palette.color[color], scene->materials.matl[color])});
            }
            const CellBox box = solidBounds(volume).value_or(CellBox{});
            imported = {generateUuid(), bottomCentre(box), box.movedBy(-bottomCentre(box))};
            std::vector<VoxelRun> runs = allRuns(volume);
            for (VoxelRun& run : runs) run = runAt(run.cell() - imported.origin, numbers[run.material], run.length);
            VoxelVolume moved;
            applyRuns(moved, runs);
            if (mixed += countMixed(moved); mixed > mostMixed) throw std::runtime_error("the scene needs too much memory");
            definitions.push_back(CreateDefinition{imported.id, models.size() == 1 ? name : std::format("{} {}", name, models.size()), encodeVolume(moved), {}});
        }
        const glm::ivec3 position = at.position + imported.origin;
        const CellBox box = imported.box.movedBy(position);
        everything = everything ? together(*everything, box) : box;
        EntityRecord& object = objects.emplace_back(EntityRecord{generateUuid(),
            {Name{instance.name && *instance.name ? instance.name : std::format("Object {}", i + 1)},
             Transform{glm::vec3(position), {1.0f, 0.0f, 0.0f, 0.0f}}, GroupRef{imported.id}}});
        if (isHidden(*scene.get(), instance)) object.components.push_back(Disabled{});
    }
    for (Command& definition : definitions) result.commands.push_back(std::move(definition));
    result.objects = objects.size();

    // The lowest voxel stands on y = 0, wherever the scene was in the file.
    const glm::ivec3 origin = bottomCentre(*everything);
    const Transform place{{float(origin.x), 0.0f, float(origin.z)}, {1.0f, 0.0f, 0.0f, 0.0f}};
    if (objects.size() == 1) { // no need for a group around a group
        std::vector<AnyComponent>& only = objects.front().components;
        only[0] = Name{name};
        only[1] = place;
        result.root = objects.front().id;
        result.commands.push_back(CreateEntity{result.root, std::move(only)});
        return result;
    }
    for (EntityRecord& object : objects) std::get<Transform>(object.components[1]).position -= glm::vec3(origin);
    const Uuid definition = generateUuid();
    result.root = generateUuid();
    result.commands.push_back(CreateDefinition{definition, name, encodeVolume({}), std::move(objects)});
    result.commands.push_back(CreateEntity{result.root, {Name{name}, place, GroupRef{definition}}});
    return result;
}

VoxImport importVox(const std::filesystem::path& file, const World& world) {
    const std::vector<std::byte> bytes = readFile(file);
    try {
        return importVox(bytes, file.stem().string(), world);
    } catch (const std::exception& error) {
        throw std::runtime_error(std::format("{} could not be imported: {}", file.filename().string(), error.what()));
    }
}

} // namespace vx::io

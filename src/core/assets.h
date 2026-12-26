// Assets live outside the entities that use them (design 5.2, ADR-0019). This header is free of EnTT
// on purpose: the renderer may include it.
#pragma once

#include "core/gpu_shared.h"
#include "core/uuid.h"
#include "core/voxel_volume.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

namespace vx {

template <class T> struct AssetHandle {
    uint32_t index = ~0u;
    uint32_t generation = 0;

    bool operator==(const AssetHandle&) const = default;
    bool isValid() const { return index != ~0u; } // may still be stale: get() decides
};

// ---- materials (design v2 4.2, ADR-0026, ADR-0035) ----------------------------------------------
// Shared by the whole project. A voxel names its material by number (AssetInfo::number).
// Its images are always one per side of the voxel (design v3 6.2, ADR-0043). The layout says which of them count, so
// changing it back and forth loses nothing.
enum class TextureLayout : uint32_t { AllSides, TopSidesBottom, SixSides };
inline constexpr const char* kTextureLayoutNames[] = {"Same on all sides", "Top, sides and bottom", "Six sides"}; // also used in the file
enum class TextureFilter : uint32_t { Pixelated, Smooth };
inline constexpr const char* kTextureFilterNames[] = {"Pixelated", "Smooth"};
enum class Side : uint32_t { East, West, Top, Bottom, South, North }; // +X, -X, +Y, -Y, +Z, -Z
inline constexpr std::size_t kSides = 6;

using SideImages = std::array<Uuid, kSides>; // by Side; null = none
enum class ImageKind : uint32_t { Colour, Bumps, Roughness, Glow }; // what an image says about the surface (design v4 11.1)
inline constexpr std::size_t kImageKinds = 4;

struct MaterialAsset {
    glm::vec3 albedo{0.8f};     // surface colour; also the tint of transparent materials, and of images
    float roughness = 0.8f;
    float metallic = 0.0f;      // 0 = dielectric (plastic, wood, stone, glass)
    float emission = 0.0f;
    float transmission = 0.0f;  // 0 = opaque, 1 = clear
    float tintDistance = 1.0f;  // distance in voxels at which light takes the full tint
    float bending = 1.0f;       // of light that passes through: 1 = none, water 1.33, glass 1.5
    float frosting = 0.0f;      // of transparent materials: 0 = clear
    bool castsCaustics = true;
    bool lightsSurroundings = true; // if it has emission. Off in projects from before version 5
    TextureLayout layout = TextureLayout::AllSides;
    SideImages images{};        // colours
    float imageSize = 16.0f;    // how many voxels one repetition covers
    TextureFilter filter = TextureFilter::Pixelated;
    SideImages bumps{};         // normal maps: green is up, or down if they are flipped
    bool flipBumps = false;
    SideImages roughnessImages{}; // `roughness` times these
    SideImages glowImages{};    // `emission` times these, instead of the colour. If only some sides have one, the others are dark
    bool operator==(const MaterialAsset&) const = default;
};
// Which of its images a side shows.
constexpr Side imageSide(TextureLayout layout, Side side) {
    if (layout == TextureLayout::SixSides || (layout == TextureLayout::TopSidesBottom && (side == Side::Top || side == Side::Bottom))) return side;
    return layout == TextureLayout::AllSides ? Side::Top : Side::South;
}
inline const SideImages& imagesOf(const MaterialAsset& material, ImageKind kind) {
    return kind == ImageKind::Colour ? material.images : kind == ImageKind::Bumps ? material.bumps : kind == ImageKind::Roughness ? material.roughnessImages : material.glowImages;
}
inline SideImages& imagesOf(MaterialAsset& material, ImageKind kind) { return const_cast<SideImages&>(imagesOf(std::as_const(material), kind)); }
inline Uuid imageOn(const MaterialAsset& material, Side side, ImageKind kind = ImageKind::Colour) { return imagesOf(material, kind)[std::size_t(imageSide(material.layout, side))]; }
inline bool usesImage(const MaterialAsset& material, Uuid image) { // even if its layout does not show it
    for (std::size_t kind = 0; kind < kImageKinds; ++kind)
        for (const Uuid id : imagesOf(material, ImageKind(kind)))
            if (id == image) return true;
    return false;
}

// ---- images (design v3 6) -----------------------------------------------------------------------
// The file as it was imported, a PNG or JPEG. Whoever shows it decodes it.
struct ImageAsset {
    std::shared_ptr<const std::vector<std::byte>> file; // null = missing. Never changes, so copies share it
    glm::uvec2 size{0};
};
struct ImageRgba8 { // decoded
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> pixels; // 4 bytes per pixel, rows top to bottom
    std::vector<uint16_t> bright = {}; // instead of them, of an HDR image: 4 half floats per pixel
};
inline constexpr std::size_t kMaxImages = gpu::kImages; // different ones, per project
inline constexpr uint32_t kMaxImageSize = 4096; // width and height. One that is twice as wide as high may be twice as wide: it can be the sky

inline constexpr Uuid kDefaultMaterial{0xdefa017000004000ull, 0x8000000000000001ull}; // its number is kDefaultNumber
inline constexpr std::size_t kMaxMaterials = 4096; // per project; numbers may be higher after many deletions

// ---- registry -----------------------------------------------------------------------------------
struct AssetInfo {
    Uuid id;
    std::string name;
    MaterialNumber number = 0; // materials only: what their voxels contain
    bool missing = false;  // its file could not be read: known by name only, never drawn or changed
};

// Slots are generational, so a stale handle yields nullptr, never a dangling pointer. Pointers
// returned by get()/info() are for immediate use; do not store them.
template <class T> class AssetTable {
public:
    AssetTable() = default;
    AssetTable(const AssetTable&) = delete;
    AssetTable& operator=(const AssetTable&) = delete;

    // The lowest free slot is used, so indices stay below the largest number of assets there ever were.
    AssetHandle<T> create(T value, AssetInfo info) {
        if (info.id.isNull() || byId_.contains(info.id)) throw std::invalid_argument("bad asset id: " + toString(info.id));
        uint32_t index = 0;
        while (index < slots_.size() && slots_[index].asset) ++index;
        if (index == slots_.size()) slots_.emplace_back();
        Slot& slot = slots_[index];
        slot.asset = std::make_unique<Asset>(Asset{std::move(value), std::move(info)});
        const AssetHandle<T> handle{index, slot.generation};
        byId_.emplace(slot.asset->info.id, handle);
        return handle;
    }
    void destroy(AssetHandle<T> handle) {
        const Asset* asset = resolve(handle);
        if (!asset) return;
        byId_.erase(asset->info.id);
        slots_[handle.index].asset.reset();
        ++slots_[handle.index].generation; // invalidates every outstanding handle to this slot
    }

    AssetHandle<T> find(Uuid id) const { // invalid handle if absent
        const auto it = byId_.find(id);
        return it == byId_.end() ? AssetHandle<T>{} : it->second;
    }
    const T* get(AssetHandle<T> handle) const {
        const Asset* asset = resolve(handle);
        return asset ? &asset->value : nullptr;
    }
    T* get(AssetHandle<T> handle) { return const_cast<T*>(std::as_const(*this).get(handle)); }
    const AssetInfo* info(AssetHandle<T> handle) const {
        const Asset* asset = resolve(handle);
        return asset ? &asset->info : nullptr;
    }
    AssetInfo* info(AssetHandle<T> handle) { return const_cast<AssetInfo*>(std::as_const(*this).info(handle)); }

    const T* get(Uuid id) const { return get(find(id)); }
    const AssetInfo* info(Uuid id) const { return info(find(id)); }
    std::size_t count() const { return byId_.size(); }

    // f(AssetHandle<T>, const AssetInfo&, const T&), in slot order.
    template <class F> void forEach(F&& f) const {
        for (uint32_t i = 0; i < slots_.size(); ++i) {
            if (const Asset* asset = slots_[i].asset.get()) f(AssetHandle<T>{i, slots_[i].generation}, asset->info, asset->value);
        }
    }

private:
    struct Asset {
        T value;
        AssetInfo info;
    };
    struct Slot {
        std::unique_ptr<Asset> asset; // null = free
        uint32_t generation = 0;
    };
    const Asset* resolve(AssetHandle<T> handle) const {
        if (handle.index >= slots_.size()) return nullptr;
        const Slot& slot = slots_[handle.index];
        return slot.generation == handle.generation ? slot.asset.get() : nullptr;
    }

    std::vector<Slot> slots_;
    std::unordered_map<Uuid, AssetHandle<T>> byId_;
};

} // namespace vx

// Where waves meet the shore (design v3 8.4): the water reaches a new column of ground, or rises against a wall.
#pragma once

#include "core/water.h"
#include "play/play_world.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace vx::play {

struct ShoreContact {
    Entity water = entt::null;
    glm::vec3 position{0.0f}; // on the surface, in the middle of the column
    float strength = 0.0f;    // how fast the water rises there, in voxels per second
};
inline constexpr std::size_t kMostContacts = 256; // per frame and water; an even sample if there are more

class Shore {
public:
    explicit Shore(const PlayWorld& play); // only groups that stay where they are now belong to the shore

    // Phase 6, after PlayWorld::updateDerived(): what has happened since the last time.
    std::vector<ShoreContact> update(const PlayWorld& play);

private:
    struct Group { // it stood still so far
        Entity entity;
        glm::mat4 pose;
    };
    struct Seen { // one of them, as the shore knows it
        std::size_t group;
        bool isPart = false;
        uint64_t revision = 0;
        CellBox box; // in the world
    };
    struct Column {
        int x;          // of the area
        uint64_t edges; // cells that touch the shore when water comes there. Bit 0 is at Coast::lowest
        int top;        // of the water in the last frame, in the world
    };
    struct Coast { // of one water
        Entity water;
        glm::ivec2 first{0}, size{0}; // its area
        int lowest = 0;               // of the 64 layers of cells that count: around the surface
        std::vector<uint64_t> solid;  // of each column, with those right beside the area
        std::vector<std::vector<Column>> rows; // along x; only those with edges
        std::vector<Seen> groups;
        std::vector<std::shared_ptr<const Chunk>> loose; // that were looked at
        ChunkCoord firstChunk;
        glm::ivec3 chunks{0};
        uint64_t looseRevision = 0;
        bool looseHidden = false;
        uint64_t reached = 0; // the layers where the surface can be: only edges there matter
        // The water in the last frame:
        Water shape;
        float level = 0.0f;
        WavePhases phases{};

        CellBox box() const { return {{first.x - 1, lowest, first.y - 1}, {first.x + size.x + 1, lowest + 64, first.y + size.y + 1}}; }
        uint64_t& at(int x, int z) { return solid[std::size_t(x - first.x + 1) + std::size_t(size.x + 2) * std::size_t(z - first.y + 1)]; }
    };

    void build(const WaterSurface& surface, Coast& coast);
    void lookAgain(const PlayWorld& play, Coast& coast, uint64_t reached);
    void findSolid(const PlayWorld& play, Coast& coast, const CellBox& area) const;
    static void findEdges(Coast& coast, const CellBox& area);
    bool isPartNow(const PlayWorld& play, const Group& group) const;

    std::vector<Group> groups_;
    std::vector<Coast> coasts_;
};

} // namespace vx::play

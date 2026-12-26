// The water: its heights, what a character and scripts notice of it, and where it meets the shore (design v3 8).
#include "play_stage.h"

#include "core/water.h"

#include <algorithm>
#include <cmath>
#include <random>

using namespace vxtest;

namespace {

Water calm(uint32_t width, uint32_t length, uint32_t depth) {
    return {.width = width, .length = length, .depth = depth, .material = {}, .waves = {}};
}
void checkRejected(World& world, const Command& command) {
    const WorldState before = capture(world);
    CHECK(!world.apply(command).ok && capture(world) == before);
}
#define CHECK_NEAR(a, b, tolerance) CHECK_MSG(std::abs((a) - (b)) <= tolerance, "{} instead of {}", a, b)
const WaterSurface& surfaceOf(const World& world, Uuid water) {
    const WaterSurface* surface = world.registry().try_get<WaterSurface>(world.find(water));
    CHECK(surface != nullptr);
    return *surface;
}

} // namespace

VX_TEST("water.stands_still_at_its_level") {
    World world;
    const Uuid sea = addEntity(world, "Sea", {Transform{{10, 5, -20}, {1, 0, 0, 0}}, calm(20, 7, 3)});
    updateDerived(world);
    const WaterSurface& surface = surfaceOf(world, sea);
    CHECK(surface.corner == glm::ivec3(0, 2, -23) && surface.size == glm::ivec2(20, 7) && surface.highest == 3);
    CHECK(surface.has({0, -23}) && surface.has({19, -17}) && !surface.has({20, -17}) && !surface.has({0, -24}));
    CHECK(waterHeightAt(world, {0.0f, -23.0f}) == 5.0f && waterHeightAt(world, {19.99f, -16.01f}) == 5.0f);
    CHECK(!waterHeightAt(world, {20.0f, -20.0f}) && !waterHeightAt(world, {-0.01f, -20.0f}));
    CHECK(isInWater(world, {5, 4.9f, -20}) && isInWater(world, {5, 2.0f, -20}) && !isInWater(world, {5, 5.0f, -20}) && !isInWater(world, {5, 1.9f, -20}));

    // Nothing is calculated again as long as nothing changes.
    const uint64_t revision = surface.revision;
    updateDerived(world);
    CHECK(surfaceOf(world, sea).revision == revision);
    mustApply(world, SetComponent{sea, Transform{{10, 8, -20}, {1, 0, 0, 0}}});
    updateDerived(world);
    CHECK(surfaceOf(world, sea).revision > revision && waterHeightAt(world, {3, -20}) == 8.0f);

    // The highest one counts where two overlap; hidden water is not there.
    const Uuid pool = addEntity(world, "Pool", {Transform{{3, 30, -20}, {1, 0, 0, 0}}, calm(4, 4, 2)});
    updateDerived(world);
    CHECK(waterHeightAt(world, {3, -20}) == 30.0f && waterHeightAt(world, {8, -20}) == 8.0f && !isInWater(world, {3, 20, -20}) && isInWater(world, {3, 7, -20}));
    mustApply(world, SetComponent{pool, Disabled{}});
    updateDerived(world);
    CHECK(waterHeightAt(world, {3, -20}) == 8.0f);
    mustApply(world, RemoveComponent{sea, componentIndex<Water>()});
    updateDerived(world);
    CHECK(!waterHeightAt(world, {3, -20}));
}

VX_TEST("water.belongs_to_the_scene") {
    World world;
    const Uuid definition = addDefinition(world, solidBox({2, 2, 2}), "Box");
    const Uuid group = addGroup(world, definition);
    checkRejected(world, SetComponent{group, Water{}});
    checkRejected(world, SetComponent{definition, Water{}, definition});
    checkRejected(world, CreateEntity{generateUuid(), {Name{"Sea"}, Transform{}, Water{}}, definition});
    Water water;
    water.width = 4000;
    checkRejected(world, CreateEntity{generateUuid(), {Name{"Sea"}, Transform{}, water}});
    water = {};
    water.waves[2].length = 0.0f;
    checkRejected(world, CreateEntity{generateUuid(), {Name{"Sea"}, Transform{}, water}});
}

// The heights are calculated row by row; they have to be what the formula says at each place.
VX_TEST("water.heights_follow_the_waves") {
    std::mt19937 rng(5);
    const auto random = [&](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); };
    for (int round = 0; round < 12; ++round) {
        World world;
        Water water = calm(uint32_t(random(1, 90)), uint32_t(random(1, 90)), uint32_t(random(1, 30)));
        for (Wave& wave : water.waves) wave = {random(-4, 12) > 0 ? random(0, 12) : 0.0f, random(4, 200), random(0, 40), random(-6, 6)};
        const glm::vec3 place(random(-2000, 2000), random(-50, 50), random(-2000, 2000));
        const Uuid sea = addEntity(world, "Sea", {Transform{place, {1, 0, 0, 0}}, water});
        updateDerived(world);
        for (int i = 0; i < round; ++i) moveWaves(world, 0.31f);
        updateDerived(world);
        const WaterSurface& surface = surfaceOf(world, sea);
        const WavePhases phases = round > 0 ? world.registry().get<WaterMotion>(world.find(sea)).phases : WavePhases{};
        int lowest = surface.heights[0], highest = 0, wrong = 0;
        for (int z = 0; z < surface.size.y; ++z)
            for (int x = 0; x < surface.size.x; ++x) {
                const int height = surface.heights[std::size_t(x + surface.size.x * z)];
                lowest = std::min(lowest, height);
                highest = std::max(highest, height);
                const float expected = place.y + waveHeight(water, phases, {float(surface.corner.x + x) + 0.5f, float(surface.corner.z + z) + 0.5f}) + 0.5f - float(surface.corner.y);
                const float difference = float(height) - std::max(0.0f, std::floor(expected));
                wrong += difference != 0.0f && std::abs(expected - std::round(expected)) > 2e-3f;
                const uint32_t block = surface.blocks[std::size_t(x / 8 + (surface.size.x + 7) / 8 * (z / 8))];
                CHECK(int(block & 0xFFFFu) <= height && int(block >> 16) >= height);
                std::size_t begin = 0; // the same for the larger blocks
                glm::ivec2 blocks = (surface.size + 7) / 8;
                for (int level = 1; level < kWaterLevels; ++level) {
                    begin += std::size_t(blocks.x * blocks.y);
                    blocks = (blocks + 3) / 4;
                    const int edge = 8 << (2 * level);
                    const uint32_t larger = surface.blocks[begin + std::size_t(x / edge + blocks.x * (z / edge))];
                    CHECK((larger & 0xFFFFu) <= (block & 0xFFFFu) && larger >> 16 >= block >> 16);
                }
            }
        CHECK_MSG(lowest == surface.lowest && highest == surface.highest && wrong == 0, "{} wrong", wrong);
    }
}

VX_TEST("water.waves_go_where_they_should") {
    World world;
    Water water = calm(64, 64, 8);
    water.waves[0] = {4.0f, 32.0f, 10.0f, glm::radians(90.0f)}; // towards +x
    const Uuid sea = addEntity(world, "Sea", {Transform{}, water});
    updateDerived(world);
    const auto crest = [&] { // the middle of the highest columns between two troughs
        float best = -100.0f, place = 0.0f;
        for (float x = -8.0f; x < 24.0f; x += 0.01f) {
            const WaterMotion* motion = world.registry().try_get<WaterMotion>(world.find(sea));
            if (const float h = waveHeight(water, motion ? motion->phases : WavePhases{}, {x, 3.0f}); h > best) best = h, place = x;
        }
        CHECK_NEAR(best, 2.0f, 0.001f); // the height is from the lowest to the highest point
        return place;
    };
    CHECK_NEAR(crest(), 8.0f, 0.02f);
    for (int i = 0; i < 60; ++i) moveWaves(world, 1.0f / 60.0f);
    CHECK_NEAR(crest(), 18.0f, 0.02f);
    // Another speed goes on from there.
    water.waves[0].speed = 1000.0f;
    mustApply(world, SetComponent{sea, water});
    moveWaves(world, 0.0f);
    CHECK_NEAR(crest(), 18.0f, 0.02f);
    stopWaves(world);
    CHECK_NEAR(crest(), 8.0f, 0.02f);
    // A quarter of a turn is a step by a quarter of the length: 0 is towards -z.
    const Water north{.width = 8, .length = 8, .depth = 8, .material = {}, .waves = {{{4.0f, 32.0f, 10.0f, 0.0f}, {}, {}, {}}}};
    CHECK_NEAR(waveHeight(north, {}, {5.0f, -8.0f}), 2.0f, 0.001f);
    CHECK_NEAR(waveHeight(north, {glm::radians(90.0)}, {5.0f, -16.0f}), 2.0f, 0.001f);
}

// ---- the shore ----------------------------------------------------------------------------------------------

namespace {

// Says of single cells what play::Shore calculates for whole columns.
struct SlowShore {
    const play::PlayWorld& play;
    std::map<Entity, glm::mat4> groups; // where they were at the start
    std::vector<int> tops; // of all columns, one frame ago
    bool isFirst = true;

    explicit SlowShore(const play::PlayWorld& world) : play(world) {
        for (const auto [entity, ref, transform] : play.registry().view<const GroupRef, const WorldTransform>().each())
            if (!play.registry().all_of<Character>(entity)) groups[entity] = transform.worldFromLocal;
    }
    bool isSolid(glm::ivec3 cell) const {
        const auto& registry = play.registry();
        if (!registry.all_of<Hidden>(play.find(kLooseVoxels)) && cellAt(play.world().looseVoxels(), cell) != kAir) return true;
        for (const auto& [entity, pose] : groups) {
            if (!registry.valid(entity) || registry.all_of<Hidden>(entity) || registry.get<WorldTransform>(entity).worldFromLocal != pose) continue;
            if (const Collision* collision = registry.try_get<Collision>(entity); collision && !collision->solid) continue;
            if (cellAt(*play.world().volume(registry.get<GroupRef>(entity).definition), cell - glm::ivec3(pose[3])) != kAir) return true;
        }
        return false;
    }
    std::vector<glm::ivec3> edges; // sorted by z, then x
    void findEdges(const WaterSurface& surface, int lowest, int highest) {
        edges.clear();
        const glm::ivec3 first(surface.corner.x - 1, lowest - 1, surface.corner.z - 1), size(surface.size.x + 2, highest - lowest + 1, surface.size.y + 2);
        std::vector<char> solid(std::size_t(size.x * size.y * size.z));
        const auto at = [&](glm::ivec3 c) -> char& { return solid[std::size_t(c.x + size.x * (c.y + size.y * c.z))]; };
        for (int z = 0; z < size.z; ++z)
            for (int y = 0; y < size.y; ++y)
                for (int x = 0; x < size.x; ++x) at({x, y, z}) = isSolid(first + glm::ivec3(x, y, z));
        for (int z = 1; z < size.z - 1; ++z)
            for (int x = 1; x < size.x - 1; ++x)
                for (int y = 1; y < size.y; ++y)
                    if (!at({x, y, z}) && (at({x, y - 1, z}) || at({x - 1, y, z}) || at({x + 1, y, z}) || at({x, y, z - 1}) || at({x, y, z + 1}))) edges.push_back(first + glm::ivec3(x, y, z));
    }
    std::vector<glm::vec3> update(Entity water, int lowest, int highest, bool hasChanged) {
        const WaterSurface& surface = play.registry().get<WaterSurface>(water);
        if (hasChanged || isFirst) findEdges(surface, lowest, highest);
        std::vector<glm::vec3> contacts;
        for (const glm::ivec3 edge : edges) {
            const int before = isFirst ? 0 : tops[std::size_t(edge.x - surface.corner.x + surface.size.x * (edge.z - surface.corner.z))], top = surface.top({edge.x, edge.z});
            const glm::vec3 contact(float(edge.x) + 0.5f, float(top), float(edge.z) + 0.5f);
            if (!isFirst && edge.y >= before && edge.y < top && (contacts.empty() || contacts.back() != contact)) contacts.push_back(contact);
        }
        tops.clear();
        for (const uint16_t height : surface.heights) tops.push_back(surface.corner.y + height);
        isFirst = false;
        return contacts;
    }
};

} // namespace

VX_TEST("water.contacts_where_waves_reach_the_shore") {
    std::mt19937 rng(11);
    const auto random = [&](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); };
    std::size_t total = 0;
    for (int round = 0; round < 6; ++round) {
        PlayStage stage;
        // A bumpy beach that rises along x, with a wall right beside the water, and a rock that is a group.
        std::vector<VoxelRun> beach;
        const int level = int(random(-40, 40));
        for (int z = -14; z < 14; ++z)
            for (int x = -20; x < 20; ++x)
                for (int y = level - 8; y < level - 5 + x / 3 + int(random(0, 3)); ++y) beach.push_back(runAt({x, y, z}, kDefaultNumber));
        for (int x = -20; x < 20; ++x)
            for (int y = level - 8; y < level + 8; ++y) beach.push_back(runAt({x, y, 14}, kDefaultNumber));
        setVoxels(stage.world, {}, beach);
        const Uuid rock = addDefinition(stage.world, solidBox({5, 12, 5}), "Rock"), boat = addDefinition(stage.world, solidBox({6, 4, 4}), "Boat");
        const Uuid rockId = addEntity(stage.world, "Rock", {Transform{{-15, level - 6, -9}, {1, 0, 0, 0}}, GroupRef{rock}});
        const Uuid boatId = addEntity(stage.world, "Boat", {Transform{{-8, level - 2, 3}, {1, 0, 0, 0}}, GroupRef{boat}});
        Water water = calm(40, 28, 10);
        water.waves[0] = {random(1, 7), random(15, 40), random(5, 30), random(-3, 3)};
        water.waves[1] = {random(0, 3), random(8, 20), random(5, 30), random(-3, 3)};
        const Uuid sea = addEntity(stage.world, "Sea", {Transform{{0, level, 0}, {1, 0, 0, 0}}, water});
        stage.start();
        play::PlayWorld& play = *stage.play;
        SlowShore slow(play);
        for (int frame = 0; frame < 90; ++frame) {
            // Everything that changes the shore.
            if (frame == 10) play.setLocalPose(play.find(boatId), Transform{{-8, level - 2, 4}, {1, 0, 0, 0}});
            if (frame == 20) play.setVoxels(play.find(kLooseVoxels), {{-20, level - 8, -3}, {4, level + 8, 2}}, kAir);
            if (frame == 30) play.setVoxels(play.find(kLooseVoxels), {{3, level - 8, -10}, {6, level + 3, -4}}, kDefaultNumber);
            if (frame == 40) play.setVoxels(play.find(rockId), {{0, 4, 0}, {3, 12, 5}}, kAir);
            if (frame == 60) mustApply(play.world(), SetComponent{rockId, Disabled{}});
            if (frame == 70) { // a storm, and the tide
                water.waves[0].height = 13.0f;
                mustApply(play.world(), SetComponent{sea, water});
                mustApply(play.world(), SetComponent{sea, Transform{{0, float(level) + 2.4f, 0}, {1, 0, 0, 0}}});
            }
            play.finishEdits();
            stage.step(1, 1.0f / 30.0f);
            std::vector<glm::vec3> expected = slow.update(play.find(sea), level - 32, level + 32, frame % 10 == 0), found;
            for (const play::ShoreContact& contact : stage.simulation->shore()) {
                found.push_back(contact.position);
                CHECK(contact.water == play.find(sea) && contact.strength > 0.0f && contact.strength < 400.0f);
            }
            CHECK_MSG(found == expected, "round {}, frame {}: {} contacts, expected {}", round, frame, found.size(), expected.size());
            total += found.size();
        }
    }
    CHECK_MSG(total > 500, "only {}", total);
}

VX_TEST("water.shore_reaches_scripts_as_an_even_sample") {
    PlayStage stage;
    std::vector<VoxelRun> wall;
    for (int y = -10; y < 10; ++y) wall.push_back(runAt({-400, y, 0}, kDefaultNumber, 800));
    setVoxels(stage.world, {}, wall);
    Water water = calm(800, 16, 8);
    const Uuid sea = addEntity(stage.world, "Sea", {Transform{}, water});
    stage.attach(sea, stage.addScript("sea.lua", R"(
        function on_shore(self, contacts)
            local first, last, sum = 1e9, -1e9, 0
            for _, contact in ipairs(contacts) do
                first, last, sum = math.min(first, contact.position.x), math.max(last, contact.position.x), sum + contact.strength
            end
            print(#contacts .. ":" .. first .. ":" .. last .. ":" .. string.format("%.1f", sum / #contacts))
        end
        function update(self)
            self.frame = (self.frame or 0) + 1
            if self.frame == 3 then self.object.position = vec3(0, 1, 0) end -- the tide
            if self.frame == 6 then self.object.position = vec3(0, 0, 0) end
        end)"));
    stage.start();
    stage.step(12);
    stage.checkNoErrors();
    // Both sides of the wall, 800 columns each, get one of three or so of the first row and one of the second.
    CHECK_MSG(stage.printed() == "256:-399.5:393.5:60.0", "{}", stage.printed());
}

VX_TEST("water.characters_sink") {
    PlayStage stage;
    std::vector<VoxelRun> floor;
    for (int z = -8; z < 8; ++z) floor.push_back(runAt({-8, -11, z}, kDefaultNumber, 16));
    setVoxels(stage.world, {}, floor);
    const Uuid walker = addDefinition(stage.world, solidBox({4, 10, 4}), "Walker");
    mustApply(stage.world, SetComponent{walker, Character{.width = 4.0f, .height = 10.0f}, walker});
    const Uuid group = addEntity(stage.world, "Walker", {Transform{{-2, 6, -2}, {1, 0, 0, 0}}, GroupRef{walker}});
    addEntity(stage.world, "Sea", {Transform{}, calm(40, 40, 10)});
    stage.run("watch", R"(
        function update(self)
            local character = scene.find("Walker").character
            if character.in_water ~= self.was then print(tostring(character.in_water)) end
            self.was = character.in_water
        end)");
    stage.start();
    stage.step(90);
    stage.checkNoErrors();
    CHECK_MSG(stage.printed() == "false true", "{}", stage.printed());
    CHECK_NEAR(stage.play->registry().get<Transform>(stage.play->find(group)).position.y, -10.0f, 0.01f);
}

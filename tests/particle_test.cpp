// Particles (design v3 9): how many there are, where they fly, and what happens when they meet voxels or water.
#include "play_stage.h"

#include "core/water.h"

#include <algorithm>
#include <cmath>
#include <map>

using namespace vxtest;

namespace {

struct Fountain {
    PlayStage stage;
    Uuid id;

    explicit Fountain(const ParticleEmitter& emitter, Transform pose = {}) { id = addEntity(stage.world, "Fountain", {pose, emitter}); }
    const std::vector<VisibleParticle>& now() const { return stage.simulation->particles(); }
    ParticleEmitter& emitter() { return stage.play->registry().get<ParticleEmitter>(stage.play->find(id)); }
};
// A single particle at the start, straight along the direction.
ParticleEmitter one(glm::vec3 direction, float speed) {
    return {.rate = 0.0f, .burst = 1, .lifetime = 100.0f, .speed = speed, .direction = direction, .spread = 0.0f, .gravity = 0.0f};
}
void floorAt(World& world, int y) {
    std::vector<VoxelRun> runs;
    for (int z = -40; z < 40; ++z) runs.push_back(runAt({-40, y, z}, kDefaultNumber, 80));
    setVoxels(world, {}, runs);
}
#define CHECK_CLOSE(a, b, tolerance) CHECK_MSG(glm::distance(a, b) <= tolerance, "({}, {}, {}) instead of ({}, {}, {})", (a).x, (a).y, (a).z, (b).x, (b).y, (b).z)

} // namespace

VX_TEST("particles.appear_and_end") {
    Fountain f({.rate = 90.0f, .burst = 50, .lifetime = 0.5f, .size = 0.25f, .startColor = {1, 0, 0}, .endColor = {0, 0, 1}});
    f.stage.start();
    f.stage.step(1);
    CHECK(f.now().empty()); // the first step has just begun
    f.stage.step(20);
    CHECK_MSG(f.now().size() > 50 + 25 && f.now().size() < 50 + 33, "{}", f.now().size());
    for (const VisibleParticle& p : f.now()) CHECK(p.size == 0.25f && p.color.g == 0.0f && std::abs(p.color.r + p.color.b - 1.0f) < 1e-5f);
    f.stage.step(60); // the burst is gone, and as many end as begin
    CHECK_MSG(std::abs(int(f.now().size()) - 45) <= 2, "{}", f.now().size());

    f.emitter().emitting = false;
    f.stage.step(15);
    CHECK(f.now().size() > 15 && f.now().size() < 30); // those that exist live on
    f.stage.step(20);
    CHECK(f.now().empty());
    f.emitter().emitting = true; // it begins again: with a burst
    f.stage.step(3);
    CHECK(f.now().size() >= 50);

    // A hidden one makes none.
    mustApply(f.stage.play->world(), SetComponent{f.id, Disabled{}});
    f.stage.step(40);
    CHECK(f.now().empty());
}

VX_TEST("particles.fly_as_they_should") {
    { // straight on, turned with the object
        Fountain f(one({0, 0, -2}, 30.0f), {{5, 6, 7}, glm::angleAxis(glm::radians(90.0f), glm::vec3(0, 1, 0))}); // it looks towards -x
        f.stage.start();
        f.stage.step(61);
        CHECK(f.now().size() == 1);
        CHECK_CLOSE(f.now()[0].position, glm::vec3(-25, 6, 7), 0.6f);
        const glm::vec3 before = f.now()[0].position;
        f.stage.step(60);
        CHECK_CLOSE(f.now()[0].position, before + glm::vec3(-30, 0, 0), 0.01f);
    }
    for (const float gravity : {1.0f, -0.5f}) { // as high as a thrown thing gets: v^2 / 2g
        ParticleEmitter emitter = one({0, 1, 0}, 60.0f);
        emitter.gravity = gravity;
        Fountain f(emitter);
        f.stage.start();
        const float g = f.stage.world.gravity() / f.stage.world.voxelSize();
        float highest = 0.0f;
        for (int i = 0; i < 70; ++i) {
            f.stage.step(1);
            if (!f.now().empty()) highest = std::max(highest, f.now()[0].position.y);
        }
        const float seconds = 69.0f / 60.0f;
        const float expected = gravity > 0.0f ? 60.0f * 60.0f / (2.0f * g) : 60.0f * seconds + 0.25f * g * seconds * seconds;
        CHECK_MSG(std::abs(highest - expected) < 1.5f, "{} instead of {}", highest, expected);
    }
    { // in a cone, evenly
        Fountain f({.rate = 0.0f, .burst = 4000, .lifetime = 100.0f, .speed = 10.0f, .direction = {1, 1, 0}, .spread = glm::radians(60.0f), .gravity = 0.0f});
        f.stage.start();
        f.stage.step(61);
        const glm::vec3 axis = glm::normalize(glm::vec3(1, 1, 0));
        glm::vec3 sum(0.0f);
        int inner = 0;
        for (const VisibleParticle& p : f.now()) {
            const float cosine = glm::dot(glm::normalize(p.position), axis);
            CHECK(cosine > 0.4999f);
            inner += cosine > 0.75f; // half of the area
            sum += p.position;
        }
        CHECK_MSG(std::abs(inner - 2000) < 150, "{}", inner);
        CHECK(glm::dot(glm::normalize(sum), axis) > 0.999f);
    }
    { // anywhere in a box that is turned
        Fountain f({.source = ParticleSource::Box, .boxSize = {40, 2, 10}, .rate = 0.0f, .burst = 1000, .lifetime = 100.0f, .speed = 0.0f, .gravity = 0.0f},
                   {{100, 0, 0}, glm::angleAxis(glm::radians(90.0f), glm::vec3(0, 1, 0))});
        f.stage.start();
        f.stage.step(3);
        glm::vec3 lo(1e9f), hi(-1e9f);
        for (const VisibleParticle& p : f.now()) lo = glm::min(lo, p.position), hi = glm::max(hi, p.position);
        CHECK_CLOSE(lo, glm::vec3(95, -1, -20), 0.3f);
        CHECK_CLOSE(hi, glm::vec3(105, 1, 20), 0.3f);
    }
}

VX_TEST("particles.do_not_depend_on_the_frame_rate") {
    std::map<int, std::vector<VisibleParticle>> after;
    for (const int rate : {30, 60, 144, 240}) {
        PlayStage stage;
        const Uuid group = addGroup(stage.world, addDefinition(stage.world, solidBox({2, 2, 2}), "torch"));
        const Uuid contents = stage.world.registry().get<GroupRef>(stage.world.find(group)).definition;
        mustApply(stage.world, SetComponent{contents, ParticleEmitter{.rate = 200.0f, .lifetime = 1.0f, .spread = 0.0f}, contents});
        stage.run("mover", "function update(self, dt) local t = scene.find('torch') or scene.find('group'); t:move(vec3(20 * dt, 0, 0)) end");
        stage.start();
        stage.step(rate * 2, 1.0f / float(rate));
        stage.checkNoErrors();
        after[rate] = stage.simulation->particles();
        // One after another along the way, without gaps.
        std::vector<float> xs;
        for (const VisibleParticle& p : after[rate]) xs.push_back(p.position.x);
        std::sort(xs.begin(), xs.end());
        CHECK_MSG(std::abs(int(xs.size()) - 200) <= 5 && std::abs(xs.back() - 40.0f) < 1.0f && std::abs(xs.front() - 20.0f) < 1.0f, "{}: {} from {} to {}", rate, xs.size(), xs.front(), xs.back());
        for (std::size_t i = 1; i < xs.size(); ++i) CHECK_MSG(xs[i] - xs[i - 1] < 1.0f, "{}: a gap of {}", rate, xs[i] - xs[i - 1]);
    }
    // The same twice.
    Fountain a({.rate = 500.0f}), b({.rate = 500.0f});
    a.stage.start(), b.stage.start();
    a.stage.step(100), b.stage.step(100);
    CHECK(a.now() == b.now() && !a.now().empty());
}

VX_TEST("particles.have_a_limit") {
    Fountain f({.rate = 100'000.0f, .burst = 10'000, .lifetime = 5.0f});
    addEntity(f.stage.world, "Another", {Transform{}, ParticleEmitter{.rate = 50'000.0f}});
    f.stage.start();
    f.stage.step(60);
    CHECK(f.now().size() <= kMostParticles && f.now().size() > kMostParticles - 2000);
}

VX_TEST("particles.meet_voxels") {
    for (const ParticleContact contact : {ParticleContact::PassThrough, ParticleContact::Stop, ParticleContact::Disappear}) {
        for (const float speed : {0.0f, 700.0f}) { // slowly, and faster than a voxel per step
            ParticleEmitter emitter = one({0, -1, 0}, speed);
            emitter.source = ParticleSource::Box;
            emitter.boxSize = {30, 1, 30};
            emitter.burst = 300;
            emitter.gravity = 1.0f;
            emitter.contact = contact;
            Fountain f(emitter, {{0, 20, 0}, {1, 0, 0, 0}});
            floorAt(f.stage.world, -1); // its surface is at 0
            const Uuid table = addDefinition(f.stage.world, solidBox({10, 2, 10}), "Table");
            const Uuid group = addGroup(f.stage.world, table, {-5, 5, -5});
            f.stage.start();
            f.stage.play->setPose(f.stage.play->find(group), glm::translate(glm::mat4(1.0f), glm::vec3(0, 5, 0)) * glm::rotate(glm::mat4(1.0f), glm::radians(45.0f), glm::vec3(0, 1, 0)) *
                                                                 glm::translate(glm::mat4(1.0f), glm::vec3(-5, 0, -5))); // its surface is at 7
            f.stage.step(120);
            if (contact == ParticleContact::Disappear) {
                CHECK_MSG(f.now().empty(), "{}", f.now().size());
                continue;
            }
            CHECK(f.now().size() == 300);
            int onTable = 0;
            for (const VisibleParticle& p : f.now()) {
                if (contact == ParticleContact::PassThrough) {
                    CHECK(p.position.y < -50.0f);
                    continue;
                }
                const bool isOnTable = std::abs(p.position.x) + std::abs(p.position.z) < 5.0f * std::sqrt(2.0f); // a square on its corner
                onTable += isOnTable;
                const float expected = (isOnTable ? 7.0f : 0.0f) + 0.5f; // its lower side is on the surface
                CHECK_MSG(std::abs(p.position.y - expected) < 0.06f, "{} at ({}, {})", p.position.y, p.position.x, p.position.z);
            }
            if (contact != ParticleContact::Stop) continue;
            CHECK_MSG(onTable > 10 && onTable < 90, "{}", onTable);
            // What it lies on goes away: it falls again.
            f.stage.play->remove(f.stage.play->find(group));
            f.stage.step(120);
            for (const VisibleParticle& p : f.now()) CHECK_MSG(std::abs(p.position.y - 0.5f) < 0.06f, "{}", p.position.y);
        }
    }

    // What begins inside of something can come out; what is behind the source does not matter.
    ParticleEmitter emitter = one({0, 1, 0}, 600.0f);
    emitter.contact = ParticleContact::Disappear;
    for (const float height : {-1.5f, 0.3f}) {
        Fountain f(emitter, {{0, height, 0}, {1, 0, 0, 0}});
        floorAt(f.stage.world, -1), floorAt(f.stage.world, -2);
        f.stage.start();
        f.stage.step(30);
        CHECK(f.now().size() == 1 && f.now()[0].position.y > 200.0f);
    }
}

VX_TEST("particles.fall_into_water") {
    for (const ParticleContact contact : {ParticleContact::PassThrough, ParticleContact::Disappear}) {
        ParticleEmitter emitter = one({0, -1, 0}, 30.0f);
        emitter.contact = contact;
        Fountain f(emitter, {{0, 20, 0}, {1, 0, 0, 0}});
        addEntity(f.stage.world, "Sea", {Transform{}, Water{.width = 20, .length = 20, .depth = 50, .material = {}, .waves = {}}});
        f.stage.start();
        f.stage.step(35);
        CHECK(f.now().size() == 1 && f.now()[0].position.y > 0.0f);
        f.stage.step(15);
        CHECK(f.now().empty() == (contact == ParticleContact::Disappear));
    }
}

VX_TEST("particles.come_from_the_shore") {
    PlayStage stage;
    std::vector<VoxelRun> wall;
    for (int y = -10; y < 10; ++y) wall.push_back(runAt({-20, y, 0}, kDefaultNumber, 40));
    setVoxels(stage.world, {}, wall);
    const Water water{.width = 40, .length = 16, .depth = 8, .material = {}, .waves = {}};
    const Uuid sea = addEntity(stage.world, "Sea", {Transform{}, water}), far = addEntity(stage.world, "Far", {Transform{{500, 0, 0}, {1, 0, 0, 0}}, water});
    const ParticleEmitter spray{.source = ParticleSource::Shore, .rate = 2.0f, .lifetime = 9.0f, .speed = 0.0f, .gravity = 0.0f};
    const auto count = [&] { return stage.simulation->particles().size(); };
    const auto withWater = [&](Uuid id) {
        ParticleEmitter emitter = spray;
        emitter.water = id;
        return emitter;
    };
    const Uuid all = addEntity(stage.world, "Spray", {Transform{}, spray});
    stage.start();
    stage.step(5);
    CHECK(count() == 0);
    stage.play->setLocalPose(stage.play->find(sea), Transform{{0, 1, 0}, {1, 0, 0, 0}}); // it rises along both sides of the wall
    stage.step(3);
    CHECK_MSG(count() == 160, "{}", count());
    const float height = stage.simulation->particles()[0].position.y;
    for (const VisibleParticle& p : stage.simulation->particles()) CHECK(std::abs(p.position.z - 0.5f) >= 0.5f && std::abs(p.position.z - 0.5f) <= 1.5f && std::abs(p.position.x) <= 20.0f);
    stage.step(6); // the water has thrown them up: one voxel in 1/60 s
    CHECK_MSG(std::abs(stage.simulation->particles()[0].position.y - height - 6.0f) < 0.1f, "{}", stage.simulation->particles()[0].position.y - height);

    // Only from the water that it names.
    for (const auto& [name, expected] : {std::pair{sea, 160u}, {far, 0u}}) {
        mustApply(stage.world, SetComponent{all, withWater(name)});
        stage.start();
        stage.step(5);
        stage.play->setLocalPose(stage.play->find(sea), Transform{{0, 1, 0}, {1, 0, 0, 0}});
        stage.step(3);
        CHECK_MSG(count() == expected, "{}", count());
    }
}

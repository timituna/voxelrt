// Input, characters, platforms, the camera that follows and rays (design v3 7, 12.2). No window or GPU.
#include "play_stage.h"

#include "play/character.h"
#include "play/solids.h"

#include <cmath>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>

using namespace vxtest;

namespace {

// A flat floor, and a character that is 4 x 10 x 4 on it.
struct Walk : PlayStage {
    Uuid body = generateUuid(); // the entity of the character
    Character settings{.width = 4.0f, .height = 10.0f, .jumpHeight = 6.0f, .stepHeight = 1.0f};

    explicit Walk(glm::vec3 at = {0, 0, 0}, bool hasFloor = true) {
        if (hasFloor) fill({-100, -4, -100}, {100, 0, 100});
        const Uuid definition = addDefinition(world, solidBox({4, 10, 4}), "body"); // its origin is a corner
        mustApply(world, SetComponent{definition, settings, definition});
        mustApply(world, CreateEntity{body, {Name{"body"}, Transform{at - glm::vec3(2, 0, 2), {1, 0, 0, 0}}, GroupRef{definition}}});
    }
    void fill(glm::ivec3 lo, glm::ivec3 hi, uint32_t material = 1) {
        VoxelVolume box;
        fillBox(box, lo, hi, material);
        setVoxels(world, {}, allRuns(box));
    }
    Uuid group(const std::string& name, glm::ivec3 size, glm::vec3 at) {
        return addGroup(world, addDefinition(world, solidBox(size), name), glm::ivec3(at));
    }
    void change(const std::function<void(Character&)>& how) { // before start()
        const Uuid definition = world.registry().get<GroupRef>(world.find(body)).definition;
        how(settings);
        mustApply(world, SetComponent{definition, settings, definition});
    }

    play::CharacterState& state() { return play->registry().get<play::CharacterState>(play->find(body)); }
    glm::vec3 feet() { return glm::vec3(play->pose(play->find(body)) * glm::vec4(2, 0, 2, 1)); } // as they are shown
    play::Box box() { return play::boxOf(play->registry().get<Character>(play->find(body)), state().now); }
    void walk(glm::vec3 velocity) { state().walk = velocity; }

    // Nothing may ever be inside of it, unless it had to let something through.
    void checkFree() {
        play::Solids solids;
        solids.collect(*play);
        for (const play::Solid* solid : solids.near(*play, box(), play->find(body)))
            CHECK_MSG(!solid->isSolid || !play::overlaps(*solid, box().grownBy(-0.02f)), "inside of something at {} {} {}", state().now.x, state().now.y, state().now.z);
    }
    void go(int frames, const std::function<void(int)>& before = {}, float seconds = 1.0f / 60.0f) {
        for (int i = 0; i < frames; ++i) {
            if (before) before(i);
            step(1, seconds);
        }
    }
    void place(Uuid object, glm::vec3 position, float degrees = 0.0f, glm::vec3 axis = {0, 1, 0}) {
        play->setPose(play->find(object), glm::translate(glm::mat4(1.0f), position) * glm::rotate(glm::mat4(1.0f), glm::radians(degrees), axis));
    }
};
bool isNear(glm::vec3 a, glm::vec3 b, float tolerance = 0.02f) { return glm::distance(a, b) < tolerance; }
#define CHECK_NEAR(a, b, ...) CHECK_MSG(isNear(a, b __VA_OPT__(,) __VA_ARGS__), "({:.3f} {:.3f} {:.3f}) instead of ({:.3f} {:.3f} {:.3f})", (a).x, (a).y, (a).z, (b).x, (b).y, (b).z)

} // namespace

// ---- input ------------------------------------------------------------------------------------------------

VX_TEST("input.actions_mean_keys_and_the_mouse") {
    const InputMap map = defaultInput();
    CHECK(checkInput(map).empty() && map.size() == 5);
    InputState state;
    const auto move = [&] { return directions(*findAction(map, "move"), state, 0.02f); };
    CHECK(move() == glm::vec2(0));
    state.press(Key::W);
    CHECK(move() == glm::vec2(0, 1));
    state.press(Key::D);
    CHECK(std::abs(glm::length(move()) - 1.0f) < 1e-6f && move().x > 0.7f && move().y > 0.7f); // not faster diagonally
    state.press(Key::S);
    CHECK(move() == glm::vec2(1, 0)); // forward and back cancel each other out
    state.mouse = {10, -5};           // to the right and up
    CHECK(glm::distance(directions(*findAction(map, "look"), state, 0.02f), glm::vec2(1.0f, 0.5f)) < 1e-6f);
    CHECK(directions(*findAction(map, "look"), state, 0.0f) == glm::vec2(0));

    InputAction shoot{"shoot", ActionType::Button, {Key::Space, Key::MouseLeft}};
    state = {};
    state.press(Key::Space);
    CHECK(isPressed(shoot, state) && isHeld(shoot, state) && !isReleased(shoot, state));
    state.nextFrame();
    state.press(Key::MouseLeft);
    CHECK(!isPressed(shoot, state) && isHeld(shoot, state)); // it is down already
    state.nextFrame();
    state.release(Key::Space);
    CHECK(!isReleased(shoot, state) && isHeld(shoot, state));
    state.nextFrame();
    state.release(Key::MouseLeft);
    CHECK(isReleased(shoot, state) && !isHeld(shoot, state));
    state.nextFrame();
    state.press(Key::Space); // only touched: both within one frame
    state.release(Key::Space);
    CHECK(isPressed(shoot, state) && isReleased(shoot, state) && !isHeld(shoot, state));

    for (std::size_t key = 1; key < kKeyCount; ++key) CHECK(keyNamed(keyName(Key(key))) == Key(key)); // and so all names differ
    CHECK(!keyNamed("") && !keyNamed("Escape"));
    const auto refuses = [&](InputAction action) { return !checkInput({map[0], std::move(action)}).empty(); };
    CHECK(refuses({"", ActionType::Button, {}}) && refuses({"move", ActionType::Button, {}}) && refuses({"a", ActionType::TwoDirections, {Key::A}}));
    CHECK(refuses({"a", ActionType::Button, {Key::None}}) && refuses({"a", ActionType::Button, {}, true}) && !refuses({"a", ActionType::Button, {}}));
}

VX_TEST("input.the_game_gets_only_what_is_meant_for_it") {
    InputGate gate;
    InputState user;
    user.press(Key::W);
    CHECK(gate.pass(user, false) == InputState{});
    user.nextFrame();
    user.press(Key::MouseLeft); // the click on the image
    CHECK(gate.pass(user, true) == InputState{});
    user.nextFrame();
    user.mouse = {3, 4};
    InputState seen = gate.pass(user, true);
    CHECK(seen.held.none() && seen.mouse == glm::vec2(3, 4)); // both have been held since before
    user.nextFrame();
    user.release(Key::MouseLeft);
    user.press(Key::Space);
    seen = gate.pass(user, true);
    CHECK(seen.is(Key::Space) && seen.pressed.test(std::size_t(Key::Space)) && seen.released.none());
    user.nextFrame();
    seen = gate.pass(user, false); // Escape
    CHECK(seen.held.none() && seen.released.count() == 1 && seen.released.test(std::size_t(Key::Space)));
    CHECK(gate.pass(user, false) == InputState{});
}

// ---- standing, walking, jumping --------------------------------------------------------------------------------

VX_TEST("character.falls_and_stands") {
    Walk s({0, 30, 0});
    s.start();
    s.step();
    CHECK(!s.state().isOnGround);
    float fallen = 0.0f;
    int frames = 1;
    for (; !s.state().isOnGround && frames < 200; ++frames) {
        fallen = 30.0f - s.state().now.y;
        s.step();
    }
    // 9.81 m/s^2 at 0.1 m per voxel: 30 voxels take sqrt(2 * 30 / 98.1) = 0.78 s.
    CHECK_MSG(std::abs(frames - 47) <= 1 && fallen > 25.0f, "{} frames", frames);
    s.go(30);
    CHECK_NEAR(s.feet(), glm::vec3(0));
    CHECK(s.state().now.y == 0.0f && s.state().isOnGround); // exactly, so that nothing shakes

    Walk moon({0, 30, 0});
    mustApply(moon.world, SetGravity{1.0f});
    mustApply(moon.world, SetVoxelSize{0.2f});
    moon.start();
    moon.step(); // the state exists from now on
    for (frames = 1; !moon.state().isOnGround && frames < 1000; ++frames) moon.step();
    CHECK_MSG(std::abs(frames - 208) <= 1, "{} frames", frames); // sqrt(2 * 30 / 5) = 3.46 s
}

VX_TEST("character.jumps_as_high_as_it_says") {
    for (const float seconds : {1.0f / 60.0f, 1.0f / 144.0f, 1.0f / 25.0f}) {
        Walk s;
        s.start();
        s.go(10);
        s.state().jump = true;
        float highest = 0.0f;
        int ended = 0;
        bool wasInTheAir = false;
        s.go(200, [&](int i) {
            highest = std::max(highest, s.state().now.y);
            wasInTheAir |= !s.state().isOnGround;
            if (s.state().isOnGround && wasInTheAir && !ended) ended = i;
        }, seconds);
        CHECK_MSG(highest > 5.85f && highest < 6.001f, "{} high", highest);
        CHECK_MSG(std::abs(float(ended) * seconds - 0.7f) < 0.05f, "{} s", float(ended) * seconds); // 2 * sqrt(2 * 6 / 98.1)
        s.state().jump = true; // in the air it means nothing
        s.step();
        s.go(5);
        s.state().jump = true;
        const float rise = s.state().rise;
        s.step(1, 1.0f / 60.0f);
        CHECK(s.state().rise <= rise && !s.state().jump);
    }
    // Against a ceiling.
    Walk s;
    s.fill({-10, 13, -10}, {10, 14, 10});
    s.start();
    s.go(10);
    s.state().jump = true;
    float highest = 0.0f;
    s.go(60, [&](int) { highest = std::max(highest, s.state().now.y); });
    CHECK_MSG(std::abs(highest - 3.0f) < 1e-4f && s.state().isOnGround, "{}", highest);
}

VX_TEST("character.walks_at_its_speed_whatever_the_frame_rate_is") {
    for (const float seconds : {1.0f / 60.0f, 1.0f / 144.0f, 1.0f / 25.0f, 1.0f / 333.0f, 0.1f}) {
        Walk s;
        s.start();
        s.go(10, {}, seconds);
        s.walk({12, 5, -9}); // up and down do not count when a script says it; here it is the state itself
        s.state().walk.y = 0.0f;
        const glm::vec3 start = s.feet();
        const int frames = int(std::lround(3.0f / seconds));
        float previous = 0.0f;
        glm::vec3 last = start;
        for (int i = 0; i < frames; ++i) {
            s.step(1, seconds);
            const float speed = glm::distance(s.feet(), last) / seconds;
            if (i > 3 + int(0.05f / seconds)) CHECK_MSG(std::abs(speed - 15.0f) < 0.1f, "{} voxels per second at {} s per frame (before that {})", speed, seconds, previous); // no jitter
            previous = speed;
            last = s.feet();
        }
        CHECK_MSG(isNear(s.feet() - start, {36, 0, -27}, 0.8f), "{} {}", s.feet().x, s.feet().z); // up to one step behind
        s.walk({0, 0, 0});
        s.go(3 + int(0.05f / seconds), {}, seconds);
        last = s.feet();
        s.go(20, {}, seconds);
        CHECK(s.feet() == last);
    }
}

VX_TEST("character.stops_at_walls_and_slides_along_them") {
    Walk s;
    s.fill({20, 0, -100}, {24, 20, 100}); // a wall
    s.start();
    s.go(5);
    s.walk({50, 0, 0});
    s.go(60, [&](int) { s.checkFree(); });
    CHECK_NEAR(s.feet(), glm::vec3(18, 0, 0));
    CHECK(s.state().now.x == 18.0f);
    s.walk({50, 0, 12});
    s.go(60, [&](int) { s.checkFree(); });
    CHECK_NEAR(s.feet(), glm::vec3(18, 0, 12), 0.3f); // it slides along
    s.walk({1900, 0, 0}); // much too fast for the wall
    s.go(30, [&](int) { s.checkFree(); });
    CHECK(s.state().now.x == 18.0f);
}

VX_TEST("character.fits_through_a_gap_of_its_size_and_not_through_a_smaller_one") {
    for (const int width : {4, 3}) {
        Walk s;
        s.fill({20, 0, -100}, {24, 20, -2});
        s.fill({20, 0, -2 + width}, {24, 20, 100});
        s.fill({20, 10, -100}, {24, 20, 100}); // and a lintel exactly over its head
        s.start();
        s.go(5);
        s.walk({20, 0, 0});
        s.go(180, [&](int) { s.checkFree(); });
        CHECK_MSG(width == 4 ? s.feet().x > 50.0f : s.feet().x < 18.01f, "{} wide: {}", width, s.feet().x);
    }
}

VX_TEST("character.climbs_steps_but_not_walls") {
    Walk s;
    for (int i = 0; i < 12; ++i) s.fill({10 + 3 * i, 0, -10}, {10 + 3 * i + 3, i + 1, 10});
    s.fill({46, 0, -10}, {60, 14, 10}); // two higher than the last step
    s.start();
    s.go(5);
    s.walk({12, 0, 0});
    float height = 0.0f, largest = 0.0f;
    int inTheAir = 0;
    s.go(300, [&](int) {
        largest = std::max(largest, std::abs(s.feet().y - height));
        height = s.feet().y;
        inTheAir += !s.state().isOnGround;
        s.checkFree();
    });
    CHECK_NEAR(s.feet(), glm::vec3(44, 12, 0), 0.05f);
    CHECK_MSG(largest < 0.45f, "it jumps up by {} in one frame", largest); // steps are shown as a climb
    CHECK(inTheAir == 0);
    s.walk({-12, 0, 0}); // and down again without falling, so that it could jump at any time
    s.go(300, [&](int) {
        inTheAir += !s.state().isOnGround;
        s.checkFree();
    });
    CHECK(inTheAir == 0 && s.state().now.y == 0.0f && s.feet().x < -10.0f);

    Walk none; // unless it cannot
    none.change([](Character& c) { c.stepHeight = 0.0f; });
    none.fill({10, 0, -10}, {20, 1, 10});
    none.start();
    none.go(5);
    none.walk({12, 0, 0});
    none.go(120);
    CHECK_NEAR(none.feet(), glm::vec3(8, 0, 0));
}

VX_TEST("character.falls_from_edges") {
    Walk s({0, 10, 0});
    s.fill({-5, 0, -5}, {5, 10, 5});
    s.start();
    s.go(5);
    CHECK(s.state().isOnGround);
    s.walk({6, 0, 0});
    s.go(60); // 6 voxels: its middle is over the edge, but a part of it still stands
    CHECK(s.state().isOnGround && s.state().now.y == 10.0f);
    s.go(120);
    CHECK(s.state().isOnGround && s.state().now.y == 0.0f);
}

// ---- objects ------------------------------------------------------------------------------------------------------

VX_TEST("character.collides_with_groups_unless_they_are_not_solid") {
    for (const int kind : {0, 1, 2, 3}) { // solid; not solid; in a group that is not solid; hidden
        Walk s;
        const Uuid inner = addDefinition(s.world, solidBox({2, 20, 40}), "wall");
        const Uuid outer = addDefinition(s.world, {}, "house");
        mustApply(s.world, CreateEntity{generateUuid(), {Name{"wall"}, Transform{{0, 0, -20}, {1, 0, 0, 0}}, GroupRef{inner}}, outer});
        const Uuid house = addGroup(s.world, outer, {20, 0, 0});
        if (kind == 1) mustApply(s.world, SetComponent{inner, Collision{false}, inner});
        if (kind == 2) mustApply(s.world, SetComponent{outer, Collision{false}, outer});
        if (kind == 3) mustApply(s.world, SetComponent{house, Disabled{}});
        s.start();
        s.go(5);
        s.walk({20, 0, 0});
        s.go(120, [&](int) { s.checkFree(); });
        CHECK_MSG(kind == 0 ? s.state().now.x == 18.0f : s.feet().x > 35.0f, "{}: {}", kind, s.feet().x);
    }
}

VX_TEST("character.never_gets_into_turned_groups") {
    for (const float degrees : {10.0f, 30.0f, 45.0f, 72.0f}) {
        Walk s;
        const Uuid wall = s.group("wall", {80, 20, 4}, {0, 0, 0});
        s.start();
        // Its near side goes through (20, 0, 0), and is turned by so much against the way of the character.
        const glm::mat4 turn = glm::rotate(glm::mat4(1.0f), glm::radians(90.0f + degrees), glm::vec3(0, 1, 0));
        const glm::vec3 corner = glm::vec3(20, -0.5f, 0) - glm::vec3(turn * glm::vec4(40, 0, 0, 0));
        s.play->setPose(s.play->find(wall), glm::translate(glm::mat4(1.0f), corner) * turn);
        s.play->updateDerived();
        s.go(5);
        s.walk({20, 0, 0});
        s.go(100, [&](int) { s.checkFree(); });
        CHECK_MSG(s.feet().x > 5.0f && s.feet().x < 20.0f + 40.0f * std::sin(glm::radians(degrees)), "{} degrees: {}", degrees, s.feet().x);
        const glm::vec3 there = s.feet();
        s.go(60, [&](int) { s.checkFree(); });
        const float along = glm::distance(s.feet(), there); // sin(angle) of the speed goes along the wall
        CHECK_MSG(std::abs(along - 20.0f * std::sin(glm::radians(degrees))) < 3.0f, "{} degrees: slides at {} per second", degrees, along);
        s.walk({-20, 0, 0}); // and it does not stick to it
        const float x = s.feet().x;
        s.go(30, [&](int) { s.checkFree(); });
        CHECK(s.feet().x < x - 9.0f);
    }
}

VX_TEST("character.walks_up_a_ramp") {
    for (const float degrees : {10.0f, 25.0f, 40.0f}) {
        Walk s;
        const Uuid ramp = s.group("ramp", {60, 4, 30}, {0, 0, 0});
        s.start();
        s.place(ramp, {15, -4, -15}, degrees, {0, 0, 1});
        s.play->updateDerived();
        s.go(5);
        s.walk({15, 0, 0});
        int inTheAir = 0;
        s.go(120, [&](int) {
            s.checkFree();
            inTheAir += !s.state().isOnGround;
        });
        CHECK_MSG(std::abs(s.feet().x - 30.0f) < 1.0f && s.feet().y > (30.0f - 15.0f) * std::tan(glm::radians(degrees)) - 2.0f, "{} degrees: {} {}", degrees, s.feet().x, s.feet().y);
        CHECK(inTheAir == 0);
    }
}

// Design v3 12.2: it never passes through or gets stuck.
VX_TEST("character.random_walks_never_end_in_a_wall") {
    for (uint32_t seed = 1; seed <= 6; ++seed) {
        Walk s({0, 25, 0});
        std::mt19937 rng(seed);
        const auto number = [&](int limit) { return int(rng() % uint32_t(limit)); };
        VoxelVolume rocks;
        for (int i = 0; i < 60; ++i) {
            const glm::ivec3 lo(number(80) - 40, number(6), number(80) - 40);
            fillBox(rocks, lo, lo + glm::ivec3(1 + number(8), 1 + number(8), 1 + number(8)), 1);
        }
        setVoxels(s.world, {}, allRuns(rocks));
        s.fill({-60, 0, -60}, {60, 20, -58});
        s.fill({-60, 0, 58}, {60, 20, 60});
        s.fill({-60, 0, -60}, {-58, 20, 60});
        s.fill({58, 0, -60}, {60, 20, 60});
        std::vector<Uuid> turned;
        for (int i = 0; i < 12; ++i) turned.push_back(s.group("block", {4 + number(12), 3 + number(12), 4 + number(12)}, {0, 0, 0}));
        s.start();
        for (const Uuid block : turned)
            s.place(block, {number(90) - 45, number(8) - 3, number(90) - 45}, float(number(360)), glm::normalize(glm::vec3(number(9) - 4, 20, number(9) - 4)));
        s.play->updateDerived();
        s.go(120); // out of whatever it is in
        glm::vec3 last = s.feet();
        float way = 0.0f;
        s.go(1500, [&](int i) {
            if (i % 40 == 0) s.walk({float(number(61) - 30), 0, float(number(61) - 30)});
            if (number(30) == 0) s.state().jump = true;
            if (s.state().passing.empty()) s.checkFree();
            CHECK_MSG(glm::distance(s.feet(), last) < 4.0f && s.state().now.y > -0.01f, "seed {}, frame {}: from {} {} {} to {} {} {}", seed, i, last.x, last.y, last.z, s.feet().x, s.feet().y, s.feet().z);
            way += glm::distance(s.feet(), last);
            last = s.feet();
        });
        CHECK_MSG(way > 150.0f, "seed {}: it only got {} far", seed, way);
        CHECK(s.state().passing.empty());
    }
}

// ---- things that move (design v3 7.2) ----------------------------------------------------------------------------------

VX_TEST("character.rides_on_what_it_stands_on") {
    struct Ride {
        const char* name;
        std::function<glm::mat4(float)> pose; // of the platform, 30 x 2 x 30, over time
        bool turns;
    };
    const auto moved = [](glm::vec3 offset) { return glm::translate(glm::mat4(1.0f), offset); };
    const glm::vec3 middle(15, 0, 15);
    const Ride rides[] = {
        {"a lift", [&](float t) { return moved({-15, 8.0f * t, -15}); }, false},
        {"a lift that goes down", [&](float t) { return moved({-15, 60.0f - 14.0f * t, -15}); }, false},
        {"a boat", [&](float t) { return moved({-15 + 20.0f * std::sin(t), 5.3f + std::sin(2.0f * t), -15 + 13.0f * t}); }, false},
        {"a turning platform", [&](float t) { return moved({-15, 3, -15}) * moved(middle) * glm::rotate(glm::mat4(1.0f), t, glm::vec3(0, 1, 0)) * moved(-middle); }, true},
        {"a turning boat", [&](float t) { return moved({-15 + 9.0f * t, 3, -15}) * moved(middle) * glm::rotate(glm::mat4(1.0f), -2.0f * t, glm::vec3(0, 1, 0)) * moved(-middle); }, true},
    };
    for (const Ride& ride : rides)
        for (const float seconds : {1.0f / 60.0f, 1.0f / 144.0f, 1.0f / 25.0f, 1.0f / 37.0f}) {
            Walk s({6, 100, 4}, false);
            const Uuid platform = s.group("platform", {30, 2, 30}, {0, 0, 0});
            s.start();
            const auto put = [&](float t) { s.play->setPose(s.play->find(platform), ride.pose(t)); };
            put(0.0f);
            const float top = ride.pose(0.0f)[3].y + 2.0f;
            s.play->setPose(s.play->find(s.body), moved({4, top, 2}));
            s.play->updateDerived();
            s.go(10, {}, seconds);
            CHECK_MSG(s.state().isOnGround && s.state().platform == s.play->find(platform), "{}", ride.name);
            // Whatever the frame rate is, it stays exactly where it is on the platform.
            const auto place = [&] { return glm::vec3(glm::inverse(s.play->pose(s.play->find(platform))) * glm::vec4(s.feet(), 1.0f)); };
            const glm::vec3 start = place();
            const glm::vec3 front = glm::mat3(glm::inverse(s.play->pose(s.play->find(platform)))) * glm::mat3(s.play->pose(s.play->find(s.body))) * glm::vec3(0, 0, -1);
            float t = 0.0f, most = 0.0f;
            for (int i = 0; i < int(3.0f / seconds); ++i) {
                t += seconds;
                put(t);
                s.step(1, seconds);
                most = std::max(most, glm::distance(place(), start));
            }
            CHECK_MSG(most < 0.02f, "{}: it moves by {} on it, at {} s per frame", ride.name, most, seconds);
            CHECK_MSG(s.state().isOnGround, "{}", ride.name);
            const glm::vec3 now = glm::mat3(glm::inverse(s.play->pose(s.play->find(platform)))) * glm::mat3(s.play->pose(s.play->find(s.body))) * glm::vec3(0, 0, -1);
            CHECK_MSG(glm::distance(front, now) < 0.01f, "{}: it does not turn with it", ride.name);
            // And it can walk on it as usual: 4 voxels per second in the world.
            if (ride.turns) continue;
            s.walk({4, 0, 0});
            for (int i = 0; i < int(1.0f / seconds); ++i) {
                t += seconds;
                put(t);
                s.step(1, seconds);
                s.checkFree();
            }
            CHECK_MSG(std::abs(place().x - start.x - 4.0f) < 0.3f && std::abs(place().z - start.z) < 0.05f, "{}: walked by {}", ride.name, place().x - start.x);
        }
}

VX_TEST("character.keeps_the_speed_of_a_platform_when_it_jumps") {
    for (const float seconds : {1.0f / 60.0f, 1.0f / 144.0f, 1.0f / 25.0f}) {
        Walk s({6, 100, 4}, false);
        const Uuid boat = s.group("boat", {30, 2, 30}, {0, 0, 0});
        s.start();
        float x = 0.0f;
        const auto sail = [&](int frames) {
            for (int i = 0; i < frames; ++i) {
                x += 40.0f * seconds;
                s.place(boat, {x, 0, 0});
                s.step(1, seconds);
            }
        };
        s.play->setPose(s.play->find(s.body), glm::translate(glm::mat4(1.0f), glm::vec3(13, 2, 13)));
        s.play->updateDerived();
        sail(int(0.5f / seconds));
        const float before = s.feet().x - x;
        CHECK(s.state().isOnGround);
        s.state().jump = true;
        float most = 0.0f;
        for (int i = 0; i < int(1.2f / seconds); ++i) { // seen from the boat, it goes straight up and down
            sail(1);
            most = std::max(most, std::abs(s.feet().x - x - before));
            if (i != int(0.2f / seconds)) continue;
            CHECK(!s.state().isOnGround && s.state().platform == entt::null);
            CHECK_MSG(std::abs(s.state().speed.x - 40.0f) < 0.5f, "{}", s.state().speed.x);
        }
        CHECK_MSG(most < 0.05f, "{} at {} s per frame", most, seconds);
        CHECK_MSG(s.state().isOnGround && std::abs(s.feet().x - x - before) < 0.05f, "{} on it before, {} after", before, s.feet().x - x);

        // Off the edge: it goes on as fast while it falls.
        s.play->remove(s.play->find(boat));
        s.play->removeNow();
        const float last = s.feet().x;
        s.go(int(std::lround(0.5f / seconds)), {}, seconds);
        CHECK_MSG(!s.state().isOnGround && s.feet().y < -5.0f && std::abs(s.feet().x - last - 20.0f) < 1.7f, "{} {}", s.feet().x - last, s.feet().y);
    }
}

VX_TEST("character.walls_stop_it_also_on_a_platform") {
    Walk s({0, 2, 0});
    const Uuid platform = s.group("platform", {40, 2, 40}, {-20, 0, -20});
    s.fill({12, 3, -50}, {14, 30, 50}); // the platform passes below it
    s.start();
    s.go(5);
    float x = -20.0f;
    s.go(120, [&](int) {
        x += 0.2f;
        s.place(platform, {x, 0, -20});
        if (x > -19.0f) s.checkFree();
    });
    CHECK_NEAR(s.feet(), glm::vec3(10, 2, 0), 0.05f);
    s.go(120, [&](int) {
        x += 0.2f;
        s.place(platform, {x, 0, -20});
    });
    CHECK_NEAR(s.feet(), glm::vec3(10, 0, 0), 0.05f); // it is left behind and falls off
}

VX_TEST("character.is_pushed_by_what_moves") {
    // A wall that comes along, and a door that turns.
    Walk s;
    const Uuid wall = s.group("wall", {4, 20, 40}, {-40, 0, -20});
    s.start();
    s.go(5);
    float x = -40.0f;
    s.go(100, [&](int) {
        x += 0.5f;
        s.place(wall, {x, 0, -20});
        s.step(0);
    });
    CHECK_NEAR(s.feet(), glm::vec3(16, 0, 0), 0.05f);
    CHECK(s.state().passing.empty());

    Walk d({9, 0, 3});
    const Uuid door = d.group("door", {20, 20, 2}, {0, 0, 0});
    d.start();
    d.place(door, {0, 0, -1});
    d.play->updateDerived();
    d.go(5);
    float turned = 0.0f;
    d.go(90, [&](int) {
        turned -= 1.0f; // towards it
        d.place(door, {0, 0, -1}, turned);
    });
    CHECK_MSG(d.feet().x < 0.0f && d.feet().z > 5.0f && d.state().passing.empty() && d.state().now.y == 0.0f, "{} {}", d.feet().x, d.feet().z);
    d.checkFree();
}

VX_TEST("character.lets_through_what_would_squeeze_it") {
    Walk s; // a press that comes down on it
    const Uuid press = s.group("press", {40, 4, 40}, {-20, 30, -20});
    s.start();
    s.go(5);
    float y = 30.0f;
    s.go(120, [&](int) { s.place(press, {-20, y = std::max(0.0f, y - 0.5f), -20}); });
    CHECK(s.state().passing.size() == 1);
    CHECK_NEAR(s.feet(), glm::vec3(0));
    s.walk({30, 0, 0}); // it is not caught
    s.go(60);
    CHECK_MSG(s.state().passing.empty() && s.feet().x > 25.0f && s.state().now.y < 4.1f, "{} {}", s.feet().x, s.feet().y);
    s.walk({0, 0, 0});
    s.go(5);
    s.checkFree();

    Walk lift({0, 2, 0}); // a lift that goes up to a ceiling
    const Uuid floor = lift.group("lift", {10, 2, 10}, {-5, 0, -5});
    lift.fill({-20, 30, -20}, {20, 32, 20});
    lift.start();
    lift.go(5);
    y = 0.0f;
    lift.go(300, [&](int) { lift.place(floor, {-5, y = std::min(25.0f, y + 0.2f), -5}); });
    CHECK_MSG(lift.state().now.y == 0.0f && lift.state().isOnGround && lift.state().passing.empty(), "{}", lift.feet().y); // it has fallen through
}

VX_TEST("character.stands_aside_when_voxels_appear_in_it") {
    Walk s;
    s.start();
    s.go(5);
    VoxelVolume sand = s.play->world().looseVoxels();
    fillBox(sand, {-10, 0, -10}, {10, 2, 10}, 1);
    s.play->world().setChunk({}, {0, 0, 0}, *sand.chunks.at({0, 0, 0}));
    s.play->world().setChunk({}, {-1, 0, 0}, *sand.chunks.at({-1, 0, 0}));
    s.play->world().setChunk({}, {0, 0, -1}, *sand.chunks.at({0, 0, -1}));
    s.play->world().setChunk({}, {-1, 0, -1}, *sand.chunks.at({-1, 0, -1}));
    s.go(5);
    CHECK_NEAR(s.feet(), glm::vec3(0, 2, 0));
    s.checkFree();
}

VX_TEST("character.can_be_put_somewhere_and_turned_by_scripts") {
    Walk s;
    s.start();
    s.go(5);
    const Entity body = s.play->find(s.body);
    s.walk({10, 0, 0});
    s.go(30);
    // Turned on the spot, as scripts do it: around the corner that is its origin. It stays where it is and walks on.
    glm::vec3 before = s.feet();
    for (int i = 0; i < 90; ++i) {
        glm::mat4 pose = s.play->pose(body);
        const glm::vec3 at(pose[3]);
        s.play->setPose(body, glm::translate(glm::mat4(1.0f), at) * glm::rotate(glm::mat4(1.0f), glm::radians(7.0f), glm::vec3(0, 1, 0)) * glm::translate(glm::mat4(1.0f), -at) * pose);
        s.step();
        CHECK_MSG(std::abs(s.feet().x - before.x - 10.0f / 60.0f) < 0.01f && std::abs(s.feet().z) < 0.01f, "{} {} after {} turns", s.feet().x - before.x, s.feet().z, i);
        before = s.feet();
    }
    CHECK(s.state().isOnGround);
    // Moved: it is there now, and falls from there.
    glm::mat4 pose = s.play->pose(body);
    pose[3] += glm::vec4(0, 20, 0, 0);
    s.play->setPose(body, pose);
    s.step();
    CHECK(!s.state().isOnGround && s.feet().y > 19.0f && s.state().rise > -3.0f);
    s.walk({0, 0, 0});
    s.go(120);
    CHECK(s.state().isOnGround && s.state().now.y == 0.0f);
    // face() turns it a little at a time.
    s.state().face = glm::vec3(0, 0, 1);
    s.state().faceSpeed = 90.0f;
    s.go(1);
    const glm::vec3 first = -glm::vec3(s.play->pose(body)[2]);
    s.go(130);
    CHECK_NEAR(-glm::vec3(s.play->pose(body)[2]), glm::vec3(0, 0, 1), 0.001f);
    CHECK(glm::distance(first, glm::vec3(0, 0, 1)) > 1.0f && !s.state().face);
    // Hidden, it does not exist; shown again, it goes on from there.
    s.play->registry().emplace<Disabled>(body);
    s.walk({10, 0, 0});
    before = s.feet();
    s.go(30);
    CHECK(s.feet() == before);
    s.play->registry().remove<Disabled>(body);
    s.go(30);
    CHECK(s.feet().x > before.x + 4.0f);
}

VX_TEST("character.touches_are_reported_once") {
    Walk s;
    const Uuid inner = addDefinition(s.world, solidBox({2, 20, 40}), "wall"), outer = addDefinition(s.world, {}, "house");
    mustApply(s.world, CreateEntity{generateUuid(), {Name{"wall"}, Transform{{0, 0, -20}, {1, 0, 0, 0}}, GroupRef{inner}}, outer});
    addGroup(s.world, outer, {20, 0, 0});
    const Uuid coin = addDefinition(s.world, solidBox({2, 2, 2}), "coin");
    mustApply(s.world, SetComponent{coin, Collision{false}, coin});
    addGroup(s.world, coin, {9, 1, -1});
    const std::string tell = "function on_touch(self, other) print(self.object.name .. ' ' .. other.name) end";
    const Uuid script = s.addScript("tell.lua", tell);
    for (const Uuid definition : {inner, outer, coin}) mustApply(s.world, SetComponent{definition, Scripts{{{script, {}}}}, definition});
    s.attach(s.body, script);
    s.start();
    s.go(5);
    s.walk({20, 0, 0});
    s.go(90);
    s.walk({0, 0, 0}); // it still touches the wall
    s.go(30);
    CHECK_MSG(s.printed() == "group body body group wall body body wall group body body group", "{}", s.printed()); // the coin, the wall and its house
    s.walk({-20, 0, 0});
    s.go(5);
    s.walk({20, 0, 0});
    s.go(30);
    CHECK(s.printed().size() > 100); // again
    s.checkNoErrors();
}

// Design v3 12.2: a fixed frame time and recorded input, run twice.
VX_TEST("character.the_same_input_gives_the_same_result") {
    const auto play = [](float seconds) {
        Walk s;
        s.fill({10, 0, -5}, {14, 3, 30});
        const Uuid platform = s.group("platform", {12, 2, 12}, {-30, 0, -6});
        s.attach(platform, s.addScript("lift.lua", "function update(self, dt) self.object:turn(40 * dt); self.object:move(vec3(0, math.sin(scene.time) * 8 * dt, 0)) end"));
        s.attach(s.body, s.addScript("player.lua", R"(
function update(self, dt)
    self.object.character:walk(camera.ground_direction(input.axis2("move")) * (input.held("run") and 30 or 15))
    if input.pressed("jump") then self.object.character:jump() end
end)"));
        const Uuid camera = addEntity(s.world, "camera", {Transform{{0, 20, 60}, {1, 0, 0, 0}}, Camera{}, ActiveCamera{}, FollowCamera{.target = s.body}});
        s.start();
        std::mt19937 rng(5);
        std::vector<glm::vec3> seen;
        for (int i = 0; i < 600; ++i) {
            constexpr Key kKeys[] = {Key::W, Key::A, Key::S, Key::D, Key::Space, Key::LeftShift};
            if (rng() % 8 == 0) {
                const Key key = kKeys[rng() % std::size(kKeys)];
                s.input.is(key) ? s.input.release(key) : s.input.press(key);
            }
            s.input.mouse = {float(int(rng() % 21) - 10), float(int(rng() % 11) - 5)};
            s.step(1, seconds);
            seen.push_back(s.feet());
            seen.push_back(glm::vec3(s.play->pose(s.play->find(camera))[3]));
        }
        s.checkNoErrors();
        return seen;
    };
    for (const float seconds : {1.0f / 60.0f, 1.0f / 91.0f}) {
        const std::vector<glm::vec3> first = play(seconds);
        CHECK(first == play(seconds));
        CHECK(glm::distance(first[0], first[first.size() - 2]) > 1.0f);
    }
}

// ---- the camera (design v3 7.3) ------------------------------------------------------------------------------------------

VX_TEST("camera.follows_and_turns") {
    Walk s;
    const Uuid camera = addEntity(s.world, "camera", {Transform{{0, 90, 0}, {1, 0, 0, 0}}, Camera{}, ActiveCamera{},
                                                      FollowCamera{.target = s.body, .distance = 30.0f, .height = 9.0f, .turnSpeed = glm::radians(100.0f), .lowestAngle = glm::radians(-60.0f), .highestAngle = glm::radians(45.0f)}});
    s.start();
    s.go(5);
    const auto pose = [&] { return s.play->pose(s.play->find(camera)); };
    CHECK_NEAR(glm::vec3(pose()[3]), glm::vec3(0, 9, 30)); // behind it, looking where it looked in the editor
    s.walk({0, 0, -30});
    s.go(60);
    CHECK_NEAR(glm::vec3(pose()[3]), s.feet() + glm::vec3(0, 9, 30));
    s.walk({0, 0, 0});
    s.go(5);
    // 450 pixels to the right: 0.9 seconds of 500 pixels per second, so 90 degrees, at any frame rate.
    for (const int frames : {1, 9, 30}) {
        const glm::vec3 before = -glm::vec3(pose()[2]);
        for (int i = 0; i < frames; ++i) {
            s.input.mouse = {450.0f / float(frames), 0};
            s.step(1, 1.0f / 90.0f);
        }
        CHECK_NEAR(-glm::vec3(pose()[2]), glm::vec3(-before.z, 0, before.x));
        CHECK_NEAR(glm::vec3(pose()[3]), s.feet() + glm::vec3(0, 9, 0) + glm::vec3(pose()[2]) * 30.0f);
    }
    s.input.mouse = {0, -5000}; // up, but not further than it may
    s.step();
    CHECK(std::abs(glm::degrees(std::asin(-pose()[2].y)) - 45.0f) < 0.1f);
    s.input.mouse = {0, 5000};
    s.step();
    CHECK(std::abs(glm::degrees(std::asin(-pose()[2].y)) + 60.0f) < 0.1f);
    CHECK(std::abs(pose()[0].y) < 1e-5f); // level
    CHECK(s.play->registry().view<const NotForCamera>().empty());

    // A script turns it: it goes on from there.
    s.play->setPose(s.play->find(camera), glm::mat4(1.0f));
    s.step();
    CHECK_NEAR(-glm::vec3(pose()[2]), glm::vec3(0, 0, -1), 0.001f);
    // Without its target it stays where it is.
    const glm::mat4 last = pose();
    s.play->remove(s.play->find(s.body));
    s.play->removeNow();
    s.step();
    CHECK(pose() == last);
}

VX_TEST("camera.moves_closer_in_front_of_a_wall") {
    Walk s;
    s.fill({-50, 0, 20}, {50, 40, 22});
    const Uuid camera = addEntity(s.world, "camera", {Transform{{0, 90, 0}, {1, 0, 0, 0}}, Camera{}, ActiveCamera{}, FollowCamera{.target = s.body, .distance = 30.0f, .height = 9.0f}});
    s.start();
    s.go(5);
    const auto place = [&] { return glm::vec3(s.play->pose(s.play->find(camera))[3]); };
    CHECK_MSG(place().z > 18.5f && place().z < 19.7f, "{}", place().z);
    s.walk({0, 0, -30});
    float last = place().z, fastest = 0.0f;
    s.go(60, [&](int) {
        fastest = std::max(fastest, place().z - last);
        last = place().z;
    });
    CHECK_MSG(place().z < s.feet().z + 30.01f && place().z > s.feet().z + 28.0f && fastest < 1.0f, "{} {}", place().z, fastest);
}

VX_TEST("camera.looks_through_the_eyes_of_its_target") {
    Walk s;
    const Uuid hat = addDefinition(s.world, solidBox({2, 2, 2}), "hat");
    mustApply(s.world, CreateEntity{generateUuid(), {Name{"hat"}, Transform{{1, 10, 1}, {1, 0, 0, 0}}, GroupRef{hat}}, s.world.registry().get<GroupRef>(s.world.find(s.body)).definition});
    const Uuid camera = addEntity(s.world, "camera", {Transform{}, Camera{}, ActiveCamera{}, FollowCamera{.target = s.body, .distance = 0.0f, .height = 9.0f}});
    const Uuid disc = s.group("disc", {40, 1, 40}, {-20, -1, -20});
    mustApply(s.world, SetComponent{kLooseVoxels, Disabled{}}); // it stands on the disc
    s.start();
    s.go(5);
    CHECK(s.state().platform == s.play->find(disc));
    CHECK_NEAR(glm::vec3(s.play->pose(s.play->find(camera))[3]), glm::vec3(0, 9, 0));
    std::size_t unseen = 0;
    for ([[maybe_unused]] const Entity entity : s.play->registry().view<const NotForCamera>()) ++unseen;
    CHECK(unseen == 2); // the hat, too
    // On a turning disc, it turns as well.
    s.place(disc, {-20, -1, -20}, 0.0f);
    s.go(1);
    const glm::vec3 before = -glm::vec3(s.play->pose(s.play->find(camera))[2]);
    const glm::mat4 turn = glm::translate(glm::mat4(1.0f), glm::vec3(0, -1, 0)) * glm::rotate(glm::mat4(1.0f), glm::radians(30.0f), glm::vec3(0, 1, 0)) * glm::translate(glm::mat4(1.0f), glm::vec3(-20, 0, -20));
    s.play->setPose(s.play->find(disc), turn);
    s.go(1);
    CHECK_NEAR(-glm::vec3(s.play->pose(s.play->find(camera))[2]), glm::angleAxis(glm::radians(30.0f), glm::vec3(0, 1, 0)) * before, 0.001f);
}

// ---- rays ---------------------------------------------------------------------------------------------------------------------

VX_TEST("play.rays_hit_what_is_visible") {
    Walk s;
    const Uuid block = s.group("block", {10, 10, 10}, {20, 0, -5});
    const Uuid hidden = s.group("hidden", {2, 10, 10}, {10, 0, -5});
    mustApply(s.world, SetComponent{hidden, Disabled{}});
    s.start();
    const Entity body = s.play->find(s.body);
    const Ray ray{{0, 5, 0}, {1, 0, 0}};
    auto hit = play::castRay(*s.play, ray, 1000.0f);
    CHECK(hit && hit->entity == body && hit->distance == 0.0f && hit->normal == glm::vec3(0)); // it starts in there
    hit = play::castRay(*s.play, ray, 1000.0f, body);
    CHECK(hit && hit->entity == s.play->find(block) && hit->distance == 20.0f && hit->cell == glm::ivec3(0, 5, 5) && hit->normal == glm::vec3(-1, 0, 0));
    CHECK(!play::castRay(*s.play, ray, 19.0f, body));
    s.place(block, {20, 0, 0}, 45.0f); // a corner points to the ray now
    hit = play::castRay(*s.play, {{0, 5, 0.01f}, {1, 0, 0}}, 1000.0f, body);
    CHECK_MSG(hit && std::abs(hit->distance - 20.0f) < 0.1f && std::abs(hit->normal.x + std::sqrt(0.5f)) < 1e-4f, "{}", hit ? hit->distance : -1.0f);
    hit = play::castRay(*s.play, {{0, 5, 50}, glm::normalize(glm::vec3(0, -1, 0))}, 1000.0f, body);
    CHECK(hit && hit->entity == s.play->find(kLooseVoxels) && hit->cell == glm::ivec3(0, -1, 50) && hit->normal == glm::vec3(0, 1, 0));
}

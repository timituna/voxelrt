// The example project, which is the acceptance test of v3 (design v3 1.1): somebody plays through it. To make its files
// again after a change in lighthouse.cpp, run this test with VX_WRITE_EXAMPLES=1.
#include "lighthouse.h"
#include "test.h"
#include "world_state.h"

#include "app/game.h"
#include "app/script_library.h"
#include "app/session.h"
#include "core/water.h"
#include "io/project_file.h"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <optional>

#include <glm/gtc/constants.hpp>

using namespace vxtest;
namespace fs = std::filesystem;

namespace {

const fs::path kFolder = fs::path(VX_SOURCE_DIR) / "examples/lighthouse";
constexpr glm::vec3 kTower{0, 16, -30}; // the middle of its floor

Entity named(const play::PlayWorld& play, std::string_view name) {
    const Entity entity = play.findByName(name);
    CHECK_MSG(entity != entt::null, "there is no \"{}\"", name);
    return entity;
}

// Somebody who plays with the keyboard alone: of the eight directions that W, A, S and D give, they take the best one.
class Player {
public:
    explicit Player(bool withSea = true) : session_(app::Session::open(kFolder)) {
        for (const std::string& warning : session_->warnings()) CHECK_MSG(false, "{}", warning);
        if (!withSea) // long walks in builds without optimization
            for (const auto [entity, id, sea] : session_->world().registry().view<const PersistentId, const Water>().each()) mustApply(session_->world(), SetComponent{id.value, Disabled{}});
        updateDerived(session_->world());
        before_ = capture(session_->world());
        const app::ScriptLibrary scripts(kFolder);
        CHECK(app::missingScripts(session_->world(), scripts.files()).empty());
        game_.emplace(session_->world(), app::Game::Desc{.scripts = scripts.texts(), .graphics = {}});
        step(30);
    }

    play::PlayWorld& play() { return game_->play(); }
    app::Game& game() { return *game_; }
    InputState input;

    void step(int frames = 1) {
        for (int i = 0; i < frames; ++i) {
            game_->advance(app::Game::kStep, input);
            input.nextFrame();
        }
        for (const ConsoleLine& line : game_->console()) CHECK_MSG(line.kind == ConsoleLine::Kind::Info, "{}:{}: {}", line.file, line.line, line.text);
    }
    glm::vec3 feet() { return glm::vec3(play().pose(named(play(), "Walker"))[3]); }
    // Seconds that it took to get there; the height does not count.
    float walkTo(glm::vec2 place, float close = 2.0f) {
        const glm::vec2 from(feet().x, feet().z);
        for (int frame = 0; frame < 60 * 20; ++frame) {
            const glm::vec2 way = place - glm::vec2(feet().x, feet().z);
            if (glm::length(way) < close) {
                press({});
                return float(frame) / 60.0f;
            }
            const glm::vec3 look = glm::vec3(play().pose(camera())[2]) * -1.0f;
            const glm::vec2 forward = glm::normalize(glm::vec2(look.x, look.z)), right(-forward.y, forward.x);
            std::vector<Key> best;
            float nearest = -2.0f;
            for (const std::vector<Key>& keys : {std::vector{Key::W}, {Key::W, Key::D}, {Key::D}, {Key::D, Key::S}, {Key::S}, {Key::S, Key::A}, {Key::A}, {Key::A, Key::W}}) {
                glm::vec2 direction(0.0f);
                for (const Key key : keys) direction += key == Key::W ? forward : key == Key::S ? -forward : key == Key::D ? right : -right;
                if (const float cosine = glm::dot(glm::normalize(direction), glm::normalize(way)); cosine > nearest) nearest = cosine, best = keys;
            }
            press(best);
            step();
        }
        CHECK_MSG(false, "stuck at ({}, {}, {}) on the way from ({}, {}) to ({}, {})", feet().x, feet().y, feet().z, from.x, from.y, place.x, place.y);
        return 0.0f;
    }
    // A place in the tower: degrees from the door, as in lighthouse.cpp.
    static glm::vec2 inTower(float degrees, float radius) {
        return glm::vec2(kTower.x, kTower.z) + radius * glm::vec2(std::sin(glm::radians(degrees)), std::cos(glm::radians(degrees)));
    }
    void enterTower() {
        walkTo({kTower.x, kTower.z + 60.0f});
        walkTo({kTower.x, kTower.z + 14.0f});
    }
    void stop() { // and the project is as it was
        game_->stop();
        CHECK(capture(session_->world()) == before_ && !session_->hasUnsavedChanges());
    }

private:
    Entity camera() { return *play().registry().view<const ActiveCamera>().begin(); }
    void press(const std::vector<Key>& keys) {
        for (const Key key : {Key::W, Key::A, Key::S, Key::D}) {
            const bool isWanted = std::find(keys.begin(), keys.end(), key) != keys.end();
            if (isWanted && !input.held.test(std::size_t(key))) input.press(key);
            if (!isWanted && input.held.test(std::size_t(key))) input.release(key);
        }
    }

    std::unique_ptr<app::Session> session_;
    std::optional<app::Game> game_;
    WorldState before_;
};

} // namespace

VX_TEST("example.lighthouse_is_what_was_built") {
    World built;
    buildLighthouse(built);
    if (const char* write = std::getenv("VX_WRITE_EXAMPLES"); write && *write == '1') {
        io::SavedFiles saved;
        io::Storage storage;
        io::saveProject(kFolder, built, "Lighthouse", saved, storage);
    }
    const auto session = app::Session::open(kFolder);
    CHECK(session->warnings().empty() && session->name() == "Lighthouse");
    CHECK(built.sceneEntities().size() == session->world().sceneEntities().size() && sameCells(built.looseVoxels(), session->world().looseVoxels()));
}

VX_TEST("example.lamp_sea_and_spray") {
    Player player;
    play::PlayWorld& play = player.play();
    const auto direction = [&] { return glm::vec3(play.pose(named(play, "Beam"))[2]); };
    const auto height = [&] { return play.registry().get<Water>(named(play, "Sea")).waves[0].height; };
    const glm::vec3 before = direction();
    const float calm = height();
    std::size_t spray = 0;
    for (int i = 0; i < 180; ++i) {
        player.step();
        spray = std::max(spray, player.game().particles().size());
    }
    const float turned = glm::degrees(std::acos(std::clamp(glm::dot(glm::normalize(glm::vec2(before.x, before.z)), glm::normalize(glm::vec2(direction().x, direction().z))), -1.0f, 1.0f)));
    CHECK_MSG(std::abs(turned - 90.0f) < 0.5f, "{} degrees in 3 s", turned);
    CHECK_MSG(spray > 100, "{}", spray);
    CHECK(height() > calm);
    player.stop();
}

VX_TEST("example.digging_changes_the_sand") {
    Player player;
    play::PlayWorld& play = player.play();
    CHECK_MSG(play.registry().get<play::CharacterState>(named(play, "Walker")).isOnGround, "it stands at {}", player.feet().y);
    const auto sand = [&] { return play.world().looseVoxels().usage.at(play.world().materialNumber(play.world().materialNamed("Sand"))); };
    player.walkTo(glm::vec2(player.feet().x + 14.0f, player.feet().z + 6.0f)); // away from the path
    const uint64_t before = sand();
    player.input.press(Key::E);
    player.step(3);
    player.input.release(Key::E);
    CHECK_MSG(before - sand() > 60 && before - sand() < 270, "{} voxels", before - sand());
    CHECK(player.game().particles().size() >= 60);
    player.step(30);
    player.stop();
}

VX_TEST("example.door_stairs_and_balcony") {
    Player player(false);
    play::PlayWorld& play = player.play();
    const auto doorAngle = [&] {
        const glm::vec3 along(play.pose(named(play, "Door"))[0]);
        return glm::degrees(std::acos(std::clamp(along.x, -1.0f, 1.0f)));
    };
    CHECK(doorAngle() < 0.1f);
    player.enterTower();
    CHECK_MSG(doorAngle() > 60.0f && std::abs(player.feet().y - kTower.y) < 0.6f, "the door is open by {}, the feet are at {}", doorAngle(), player.feet().y);
    for (int degrees = 20; degrees <= 50 + 4 * 360 + 20; degrees += 12) player.walkTo(Player::inTower(float(degrees), 14.5f), 1.5f);
    CHECK_MSG(std::abs(player.feet().y - (kTower.y + 120.0f)) < 0.6f, "{}", player.feet().y);
    player.walkTo(Player::inTower(100.0f, 16.0f));
    player.walkTo(Player::inTower(100.0f, 29.0f)); // the balcony, all around
    for (int degrees = 100; degrees <= 460; degrees += 15) player.walkTo(Player::inTower(float(degrees), 29.0f));
    CHECK(std::abs(player.feet().y - (kTower.y + 120.0f)) < 0.6f);
    CHECK(doorAngle() < 0.1f); // it has closed again
    player.stop();
}

VX_TEST("example.lift") {
    Player player(false);
    play::PlayWorld& play = player.play();
    player.enterTower();
    player.walkTo({kTower.x, kTower.z}, 1.0f);
    float highest = 0.0f;
    for (int i = 0; i < 60 * 6; ++i) {
        const float above = player.feet().y - glm::vec3(play.pose(named(play, "Lift"))[3]).y;
        CHECK_MSG(above > -0.1f && above < 0.1f, "{} above the lift", above); // it stands on it all the time
        highest = std::max(highest, player.feet().y);
        player.step();
    }
    CHECK_MSG(std::abs(highest - (kTower.y + 120.0f)) < 0.1f, "{}", highest);
    player.walkTo(Player::inTower(100.0f, 15.0f)); // there is a floor
    CHECK(std::abs(player.feet().y - (kTower.y + 120.0f)) < 0.6f);
    player.step(60 * 22); // it goes back by itself
    CHECK(std::abs(play.pose(named(play, "Lift"))[3].y - kTower.y) < 0.1f && std::abs(player.feet().y - (kTower.y + 120.0f)) < 0.6f);
    player.stop();
}

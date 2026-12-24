// What the tests of play mode have in common: a scene with scripts, without files, window or GPU.
#pragma once

#include "test.h"
#include "world_state.h"

#include "play/play_world.h"
#include "play/simulation.h"
#include "script/host.h"
#include "script_lua/lua_script.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vxtest {
using namespace vx;

struct PlayStage {
    World world;
    std::map<std::string, std::string> files; // below scripts/
    script::ScriptLimits limits{.seconds = 0.5};
    std::vector<script::LanguageInfo> languages{script::luaLanguage()};
    std::unique_ptr<play::PlayWorld> play;
    std::unique_ptr<script::ScriptHost> host;
    std::unique_ptr<play::Simulation> simulation;
    InputState input; // for the next step; keys stay held

    Uuid addScript(const std::string& path, const std::string& text) {
        const Uuid id = generateUuid();
        mustApply(world, CreateScript{id, path});
        files[path] = text;
        return id;
    }
    // On an entity of the scene; for a group, on the contents, so on all of its copies.
    void attach(Uuid entity, Uuid script, std::vector<ScriptProperty> properties = {}) {
        const GroupRef* group = world.registry().try_get<GroupRef>(world.find(entity));
        const Uuid owner = group ? group->definition : Uuid{}, id = group ? group->definition : entity;
        updateDerived(world);
        const Scripts* old = world.registry().try_get<Scripts>(world.find(entity));
        Scripts scripts = old ? *old : Scripts{};
        scripts.list.push_back({script, std::move(properties)});
        mustApply(world, SetComponent{id, scripts, owner});
    }
    // An entity that does nothing but run this.
    Uuid run(const std::string& name, const std::string& text) {
        const Uuid entity = addEntity(world, name, {Transform{}});
        attach(entity, addScript(name + ".lua", text));
        return entity;
    }

    void start() {
        updateDerived(world);
        host.reset();
        play = std::make_unique<play::PlayWorld>(world);
        simulation = std::make_unique<play::Simulation>(*play);
        host = std::make_unique<script::ScriptHost>(*play, script::ScriptHost::Desc{.languages = languages,
                                                                                     .source = [this](const std::string& path) -> std::optional<std::string> {
                                                                                         const auto file = files.find(path);
                                                                                         return file == files.end() ? std::nullopt : std::optional(file->second);
                                                                                     },
                                                                                     .limits = limits});
    }
    void step(int frames = 1, float seconds = 1.0f / 60.0f) {
        for (int i = 0; i < frames; ++i) {
            play->setInput(input, seconds);
            host->step(seconds);
            simulation->advance(*play);
            host->report(simulation->takeTouches());
            host->report(simulation->shore());
            input.nextFrame();
        }
    }

    std::vector<std::string> lines(ConsoleLine::Kind kind) const {
        std::vector<std::string> all;
        for (const ConsoleLine& line : host->console())
            if (line.kind == kind) all.push_back(line.text);
        return all;
    }
    std::string printed() const { // everything, one after another
        std::string all;
        for (const ConsoleLine& line : host->console()) {
            if (line.kind != ConsoleLine::Kind::Info) continue;
            for (uint32_t i = 0; i < line.count; ++i) all += (all.empty() ? "" : " ") + line.text;
        }
        return all;
    }
    void checkNoErrors() const {
        for (const ConsoleLine& line : host->console()) CHECK_MSG(line.kind != ConsoleLine::Kind::Error, "{}:{}: {}", line.file, line.line, line.text);
    }
};

} // namespace vxtest

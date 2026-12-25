#include "script/host.h"

#include <algorithm>
#include <format>
#include <set>

namespace vx::script {

namespace {
std::size_t bytesOf(const ScriptValue& value) { // roughly, with everything in it
    std::size_t bytes = sizeof(ScriptValue);
    if (const std::string* text = value.as<std::string>()) bytes += text->size();
    if (const ScriptList* list = value.as<ScriptList>())
        for (const ScriptValue& one : *list) bytes += bytesOf(one);
    if (const ScriptRecord* record = value.as<ScriptRecord>()) {
        for (const std::string& name : record->names) bytes += sizeof(name) + name.size();
        for (const ScriptValue& one : record->values) bytes += bytesOf(one);
    }
    return bytes;
}
} // namespace

const EventInfo& eventInfo(Event event) {
    static const std::vector<EventInfo> kEvents{
        {"start", {}, "Once, before the first update."},
        {"update", {{"dt", ApiType::Number, "seconds since the last frame"}}, "Every frame."},
        {"stop", {}, "When play stops or the object is removed."},
        {"on_touch", {{"other", ApiType::Object, "what it touches"}}, "When a character starts to touch this object, or this character touches another object."},
        {"on_shore", {{"contacts", ApiType::List, "tables with position (a vec3) and strength (how fast the water rises, in voxels per second)"}},
         "When waves reach the shore; for scripts on water. At most 256 contacts per frame."},
        {"on_message", {{"name", ApiType::Text, "chosen by the sender"}, {"value", ApiType::Any, "whatever was sent along"}}, "When a script sends a message to this object."},
        {"on_timer", {{"name", ApiType::Text, "as given to timer.start"}}, "When a timer of this script runs out."},
    };
    return kEvents[std::size_t(event)];
}

const LanguageInfo* languageFor(std::span<const LanguageInfo> languages, std::string_view path) {
    for (const LanguageInfo& language : languages)
        if (path.ends_with(language.extension)) return &language;
    return nullptr;
}

ScriptInfo inspectScript(std::span<const LanguageInfo> languages, const std::string& path, const ScriptSource& source) {
    try {
        const LanguageInfo* language = languageFor(languages, path);
        if (!language) return {{}, "this kind of file is not known"};
        const std::optional<std::string> text = source(path);
        if (!text) return {{}, "the file does not exist"};
        const std::unique_ptr<ScriptLanguage> loader = language->start(nullptr, source, {}, 1);
        return {loader->load(path, *text)->properties(), {}};
    } catch (const ScriptError& error) {
        return {{}, error.line > 0 ? std::format("{}:{}: {}", error.file, error.line, error.what()) : error.what()};
    }
}

ScriptHost::ScriptHost(play::PlayWorld& play, Desc desc) : play_(play), context_{play, *this}, desc_(std::move(desc)), random_(desc_.seed) {
    // All scripts that something in the project has, so that mistakes are reported at once and not in the middle of the game.
    std::set<Uuid> used;
    const auto add = [&](const Scripts* scripts) {
        for (const ScriptUse& use : scripts ? scripts->list : std::vector<ScriptUse>{}) used.insert(use.script);
    };
    for (const auto [entity, scripts] : play_.registry().view<const Scripts>().each()) add(&scripts);
    play_.world().assets().groups.forEach([&](AssetHandle<GroupDefinition>, const AssetInfo&, const GroupDefinition& group) {
        add(componentOf<Scripts>(group.components));
        for (const EntityRecord& child : group.children) add(componentOf<Scripts>(child));
    });
    for (const Uuid script : used) programOf(script);
}

ScriptHost::~ScriptHost() = default;

// ---- which scripts there are ------------------------------------------------------------------------

ScriptProgram* ScriptHost::programOf(Uuid script) {
    if (const auto known = programs_.find(script); known != programs_.end()) return known->second.get();
    std::unique_ptr<ScriptProgram>& program = programs_[script];
    const AssetInfo* info = play_.world().assets().scripts.info(play_.world().assets().scripts.find(script));
    const std::string path = info ? info->name : "?";
    try {
        const LanguageInfo* language = languageFor(desc_.languages, path);
        if (!language) throw ScriptError("this kind of file is not known", path);
        const std::optional<std::string> text = desc_.source(path);
        if (!text) throw ScriptError("the file does not exist", path);
        std::unique_ptr<ScriptLanguage>& adapter = started_[std::string(language->extension)];
        if (!adapter) adapter = language->start(&context_, desc_.source, desc_.limits, desc_.seed);
        program = adapter->load(path, *text);
    } catch (const ScriptError& error) {
        write({.kind = ConsoleLine::Kind::Error, .text = error.what(), .file = error.file.empty() ? path : error.file, .line = error.line, .objectName = {}, .object = {}});
    }
    return program.get();
}

PropertyValue ScriptHost::resolved(Entity entity, const PropertyValue& value) const {
    const Uuid* id = std::get_if<Uuid>(&value);
    if (!id) return value;
    const Entity found = play_.findFrom(entity, *id);
    return found == entt::null ? Uuid{} : play_.idOf(found);
}

std::vector<ScriptProperty> ScriptHost::valuesFor(Entity entity, const ScriptUse& use, const std::vector<PropertyInfo>& known) const {
    std::vector<ScriptProperty> values;
    for (const PropertyInfo& info : known) {
        const auto own = std::find_if(use.properties.begin(), use.properties.end(), [&](const ScriptProperty& p) { return p.name == info.name; });
        const bool fits = own != use.properties.end() && own->value.index() == info.value.index(); // the script may have changed since
        values.push_back({info.name, resolved(entity, fits ? own->value : info.value)});
    }
    return values;
}

void ScriptHost::addScriptsOf(Entity entity) {
    const Scripts* scripts = play_.registry().try_get<Scripts>(entity);
    if (!scripts) return;
    const play::ObjectId object = play_.idOf(entity);
    const std::vector<ScriptUse> list = scripts->list;
    for (uint32_t index = 0; const ScriptUse& use : list) {
        ScriptProgram* program = programOf(use.script);
        if (!program) continue;
        auto added = std::make_unique<Instance>();
        added->object = object;
        added->script = use.script;
        added->index = index++;
        added->properties = &program->properties();
        added->program = program;
        try {
            added->instance = program->create(object, valuesFor(entity, use, program->properties()));
        } catch (const ScriptError& error) {
            fail(*added, error);
            continue;
        }
        byObject_.emplace(object, added.get());
        instances_.push_back(std::move(added));
    }
}

void ScriptHost::findNewScripts() {
    if (structure_ == play_.world().structure()) return;
    structure_ = play_.world().structure();
    for (const SceneTree::Node& node : play_.world().tree().nodes)
        if (play_.registry().all_of<Scripts>(node.entity) && seen_.insert(play_.idOf(node.entity)).second) addScriptsOf(node.entity);
    for (const std::unique_ptr<Instance>& instance : instances_) instance->order = play_.registry().get<TreeNode>(play_.find(instance->object)).index;
    std::stable_sort(instances_.begin(), instances_.end(), [](const auto& a, const auto& b) { return a->order < b->order; });
}

// ---- running them --------------------------------------------------------------------------------------

void ScriptHost::run(Instance& instance, Event event, std::span<const ScriptValue> arguments) {
    if (instance.hasFailed || !instance.program->handles(event)) return;
    Instance* const before = std::exchange(running_, &instance);
    try {
        instance.instance->call(event, arguments);
    } catch (const ScriptError& error) {
        fail(instance, error);
    }
    running_ = before;
}

void ScriptHost::fail(Instance& instance, const ScriptError& error) {
    instance.hasFailed = true; // this script on this object; everything else goes on (design v3 4.6)
    const Entity entity = play_.find(instance.object);
    const AssetInfo* script = play_.world().assets().scripts.info(play_.world().assets().scripts.find(instance.script));
    write({.kind = ConsoleLine::Kind::Error,
           .text = error.what(),
           .file = error.file.empty() && script ? script->name : error.file,
           .line = error.line,
           .objectName = entity == entt::null ? "" : nameOf(play_.registry(), entity),
           .object = instance.object});
}

void ScriptHost::step(float seconds) {
    time_ += seconds;
    findNewScripts();
    const std::size_t count = instances_.size(); // objects that are created now start in the next frame
    for (std::size_t i = 0; i < count; ++i)
        if (!std::exchange(instances_[i]->isStarted, true)) run(*instances_[i], Event::Start, {});

    // What is sent from here on arrives in the next frame, so that two scripts cannot keep each other busy forever.
    const std::vector<Waiting> waiting = std::exchange(waiting_, {});
    messageBytes_ = 0;
    for (const Waiting& one : waiting) {
        std::vector<Instance*> receivers; // in the order of the inspector
        const auto [first, last] = byObject_.equal_range(one.object);
        for (auto it = first; it != last; ++it) receivers.push_back(it->second);
        std::sort(receivers.begin(), receivers.end(), [&](const Instance* a, const Instance* b) { return a->index < b->index; });
        for (Instance* receiver : receivers) run(*receiver, one.event, one.arguments);
    }
    for (std::size_t i = 0; i < count; ++i) {
        std::vector<Timer> due;
        std::erase_if(instances_[i]->timers, [&](const Timer& timer) {
            if (timer.due > time_) return false;
            due.push_back(timer);
            return true;
        });
        std::stable_sort(due.begin(), due.end(), [](const Timer& a, const Timer& b) { return a.due < b.due; });
        for (const Timer& timer : due) run(*instances_[i], Event::Timer, std::vector<ScriptValue>{ScriptValue(timer.name)});
    }
    const ScriptValue dt(seconds);
    for (std::size_t i = 0; i < count; ++i) run(*instances_[i], Event::Update, {&dt, 1});
    play_.finishEdits();
    removeObjects();
}

void ScriptHost::removeObjects() {
    for (bool again = play_.hasRemoved(); again;) { // stop() may remove more
        again = false;
        for (const Entity entity : play_.removedOnes()) {
            const auto [first, last] = byObject_.equal_range(play_.idOf(entity));
            for (auto it = first; it != last; ++it) {
                if (std::exchange(it->second->isStopped, true)) continue;
                again = true;
                if (it->second->isStarted) run(*it->second, Event::Stop, {});
            }
        }
    }
    if (!play_.hasRemoved()) return;
    std::set<Instance*> gone;
    for (const Entity entity : play_.removedOnes()) {
        const auto [first, last] = byObject_.equal_range(play_.idOf(entity));
        for (auto it = first; it != last; ++it) gone.insert(it->second);
        byObject_.erase(first, last);
    }
    std::erase_if(instances_, [&](const std::unique_ptr<Instance>& instance) { return gone.contains(instance.get()); });
    play_.removeNow();
}

void ScriptHost::stop() {
    for (std::size_t i = 0; i < instances_.size(); ++i)
        if (instances_[i]->isStarted && !std::exchange(instances_[i]->isStopped, true)) run(*instances_[i], Event::Stop, {});
}

void ScriptHost::post(play::ObjectId object, Event event, std::vector<ScriptValue> arguments) {
    if (byObject_.contains(object)) waiting_.push_back({object, event, std::move(arguments)});
}

void ScriptHost::send(play::ObjectId object, const std::string& name, ScriptValue value) {
    if (!byObject_.contains(object)) return;
    const std::size_t bytes = sizeof(Waiting) + sizeof(ScriptValue) + name.size() + bytesOf(value);
    if (bytes > desc_.limits.values - std::min(messageBytes_, desc_.limits.values))
        throw ScriptError(std::format("object:send: all messages of one frame together can take at most {} MiB", desc_.limits.values >> 20));
    messageBytes_ += bytes;
    std::vector<ScriptValue> arguments;
    arguments.emplace_back(name);
    arguments.push_back(std::move(value));
    post(object, Event::Message, std::move(arguments));
}

void ScriptHost::report(const std::vector<play::Touch>& touches) {
    for (const play::Touch& touch : touches) {
        const play::ObjectId character = play_.idOf(touch.character), other = play_.idOf(touch.other);
        post(other, Event::Touch, {character});
        post(character, Event::Touch, {other});
    }
}

void ScriptHost::report(const std::vector<play::ShoreContact>& contacts) {
    static const std::vector<std::string> kNames{"position", "strength"};
    for (std::size_t first = 0; first < contacts.size();) {
        const Entity water = contacts[first].water;
        const play::ObjectId object = play_.idOf(water);
        const bool isHeard = byObject_.contains(object);
        ScriptList list;
        for (; first < contacts.size() && contacts[first].water == water; ++first)
            if (isHeard) list.push_back(ScriptRecord{kNames, {contacts[first].position, contacts[first].strength}});
        if (isHeard) post(object, Event::Shore, std::vector<ScriptValue>(1, ScriptValue(std::move(list)))); // one argument; {list} could also mean the list itself
    }
}

// ---- the inspector during play ---------------------------------------------------------------------------

void ScriptHost::showProperties(play::ObjectId object) {
    const Entity entity = play_.find(object);
    const Scripts* scripts = entity == entt::null ? nullptr : play_.registry().try_get<Scripts>(entity);
    if (!scripts) return;
    Scripts now = *scripts;
    const auto [first, last] = byObject_.equal_range(object);
    for (ScriptUse& use : now.list) {
        const auto it = std::find_if(first, last, [&](const auto& entry) { return entry.second->script == use.script; });
        if (it == last || it->second->hasFailed) continue;
        for (const PropertyInfo& info : *it->second->properties) {
            const std::optional<PropertyValue> value = it->second->instance->property(info);
            const auto known = std::find_if(use.properties.begin(), use.properties.end(), [&](const ScriptProperty& p) { return p.name == info.name; });
            if (!value) continue;
            if (*value == info.value && known != use.properties.end()) use.properties.erase(known);
            else if (*value != info.value && known != use.properties.end()) known->value = *value;
            else if (*value != info.value) use.properties.push_back({info.name, *value});
        }
    }
    if (!(now == *scripts)) play_.registry().replace<Scripts>(entity, std::move(now));
}

void ScriptHost::takeProperties(play::ObjectId object) {
    const Entity entity = play_.find(object);
    const Scripts* scripts = entity == entt::null ? nullptr : play_.registry().try_get<Scripts>(entity);
    if (!scripts) return;
    const auto [first, last] = byObject_.equal_range(object);
    for (const ScriptUse& use : scripts->list) {
        const auto it = std::find_if(first, last, [&](const auto& entry) { return entry.second->script == use.script; });
        if (it == last || it->second->hasFailed) continue;
        for (const ScriptProperty& wanted : valuesFor(entity, use, *it->second->properties)) {
            const auto info = std::find_if(it->second->properties->begin(), it->second->properties->end(), [&](const PropertyInfo& p) { return p.name == wanted.name; });
            if (const std::optional<PropertyValue> now = it->second->instance->property(*info); now && *now != wanted.value) it->second->instance->setProperty(wanted.name, wanted.value);
        }
    }
}

// ---- for the API --------------------------------------------------------------------------------------------

void ScriptHost::write(ConsoleLine line) {
    line.time = time_;
    ++linesWritten_;
    if (!console_.empty()) {
        ConsoleLine& last = console_.back();
        if (last.kind == line.kind && last.text == line.text && last.file == line.file && last.line == line.line && last.object == line.object) {
            ++last.count;
            last.time = line.time;
            return;
        }
    }
    constexpr std::size_t kMostLines = 2000;
    if (console_.size() == kMostLines) console_.pop_front();
    console_.push_back(std::move(line));
}

void ScriptHost::print(ConsoleLine::Kind kind, const std::string& text) {
    constexpr std::size_t kLongest = 4000;
    ConsoleLine line{.kind = kind, .text = text.size() > kLongest ? text.substr(0, kLongest) + "..." : text, .file = {}, .objectName = {}, .object = {}};
    if (running_) {
        const AssetInfo* script = play_.world().assets().scripts.info(play_.world().assets().scripts.find(running_->script));
        line.file = script ? script->name : "";
        line.object = running_->object;
        if (const Entity entity = play_.find(running_->object); entity != entt::null) line.objectName = nameOf(play_.registry(), entity);
    }
    write(std::move(line));
}

void ScriptHost::startTimer(const std::string& name, double seconds) {
    constexpr std::size_t kMostTimers = 1000;
    constexpr std::size_t kLongestName = 1000;
    if (name.size() > kLongestName) throw ScriptError(std::format("the name of a timer can have at most {} characters", kLongestName));
    stopTimer(name);
    if (running_->timers.size() >= kMostTimers) throw ScriptError(std::format("a script can have at most {} timers", kMostTimers));
    running_->timers.push_back({name, time_ + seconds});
}

void ScriptHost::stopTimer(const std::string& name) {
    std::erase_if(running_->timers, [&](const Timer& timer) { return timer.name == name; });
}

} // namespace vx::script

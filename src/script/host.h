// Runs the scripts of the scene (design v3 3.3, 4.3): which ones there are, when each function is called, what they
// say to each other, and what happens when one of them fails.
#pragma once

#include "core/play_info.h"
#include "play/simulation.h"
#include "script/language.h"

#include <deque>
#include <map>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vx::script {

class ScriptHost {
public:
    struct Desc {
        std::vector<LanguageInfo> languages;
        ScriptSource source; // read once per file
        ScriptLimits limits;
        uint64_t seed = 1; // of the random numbers. The same seed and input give the same result
    };
    ScriptHost(play::PlayWorld& play, Desc desc);
    ~ScriptHost();

    // Phase 4: start() of new objects, then what has happened since the last time, then update().
    void step(float seconds);
    void stop(); // the end of play: stop() of everything

    // Something for all scripts on an object; they get it in the next step().
    void post(play::ObjectId object, Event event, std::vector<ScriptValue> arguments);
    void send(play::ObjectId object, const std::string& name, ScriptValue value); // on_message; ScriptError if too much is waiting
    void report(const std::vector<play::Touch>& touches); // to both sides: on_touch
    void report(const std::vector<play::ShoreContact>& contacts); // to the water: on_shore, all at once

    double time() const { return time_; } // since play started, without pauses
    const std::deque<ConsoleLine>& console() const { return console_; }
    uint64_t linesWritten() const { return linesWritten_; } // in total
    std::size_t scriptCount() const { return instances_.size(); }

    // For the inspector: the properties of an object as they are now, written into its Scripts component; and back,
    // after the inspector has changed the component.
    void showProperties(play::ObjectId object);
    void takeProperties(play::ObjectId object);

    // ---- for the API --------------------------------------------------------------------------------
    RenderSettings& graphics() { return graphics_; }
    std::mt19937_64& random() { return random_; }
    void print(ConsoleLine::Kind kind, const std::string& text); // in the name of the script that is running
    void startTimer(const std::string& name, double seconds);
    void stopTimer(const std::string& name);

private:
    struct Timer {
        std::string name;
        double due;
    };
    struct Instance {
        play::ObjectId object;
        Uuid script;
        const std::vector<PropertyInfo>* properties = nullptr;
        ScriptProgram* program = nullptr;
        std::unique_ptr<ScriptInstance> instance;
        std::vector<Timer> timers;
        bool isStarted = false, isStopped = false, hasFailed = false;
        uint32_t order = 0; // in the Scene panel
        uint32_t index = 0; // among the scripts of the object
    };
    struct Waiting {
        play::ObjectId object;
        Event event;
        std::vector<ScriptValue> arguments;
    };

    ScriptProgram* programOf(Uuid script); // nullptr: it cannot be used; the reason is in the console
    void findNewScripts();
    void addScriptsOf(Entity entity);
    void run(Instance& instance, Event event, std::span<const ScriptValue> arguments);
    void fail(Instance& instance, const ScriptError& error);
    void removeObjects();
    void write(ConsoleLine line);
    PropertyValue resolved(Entity entity, const PropertyValue& value) const; // which object is meant
    std::vector<ScriptProperty> valuesFor(Entity entity, const ScriptUse& use, const std::vector<PropertyInfo>& known) const;

    play::PlayWorld& play_;
    ApiContext context_;
    Desc desc_;
    RenderSettings graphics_;
    std::mt19937_64 random_;
    std::map<std::string, std::unique_ptr<ScriptLanguage>, std::less<>> started_; // by extension
    std::map<Uuid, std::unique_ptr<ScriptProgram>> programs_; // by script; nullptr: cannot be used
    std::vector<std::unique_ptr<Instance>> instances_; // in the order of the Scene panel
    std::unordered_multimap<play::ObjectId, Instance*> byObject_;
    std::unordered_set<play::ObjectId> seen_; // objects whose scripts were started, or could not be
    std::vector<Waiting> waiting_;
    std::size_t messageBytes_ = 0; // of the messages in it
    Instance* running_ = nullptr;
    std::deque<ConsoleLine> console_;
    uint64_t linesWritten_ = 0, structure_ = ~uint64_t{0};
    double time_ = 0.0;
};

} // namespace vx::script

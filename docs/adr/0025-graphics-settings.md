# 0025: Graphics settings are per-user data, separate from the scene

**Decision.** Resolution, reflections, step limits and vsync live in `GraphicsSettings` (`core/settings.h`),
outside the World. They are saved in the user's preferences folder, not in the project, and are not undoable.
Command-line options override them for one run and are never saved.

**Why.** How fast a machine is has nothing to do with the scene. A project from a colleague must not turn on
reflections on a slow laptop, and undoing an edit must not change the resolution.

**Consequences**

- `maxSteps` moved out of the scene. Scenes contain only what belongs to the picture.
- The tab is generated from `visit()`: a new option is one field and one help text.
- `Renderer::apply()` does the least that a change needs. Most options are values the shader reads every
  frame; `reflections` is compiled into the pipeline, so changing it waits for the GPU once.
- A damaged settings file is replaced by the defaults, field by field, and never stops the start.

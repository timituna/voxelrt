# 0039: One language-neutral script API with generated bindings (design v3 4.1)

**Decision.** `src/script/api*.cpp` contains one list of everything that scripts can do. An entry has a name, typed
parameters, a description and the function itself. Values are `ScriptValue`: nothing, yes/no, number, text, `vec2`,
`vec3`, object, list or table. The functions in Lua, the [reference](../script-reference.md) and the definitions for code
completion are made from this list. The fields of components come from the lists in `core/reflect.h`, which already drive
the Inspector and the files.

**Why.** A new function is one entry, and its documentation cannot be missing or out of date. Lua appears only in
`src/script_lua`, so other languages can follow.

**Consequences**

- A language implements three small classes, `ScriptLanguage`, `ScriptProgram` and `ScriptInstance`. A tiny language that
  exists only in the tests proves that this is enough, and that scripts of both can work together.
- Scripts work together through messages of the engine, never by calling each other.
- `ObjectId` is a safe handle. Whoever uses one of a removed object gets an error in the script.
- Fields have names for scripts: angles are in degrees, materials and choices are texts, `fovY` is `fov_y`.
- Projects contain the version of the API that they were made for. It goes up when something breaks old scripts.

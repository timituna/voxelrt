# 0037: Semantic versioning

**Decision.** From 0.4.1 on, versions follow [Semantic Versioning 2.0.0](https://semver.org): `MAJOR.MINOR.PATCH`.
Version 1.0.0 is released only when the project owner decides so. Until then, the first number stays 0, whatever is
added or changed.

| Number | Goes up for |
|---|---|
| `PATCH`, such as 0.4.1 to 0.4.2 | Corrections and better performance, with nothing new to use |
| `MINOR`, such as 0.4.2 to 0.5.0 | New features. Before 1.0.0 also anything incompatible |
| `MAJOR` | After 1.0.0: anything incompatible |

**What "compatible" is about.** What people and scripts depend on: project files and the command line. A new version of
the project files is always at least a `MINOR` step, because older programs cannot open the result. The C++ code is not a
library, so changes in it do not count.

**Consequences**

- The version is in one place, `project(... VERSION ...)` in `CMakeLists.txt`. `voxel-app --version` prints it.
- The file formats keep their own counters. They do not follow the version of the program.
- The names "v1", "v2", "v2.5" and "v3" in the documents are parts of the design, not versions: v1 is 0.1.0, v2 is 0.2.0,
  v2.5 is 0.4.0, and v3 is 0.5.0.

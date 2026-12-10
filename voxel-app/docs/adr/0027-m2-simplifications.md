# ADR 0027 — Simplifications taken to reach M2 quickly

* Status: accepted, temporary (each item names when it goes away)
* Date: 2026-12-11

| Design | Now | Replaced at |
|---|---|---|
| Dirty 32³ chunks uploaded per frame through a staging ring (§5.7, §9) | A changed model is re-uploaded whole, after `vkDeviceWaitIdle`, through a one-shot staging buffer | M3 (voxel editing) |
| Vulkan-Headers pinned via FetchContent (§11.1) | Headers and loader from the installed Vulkan SDK (`find_package(Vulkan)`), vk-bootstrap v1.4.363 matches SDK 1.4.363 | M4 (CI) |
| Scene tree with add/delete/reparent, inspector over `visit()` (F2) | Read-only Scene list; `visit()` exists and is tested but no inspector yet | M3 |
| `--self-test` (§7.1) | `--list-devices` + headless golden tests in ctest | M4 |
| `imgui.ini` layout persistence | Default docking layout rebuilt every start (`IniFilename = nullptr`) | when users ask |
| Accumulation runs forever | Stops after 1024 samples until the camera or scene changes (GPU idles) | — (kept) |

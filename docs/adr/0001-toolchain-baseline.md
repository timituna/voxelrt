# ADR 0001 — Toolchain baseline: floors, not equalities

* Status: accepted
* Date: 2026-11-30

## Context

Three developers on Fedora 45 and two Ubuntu 24.04 machines, NVIDIA GPUs of
different generations, distros that package SDL3/Vulkan/CUDA at different ages.
We need builds to be reproducible without forcing every machine onto identical
driver/toolkit versions (which are tied to kernels, GPUs and distro archives).

## Decision

1. Pin the **build-time** artifacts: CUDA toolkit major/minor (13.0 baseline; CI
   pins 13.0), Vulkan SDK (1.4.363.1, per-user), SDL3 (3.4.20, vendored static).
2. Treat **runtime** components as floors: driver >= 580.178.04, Vulkan loader
   >= 1.3.275, Vulkan ICD from the driver, API target 1.3.
3. Every machine reports its actuals in `docs/env/`; `--self-test` is the arbiter,
   not a wiki page.
4. Bigger numbers on the right side of the dependency are always allowed; CI pins
   the floor so nobody accidentally depends on newer APIs.

## Consequences

* Ubuntu 24.04 (no SDL3 package, Vulkan 1.3.275) works without distro upgrades.
* The 580-driver machine runs 13.0 builds natively and 13.4 builds via minor
  version compatibility (real SASS required — our presets guarantee it).
* Bumping a component is a one-PR change with self-test evidence from all machines.

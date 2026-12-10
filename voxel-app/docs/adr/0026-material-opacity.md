# ADR 0026 — `opacity` in the material model

* Status: accepted (extends design v0.8 §5.6 `gpu::Material`, §6.5)
* Date: 2026-12-11

## Context

The scenes need semi-transparent water. The design's material has albedo,
roughness, metallic and emission only.

## Decision

`gpu::Material` gains `float opacity` (24 → 28 bytes): 1 = solid, 0 = clear.
In `integrator.glsl` a transparent surface adds its environment reflection
(Fresnel-weighted), scales its diffuse terms by opacity, and the path continues
straight through it, tinted by `mix(1, albedo, opacity) * (1 − opacity)`.
Neighbouring cubes with the same transparent material form one volume: the ray
inside skips cubes of that material, so no inner faces appear. Shadow rays are
tinted the same way; AO rays ignore transparent cubes.

## Consequences

* Water, glass and ice are parameter values, not new material types.
* No refraction, no depth-dependent absorption (tint once per volume).
* Transparent surfaces reflect only the sky, not other cubes.
* Each transmission is one of the integrator's `kMaxEvents` (6) events.

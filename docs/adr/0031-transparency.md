# 0031: Transparency: straight rays with distance-based tint

**Decision.** A ray goes straight through a transparent material. What is left of the light after a distance is
`albedo ^ (distance / tintDistance)` per colour. Shadow rays return a colour, so red glass casts red light.
There is no bending and no blur.

**Why.** It looks right for windows and water, costs little, and is deterministic, so the image does not get
noisier.

**Consequences**

- Only a change of material is a surface. Voxels of the same material are one solid, also across two palette
  slots or two models that touch. The traversal therefore knows the material the ray is in.
- At most `maxTransparentSurfaces` per ray (a setting, 8). The next one is drawn as opaque.
- Scenes without transparent materials do not pay for it: the code is in a second variant of the pipeline,
  which is made and used only while a visible model contains such a material.
- Light that would add less than `kUnseen` to a pixel is not looked for (since 0.5.2). What counts is the light that would
  arrive, not the share that is left: a very bright lamp still shines through very dark glass.
- Ambient occlusion ignores transparent voxels, and reflection rays see them as opaque.
- Where groups overlap, a cell belongs to one of them (design v2.5 3.3). Rays inside of glass follow this, too: what the
  glass covers is not there, in the image, in shadows and in reflections. Until 0.5.0, a solid voxel in the same cells
  was seen inside of the glass, and disappeared when both were ungrouped. Only groups with something transparent of a
  higher place in the order over them have to look for that.
- For refraction later: `directionAfter()` in `transparency.glsl` returns the new direction, and materials need
  a refractive index, which means a new file version.

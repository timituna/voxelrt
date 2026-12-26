# 0047: Two real-time modes, and Capture as the reference

**Decision.** There are two ways to show the scene while working and playing: *Fast*, as before, and *Path traced*. Each
has settings of its own. A third way, *Capture*, takes its time for one picture and is what the other two are compared
with.

**Why.** Light that bounces costs several times as much as light that comes straight from a lamp. Somebody who builds a
large scene needs the quick picture, and somebody who looks at the result wants the good one. With settings for each
mode, switching between them changes nothing that has to be put back afterwards.

**Consequences**

- Every feature has to work in both modes, or its setting says which one it belongs to.
- *Fast* does not try to look like *Path traced*. Its even light from all sides stays, with ambient occlusion.
- Old projects look the same in *Fast*.

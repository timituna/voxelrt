# 0049: Main lights are calculated exactly, all others are chosen at random

**Decision.** In Path traced mode, the sun and up to 16 lamps that are marked as *Important* are main lights. How bright they are is
calculated for every pixel, and only their soft shadows are random. Of all other lights, a few are chosen for each pixel.

**Why.** Light that comes from earlier frames trails behind a lamp that turns. For the lamp of a lighthouse, that would be the first
thing to be seen. A ray for every lamp is exact, too, but its cost has no limit.

**Consequences**

- If more lamps are marked than the setting *Main lamps* allows, the strongest at the camera are main lights. Another one takes the
  place only if it is 1.3 times as strong, and both change gradually within half a second. The Stats panel shows how many are marked
  and used.
- With up to 16 other lights, all of them are looked at before one is chosen. With more, there is a list of 16 candidates for each
  region of 32³ voxels around the camera. The design wanted the 32 strongest of each region. The candidates are drawn at random
  instead, more often if they are strong there, and their weight makes up for it. So no light is lost, and nothing has to be sorted.
- The shadows of all main lights are filtered together, apart from other light.
- At bounces, one light of either kind is chosen.
- Fast mode does not choose: it uses the nearest lamps up to a limit, as before.

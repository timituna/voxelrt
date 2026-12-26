# 0055: Caustics: a map that repeats for water, photons for glass and metal

**Decision.** The patterns under rippled water come from a map for each water, kind of light and depth. It repeats like the ripples,
every 64 voxels. The patterns of glass and shiny metal come from photons: bits of light that are sent from the main lights to
these materials and counted where they fall. In Path traced mode, both are switches that are off by default, and photons are marked
as experimental. In Capture, both are on.

**Why.** Paths from the camera almost never find light that something has gathered into a line. On a sea, photons would be far too
few for each voxel, but a map that repeats needs no more than 64 × 64 voxels. Glass and metal are small and do not repeat, so
photons are enough for them.

**Consequences**

- The map has no grain and costs the same for every sea. It is right for the sun. For lamps, it takes the light as if it came from
  straight above.
- Capture uses the map for water, too. The design wanted photons there. The map is already free of grain, and on a sea of 1024 ×
  1024 voxels, photons would need thousands of samples.
- Photons are counted in squares on the faces of the voxels, in a hash table on the graphics card. It takes 56 MB in real time.
  The squares are as fine as so many photons can show, 8 along a voxel at most. In Capture they get smaller with every sample.
- Each part of a material that lies in one chunk is a target of its own. Photons are shared among the targets by how much light
  arrives there. One that meets the material of another target first does not count, so overlapping boxes add nothing twice.
- **Nothing is counted twice.** Straight light that comes through such a material is left out by as much as photons bring instead,
  and the highlight of a mirror is left out where a photon has the same way. Tests compare flat glass with straight light, and
  metal with what paths find after a long time. Both agree within 1 of 255.
- Far away from the camera, photons and straight light change places gradually.
- Squares that something has just made begin dark and get brighter over 16 frames. While things move, the mean is over 3 frames.
  After a jump, or when something is added or removed, it starts again.
- The table is made anew in every frame. In a table that only loses entries, places would be lost, and which photon gets the last
  one would depend on the order of the threads. Now the same scene always gives the same picture.
- Only surfaces with a colour of their own show the patterns. Haze and the inside of glass do not.

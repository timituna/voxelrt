# 0056: Water is cheaper: coarser levels, and light on its surface

**Decision.** The heights of water have the lowest and the highest place not only for blocks of 8 × 8 columns, but also
for 32 × 32, 128 × 128 and 512 × 512. Light that the surface itself reflects gets a shadow only from the sun, unless the
user wants it from all lights or from none.

**Why.** Views over the sea are the slowest ones. Every pixel there traces the way to the surface, the ground below, and
the light for both.

**Consequences**

- A ray that begins outside of the water starts with the largest blocks. One that begins on its surface starts with the
  smallest, because it would go down through all levels at once.
- The picture does not change by the levels, bit by bit. On the CPU renderer no gain could be measured with the sea of the
  example, which is only 1024 columns wide.
- The setting is called *Shadows on water*. *All lights* is what 0.5.2 did.

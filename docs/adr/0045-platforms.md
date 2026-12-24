# 0045: Characters are positioned relative to the platform they stand on (design v3 7.2)

**Decision.** A character remembers the group that it stands on, and its place in the coordinates of that group. Every step
begins by putting it back to this place, wherever the group is now. Then it walks and falls.

**Why.** Adding the speed of the ground leaves small errors in every step. The character would slide off a lift that turns
and tremble on one that goes down. This way there is no error, at any frame rate.

**Consequences**

- It works for groups in groups, for turning ones, and for a script that puts a lift somewhere else at once.
- A character that jumps keeps the speed of what it left.
- Ground that tilts turns the place where the character stands, and never the character itself.
- `character.standing_on` and `character.velocity` tell scripts what happens.

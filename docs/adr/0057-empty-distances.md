# 0057: Empty blocks know how far the space around them is empty

**Decision.** The entry of each empty region, chunk and brick has the size of an empty box around it: how many blocks it goes on in
each of the six directions, 5 bits each. A ray crosses the box in one step. The entries were there before and had nothing in them.

**Why.** Most steps of a ray cross empty space. This helps every ray in every scene on every card, and there is still only one way
to trace.

**Consequences**

- The picture is the same bit by bit. Distances always come from the planes of the cells, so it does not matter how the space between
  them was crossed.
- The box of a chunk ends with its region, and that of a brick with its chunk. So an edit changes the boxes of one page of the table,
  and chunks that several volumes share stay shared.
- Which bricks of a chunk are empty is in the same place as their boxes. The mask that said so before is gone from the graphics card.
- With more than 4096 regions, their boxes reach at most three regions in each direction. Finding them would take too long.
- On the CPU renderer, the first surfaces take 16 to 29 % less time, and path tracing in the lighthouse 14 % ([numbers](../perf.md)).

# Space

`box.space` (`BoxSpace`, `include/box/space.h`, `src/space`) keeps rooms apart. A space is an
extruded 2D outline (`VisSpace`). Spaces may share a position, as a ship's hold and the sea it
floats in do: what tells them apart is which space owns an entity, not where it stands. Portals
([portal.md](portal.md)) connect spaces; this module does not know about them. The components and
their fields are documented in the header; this page is for a feature that has to respect spaces.

Scripts that use these components need `using box.space`.

## What owns an entity

An entity belongs to the target of its own `(InSpace, space)`, or else of its nearest ancestor
that has one. An entity under a `VisSpace` (or an opening, `VisPortal`) with no `InSpace` closer
belongs to that space (or to both sides of the opening). Anything else belongs to the outdoors,
wherever it stands.

```
hall {
  VisSpace: {shape: [{-6, 0}, {6, 0}, {6, 10}, {-6, 10}], height: 5}
  lamp { Position: {0, 4, 5} }         // the hall owns it: it is under the hall
}
desk : Desk { Position: {3.5, 0, 2.5}; (InSpace, hall) }
```

An actor (`PortalActor`, a camera or a character) has its `InSpace` kept by box.portal: found
from its position when it appears, changed where it passes an open portal or a warp, removed when
it walks outdoors.

## The space of an entity

```c
ecs_entity_t space = box_space_of(world, e);   /* 0 for the outdoors */
```

This is the space views, collision and picking treat the entity as part of. An entity in an
opening (a door frame) belongs to both spaces of the opening; `box_space_of` gives the one in
front of it, and `box_space_admits` tells whether either side owns it.

`box_space_at(world, scene, p)` is something else: the space whose outline holds a point (the
lowest when several do). Use it to place something new, then give it an `InSpace`.

## Respecting isolation in a new system

A system that finds candidates by position (a query, a BVH, a ray, a radius) asks for each
candidate whether it belongs to the space it works in:

```c
if (!box_space_admits(world, space, candidate)) {
    continue;   /* in another space that shares this position */
}
```

That is all it takes to keep coincident spaces apart without knowing about portals. It admits
what the space owns, what stands in an opening of the space, and an entity whose owner the index
does not know yet. Character collision and picking test the same rule; they keep the index at
hand instead of looking it up for each candidate.

The space a system works in is usually that of an entity: `box_space_of(world, actor)`.

## Things in a space

There is no query of its own: take any query and keep what `box_space_admits` admits.

```c
ecs_iter_t it = ecs_each(world, Position);

while (ecs_each_next(&it)) {
    for (int32_t i = 0; i < it.count; i ++) {
        if (box_space_admits(world, hold, it.entities[i])) {
            /* it.entities[i] is in the hold */
        }
    }
}
```

A query term on `(InSpace, hold)` alone finds only the entities that name the hold themselves, not
those under the hold or under one of them.

## Entering and leaving

`InSpace` is exclusive: when an actor crosses from one space into another, box.portal replaces
its pair, which removes `(InSpace, old)` and adds `(InSpace, new)`. An observer of both events is
the enter and leave hook:

```c
static void crossed(ecs_iter_t *it) {
    ecs_entity_t space = ecs_pair_second(it->world, ecs_field_id(it, 0));
    /* it->event is EcsOnAdd on entering space, EcsOnRemove on leaving it */
}

ecs_observer(world, {
    .query.terms = {
        { .id = ecs_pair(InSpace, EcsWildcard) },
        { .id = PortalActor, .inout = EcsInOutFilter }
    },
    .events = { EcsOnAdd, EcsOnRemove },
    .callback = crossed
});
```

- Walking outdoors removes the pair and adds none; walking in from outdoors adds one. The
  outdoors itself has no event.
- Only entities that carry their own `InSpace` get events, not what they carry under them.
- Without the `PortalActor` term the observer also sees authored `(InSpace, x)` pairs when a
  scene loads, feed cameras (box.portal), and pairs removed by deletion.

## Streaming

A space with a `SpaceSource` streams its content in and out; `SpaceStatus` says how far it is
loaded. An actor never enters a space that is not Loaded. See [portal.md](portal.md#streaming)
and [streaming.md](streaming.md).

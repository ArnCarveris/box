# Sectors

A sector (`Sector`, in `box.view`: `include/box/scene.h`, `src/view/sector*`) is a part of a scene
that owns what stands in it: an extruded 2D outline. Sectors may share a position, as a ship's hold
and the sea it floats in do: what tells them apart is which sector owns an entity, not where it
stands. Portals ([portal.md](portal.md)) connect sectors; this module does not know about them. The
components and their fields are documented in the header; this page is for a feature that has to
respect sectors.

A sector is not a `Scene`: it is drawn in one view with the scene around it, with the lights and
the shader features of that scene ([view.md](view.md#scene)). So an entity has two answers:
`box_view_scene_of` gives the scene that is drawn (its nearest ancestor with `Scene`), and
`box_view_sector_of` the sector of that scene it is in.

Scripts that use these components need `using box.view`.

## What owns an entity

An entity belongs to the target of its own `(InSector, sector)`, or else of its nearest ancestor
that has one. An entity under a `Sector` (or an opening, `VisPortal`) with no `InSector` closer
belongs to that sector (or to both sides of the opening). Anything else belongs to the outdoors,
wherever it stands.

```
hall {
  Sector: {shape: [{-6, 0}, {6, 0}, {6, 10}, {-6, 10}], height: 5}
  lamp { Position: {0, 4, 5} }         // the hall owns it: it is under the hall
}
desk : Desk { Position: {3.5, 0, 2.5}; (InSector, hall) }
```

An actor (`PortalActor`, a camera or a character) has its `InSector` kept by box.portal: found
from its position when it appears, changed where it passes an open portal or a warp, removed when
it walks outdoors.

## The sector of an entity

```c
ecs_entity_t sector = box_view_sector_of(world, e);   /* 0 for the outdoors */
```

This is the sector views, collision and picking treat the entity as part of. An entity in an
opening (a door frame) belongs to both sectors of the opening; `box_view_sector_of` gives the one in
front of it, and `box_view_sector_admits` tells whether either side owns it.

`box_view_sector_at(world, scene, p)` is something else: the sector whose outline holds a point (the
lowest when several do). Use it to place something new, then give it an `InSector`.

## Respecting isolation in a new system

A system that finds candidates by position (a query, a BVH, a ray, a radius) asks for each
candidate whether it belongs to the sector it works in:

```c
if (!box_view_sector_admits(world, sector, candidate)) {
    continue;   /* in another sector that shares this position */
}
```

That is all it takes to keep coincident sectors apart without knowing about portals. It admits
what the sector owns, what stands in an opening of the sector, and an entity whose owner the index
does not know yet. Character collision and picking test the same rule; they keep the index at
hand instead of looking it up for each candidate.

The sector a system works in is usually that of an entity: `box_view_sector_of(world, actor)`.

## Things in a sector

There is no query of its own: take any query and keep what `box_view_sector_admits` admits.

```c
ecs_iter_t it = ecs_each(world, Position);

while (ecs_each_next(&it)) {
    for (int32_t i = 0; i < it.count; i ++) {
        if (box_view_sector_admits(world, hold, it.entities[i])) {
            /* it.entities[i] is in the hold */
        }
    }
}
```

A query term on `(InSector, hold)` alone finds only the entities that name the hold themselves, not
those under the hold or under one of them.

## Entering and leaving

`InSector` is exclusive: when an actor crosses from one sector into another, box.portal replaces
its pair, which removes `(InSector, old)` and adds `(InSector, new)`. An observer of both events is
the enter and leave hook:

```c
static void crossed(ecs_iter_t *it) {
    ecs_entity_t sector = ecs_pair_second(it->world, ecs_field_id(it, 0));
    /* it->event is EcsOnAdd on entering sector, EcsOnRemove on leaving it */
}

ecs_observer(world, {
    .query.terms = {
        { .id = ecs_pair(InSector, EcsWildcard) },
        { .id = PortalActor, .inout = EcsInOutFilter }
    },
    .events = { EcsOnAdd, EcsOnRemove },
    .callback = crossed
});
```

- Walking outdoors removes the pair and adds none; walking in from outdoors adds one. The
  outdoors itself has no event.
- Only entities that carry their own `InSector` get events, not what they carry under them.
- Without the `PortalActor` term the observer also sees authored `(InSector, x)` pairs when a
  scene loads, feed cameras (box.portal), and pairs removed by deletion.

## Streaming

A sector with a `StreamingSource` streams its content in and out; `StreamingStatus` says how far it
is loaded. An actor never enters a sector that is not Loaded. See [portal.md](portal.md#streaming)
and [streaming.md](streaming.md).

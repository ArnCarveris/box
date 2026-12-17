# Portal

`box.portal` (`BoxPortal`, `include/box/portal.h`) holds a portal-space world: spaces (`VisSpace`),
the openings between them (`VisPortal`), occluders and sensors. A view with
`CullSettings.portals` draws only what its camera sees through open portals. The components and
their fields are documented in the header; this page covers streaming.

## Streaming

A space with a `SpaceSource` streams its content: the children of a prefab, instantiated under a
child named `content` of the space. Everything else under the space (its portals, its floor and
walls, scripts on it) is its shell and stays while it is unloaded, so the index, the traversal and
doors still know the space.

```
prefab VaultContent { desk : Desk { Position: {20, 0, 5} } }
vault {
  VisSpace: {shape: [{15, 0}, {25, 0}, {25, 10}, {15, 10}], height: 3}
  SpaceSource: {prefab: VaultContent, budget: 32, unload_after: 20}
}
```

| `SpaceSource` field | Use |
| --- | --- |
| `prefab` | Prefab whose children are the content; none or not alive makes the space `Failed` |
| `budget` | Entities created per frame, 0 for 64 |
| `unload_after` | Seconds unseen and without actors before it unloads, 0 for 10, negative for never |
| `request` | `Auto` (default), `Load` (load and keep loaded), `Unload` (unload and keep unloaded) |

Give a streamed space its `shape` and `height`: derived from its floors and walls they vanish when
those are content, and with them the space's owner code.

### Status

`SpaceStatus {state, progress}` is on every `VisSpace` and `VisPortal`, read only (RuntimeState).
States: `Unloaded`, `Loading`, `Loaded`, `Unloading`, `Failed`. A space without a source is
`Loaded`. On a portal it is the status of its least loaded side. It changes with an OnSet, so a
script that reads `this[SpaceStatus]` runs again then (templates react to `this[...]` only, which
is why portals carry it).

`progress` rises from 0 while loading: entities created plus jobs of the content finished, over
the prefab's entities plus the most jobs seen in flight (`box_jobs_under`). It stays below 1 until
`Loaded`.

### Loading and unloading

The `box.portal.Streams` system (PreUpdate) moves each streamed space on:

- **Load** when a view's traversal saw the space or a portal into it facing the eye within the
  frustum, open or shut (`box_portal_index_seen`, from `box_render_portals`), when a
  `PortalSensor` of one of its portals is near, when a `PortalActor` stands in it (past a shut
  bare opening), or on `request: Load`.
- **Loading**: top-level children of the prefab are instantiated (IsA, named after the child)
  within the budget, a whole child at a time; then two frames pass for the loads they started,
  and the space is `Loaded` once no job for an entity of the content is in flight. Assets load on
  `box.jobs` as anywhere else; entity creation is main thread only.
- **Unload** after `unload_after` seconds without being seen and without a `PortalActor` in the
  space (its `InSpace`, or its position), or on `request: Unload`: `Unloading` for a frame, then
  the content is deleted (its GPU data goes with its entities) and the space is `Unloaded`.
  Owner codes are slots, so no other space's code changes, nor its own on reload.

Why a prefab and not a `.flecs` file: a scene is evaluated as one script in one call, and an
evaluation cannot be resumed, so a file could not honor a per-frame entity budget.

### Portals into a space that is not Loaded

The index counts such a portal shut whatever `VisPortal.open` says: the traversal does not look
through it, picking rays and light do not cross it, and an actor crossing its plane does not
follow it. A door shows its shut panel. A bare opening has no fill: nothing is drawn behind it
until the space loads (in the demo, the view's clear color shows through).

The shell keeps its collision (its floor, walls and the generated room geometry). Only a door
panel stops an actor physically, but an actor never enters a space that is not Loaded: one that
walks through a shut bare opening keeps its space, makes the space it stands in load, and enters
it once it is Loaded.
Put a `PortalDoor` in streamed openings. Bodies that are not actors left in a space that unloads
rest on the shell, not on the content.

### Doors

`PortalDoor` (`etc/scenes/portal/door.flecs`) does not open while `this[SpaceStatus]` is not
`Loaded`, as if locked. It does not write `VisPortal.locked`, which stays the lock that scripts
such as the doors screen set. `status_lamp: true` adds a lamp over the door: red unloaded or
failed, amber loading or unloading, green loaded. `test/assets/portal/stream.flecs` shows one.

# Streaming

`box.streaming` loads content under an entity a budget of entities a frame, and unloads it when
nothing wants it any more. Any entity can stream; sectors are one user (see
[portal.md](portal.md#streaming)).

```
using box.streaming

prefab Cargo { crate_a : Crate { Position: {0, 1, 0} } }
truck {
  StreamingSource: {prefab: Cargo, request: Load}
}
```

The content is created under a child named `content` of the entity. The entity and everything
else under it stays while the content is unloaded.

| `StreamingSource` field | Use |
| --- | --- |
| `prefab` | Prefab whose top-level children are the content; none or not alive is `Failed` |
| `file` | Or, when `prefab` is 0, a `.flecs` file whose top-level entities are the content |
| `budget` | Entities created per frame, 0 for 64 |
| `unload_after` | Seconds unwanted before it unloads, 0 for 10, negative for never |
| `request` | `Auto` (default), `Load` (load and keep loaded), `Unload` (unload and keep unloaded), `Release` (as `Auto`, but unload as soon as nothing wants it) |

## Status

`StreamingStatus {state, progress}` is set on the entity, read only (RuntimeState). Every `Sector`
and `VisPortal` has one too, `Loaded` where nothing streams. States:
`Unloaded`, `Loading`, `Loaded`, `Unloading`, `Failed`. An entity that gets a `StreamingSource`
starts `Unloaded`. The status changes with an OnSet, so scripts that read it run again then.

`progress` rises from 0 while loading: entities created plus jobs of the content finished, over
the prefab's entities plus the most jobs seen in flight (`box_jobs_under`). It stays below 1 until
`Loaded`.

## Loading and unloading

The `box.streaming.Streams` system (PreUpdate) moves each entity with a source on:

- **Load** on `request: Load`, or with `Auto` in a frame in which something wanted it.
- **Loading**: top-level children of the prefab are instantiated (IsA, named after the child)
  within the budget, a whole child at a time; then two frames pass for the loads they started,
  and the content is `Loaded` once no job for an entity of it is in flight. Assets load on
  `box.jobs` as anywhere else; entity creation is main thread only.
- **Unload** with `Auto` after `unload_after` seconds unwanted, or on `request: Unload`:
  `Unloading` for a frame, then the content is deleted and the entity is `Unloaded`.
- **Release** is for a user that is done with the content, such as a gate that closes: it unloads in
  the first frame nothing wants it, loading or loaded, and never under something that does (an
  actor in a sector, another opening that shows it). Once unloaded the request is `Auto` again, so a
  later want loads it as before. Set it back to `Auto` to take it back.

## A file as the source

```
crate { StreamingSource: {file: "etc/cargo.flecs", request: Load} }
```

On load the file is found like any box file (`box_file_locate`) and read on `box.jobs`. When the
read is done, the script is evaluated on the main thread, in one call, into a prefab named
`source` under the entity; from there it loads as a prefab source does, within the budget. A
file that cannot be read or has errors makes the content `Failed` (errors are logged with the
file's line numbers). Unloading deletes `source` with the content, so a later load reads the file
again; there is no hot reload.

The file's leading `using` lines and line comments stay at its root; everything after them is
the content. A prefab or template the file declares after that is content too.

## Wanting content from C

A feature that decides what is needed registers hooks; the streaming system calls them every
frame, before and after it moves the content on:

```c
static void want_near(ecs_world_t *world, void *ctx) {
    /* for every entity this feature needs this frame */
    box_streaming_want(world, e);
}

box_streaming_hook(world, want_near, NULL, ctx);
```

`box_streaming_want` counts for that frame only. This is how sectors load when a view sees them, a
sensor of one of their portals is near or an actor stands in them.

# Task

`box.task` (`src/task`, `include/box/task.h`) collects the background work modules report
(shader compiles, font and texture loads, probe bakes, ...) into the `InProgressTask` singleton,
which the startup overlay ([startup.md](startup.md)) and scripts read.

## Components

| Component | Fields | What it does |
|-----------|--------|--------------|
| `InProgressTask` | `count`, `blocking`, `tasks[16]` | Singleton aggregate, read only. Blocking tasks first, each group in start order; entries from `count` on are zero |
| `InProgressTaskItem` | `name`, `blocking`, `done`, `total` | One task, by `name`; `total` 0 when unknown |

At most `BOX_TASK_MAX` (16) entries; more tasks are dropped. The singleton is only written when
it changes.

**Blocking** = the scene can't be shown as intended until it's done (a pipeline the first frame
draws with, a texture the scene uses). **Not blocking** = refines what's already shown.

## Built-in task names

| Macro | Name | Blocking | Reported by |
|-------|------|----------|-------------|
| `BOX_TASK_SHADERS` | Compiling shaders | yes | render/shader.c |
| `BOX_TASK_FONTS` | Loading fonts | yes | text |
| `BOX_TASK_TEXTURES` | Loading textures | yes | texture |
| `BOX_TASK_TEXTURE_GEN` | Generating textures | yes | texture (TextureGen) |
| `BOX_TASK_ENVIRONMENT` | Loading environment | yes | render/environment_image.c |
| `BOX_TASK_PROBES` | Baking light probes | no | render/bake.c |
| `BOX_TASK_REFLECTIONS` | Capturing reflections | no | render/reflect.c |
| `BOX_TASK_SOUNDS` | Decoding sounds | no | audio/sample.c |
| `BOX_TASK_MESHES` | Generating meshes | no | mesh_graph |

## Reading in a script

```flecs
using box.task

const tasks = InProgressTask[InProgressTask]
// tasks.count, tasks.blocking, tasks.tasks[i].name / .done / .total / .blocking
```

## C API

Reports are made on the main thread and do nothing without box.task.

| Function | Use |
|----------|-----|
| `box_task_report(world, name, blocking, done, total)` | Write the entry of a task when it changed (name copied; `total` 0 = unknown, `BOX_TASK_END` = finished or dropped) |
| `box_task_find(tasks, name)` | Entry of `InProgressTask` by name, NULL if none |

The job groups of box.jobs ([jobs.md](jobs.md)) with a task report their jobs in flight: `total`
counts the jobs submitted since the group was last idle, `done` those completed.

## Timing

- `InProgressTask` is written by the report itself, so a system sees the reports made earlier in
  the frame.

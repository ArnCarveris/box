# Startup

`box.startup` (`src/startup`, `include/box/startup.h`) shows a centered panel listing the tasks
of `InProgressTask` (see [task.md](task.md)) with their progress while an app starts and a
blocking task runs, so a long first load (cold shader compiles, fonts, textures) reads as
progress instead of a frozen window.

## Component

| Component (script name) | Fields | What it does |
|-------------------------|--------|--------------|
| `StartupOverlay` (`box.startup.Overlay`) | `enabled`, `disabled`, `open`, `finished` | Singleton. `enabled`: may open in any world (tests). `disabled`: never opens (an app with its own progress UI). `open`, `finished` are written by box.startup |

## Behavior

- Eligible when not `disabled` and either `enabled`, or `box_app_run` is running with a window
  (not `--headless`) and writes no capture (no `--out`).
- Opens while `InProgressTask.blocking > 0`. Once `BOX_STARTUP_FRAMES` (10) frames in a row have
  no blocking task, it closes and `finished` is set: it never opens again, so later background
  work (a rebake after an edit) doesn't bring it back. If no blocking task appears in the first
  10 frames it never opens.
- Decided by `box.startup.Update` in `EcsOnLoad`.
- While open, `box.startup.Extract` (in `RenderExtract`) copies the tasks into the render packet
  (`box_render_packet_t.startup` and `progress`).

## Drawing

The webgpu backend draws the panel itself (`src/render/gpu_progress.c`), over every target that
is not exclusive (captures, impostors) and does not render into a texture. It depends on nothing
the engine loads: the shader is built in and compiles when the device is created, the pipeline
of a color format is created on first use without waiting for the pipeline workers, and text
uses a built-in 5x8 bitmap font. The progress therefore shows from the first frame, before any
engine shader, font or script is ready.

The panel shows the title `Starting` and a row per task (blocking first): the name (bright for
blocking tasks, muted otherwise), `done / total` when the total is known, and a bar.

Disable it from a scene:

```flecs
$ {
  box.startup.Overlay: {disabled: true}
}
```

Tests set `StartupOverlay.enabled`, since a test world isn't a windowed `box_app_run`.

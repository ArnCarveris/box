static void pcg_world_point(pcg_pose_t frame, const vec3 local, vec3 result)
{
    pcg_pose_t p = pcg_transform(frame, (pcg_pose_t){ local[0], local[1], local[2], 0 });
    glm_vec3_copy((vec3){ p.x, p.y, p.z }, result);
}

static void pcg_local_point(pcg_pose_t frame, vec3 point)
{
    pcg_pose_t p = pcg_local(frame, (pcg_pose_t){ point[0], point[1], point[2], 0 });
    glm_vec3_copy((vec3){ p.x, p.y, p.z }, point);
}

static void pcg_read_shape(const ecs_function_ctx_t *ctx, ecs_entity_t e)
{
    if (e) {
        ecs_function_read(ctx, e, ecs_id(Position));
        ecs_function_read(ctx, e, ecs_id(Rotation));
        ecs_function_read(ctx, e, ecs_id(Shell));
        ecs_function_read(ctx, e, ecs_id(Path3D));
        ecs_function_read(ctx, e, ecs_id(PathPoints));
        const Shell *s = ecs_get(ctx->world, e, Shell);
        if (s && s->roof && ecs_is_alive(ctx->world, s->roof)) {
            ecs_function_read(ctx, s->roof, ecs_id(Roof));
        }
    }
}

static void pcg_query_fn(
    const ecs_function_ctx_t *ctx, int argc, const ecs_value_t *a, ecs_value_t *out)
{
    ecs_world_t *w = ctx->world;
    int op = (int)(intptr_t)ctx->ctx;
    int required = op == 7 ? 1 : op == 10 ? 2 : 3;
    ecs_entity_t owner = argc > required ? *(ecs_entity_t *)a[required].ptr : 0;
    pcg_pose_t frame = pcg_pose(w, owner), rotation = { .yaw = frame.yaw };
    vec3 position;
    if (op == 7) {
        pcg_world_point(frame, a[0].ptr, position);
        ecs_function_read(ctx, 0, ecs_id(TerrainWater));
        *(float *)out->ptr = box_pcg_water(w, position);
        return;
    }
    ecs_entity_t type = *(ecs_entity_t *)a[0].ptr;
    if (op == 10) {
        ecs_entity_t other = *(ecs_entity_t *)a[1].ptr;
        pcg_read_shape(ctx, type);
        pcg_read_shape(ctx, other);
        PcgSeam s = box_pcg_seam(w, type, other);
        if (s.found) {
            pcg_local_point(frame, s.position);
            s.low -= frame.y;
            s.high -= frame.y;
        }
        *(PcgSeam *)out->ptr = s;
        return;
    }
    pcg_world_point(frame, a[1].ptr, position);
    if (op == 8) {
        vec3 dir;
        pcg_world_point(rotation, a[2].ptr, dir);
        PcgHit h = box_pcg_raycast(w, type, position, dir);
        if (h.hit) {
            pcg_read_shape(ctx, h.entity);
            pcg_local_point(frame, h.position);
            pcg_local_point(rotation, h.normal);
        }
        *(PcgHit *)out->ptr = h;
    } else {
        PcgNear q = pcg_nearest(w, type, owner, position[0], position[2], *(float *)a[2].ptr);
        if (q.entity) {
            pcg_read_shape(ctx, q.entity);
            pcg_local_point(frame, q.position);
            pcg_local_point(rotation, q.normal);
            q.top -= frame.y;
            q.bottom -= frame.y;
        }
        *(PcgNear *)out->ptr = q;
    }
}

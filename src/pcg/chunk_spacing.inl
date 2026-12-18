#define BOX_PCG_CHUNK_CANDIDATES (1024.0)
#define BOX_PCG_AUTO_CHUNKS (4096)

static double box_pcg_chunk_spacing(
    const PcgArea *config,
    const box_pcg_area_t *a)
{
    if (config->chunk > 0 && isfinite(config->chunk)) {
        return (double)config->chunk;
    }

    double size = 64.0;
    if (!a->shape.valid || config->cap > 0 || a->program.layout) {
        return size;
    }

    const box_pcg_prod_t *prods = ecs_vec_first(&a->program.prods);
    double density = 0.0;
    for (int32_t i = 0; i < ecs_vec_count(&a->program.prods); i ++) {
        const box_pcg_prod_t *p = &prods[i];
        box_pcg_lattice_t lat;
        if (p->op == BoxPcgScatter &&
            box_pcg_lattice_init(&lat, p->density, p->spacing, p->mode, 0))
        {
            density += 1.0 / (lat.lattice * lat.lattice);
        }
    }

    const double *b = a->shape.bounds;
    while (density * size * size > BOX_PCG_CHUNK_CANDIDATES && size >= 2.0) {
        double next = size * 0.5;
        double width = floor(b[2] / next) - floor(b[0] / next) + 1.0;
        double depth = floor(b[3] / next) - floor(b[1] / next) + 1.0;
        if (width * depth > BOX_PCG_AUTO_CHUNKS || next < a->program.margin * 2.0) {
            break;
        }

        size = next;
    }

    return size;
}

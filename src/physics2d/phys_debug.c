// phys_debug.c: physics debug drawing (task 1B-11). Contract in bmf.h (bmf_phys_debug_draw).
//
// Everything is submitted through draw2d's public calls on one layer, in world meters (the layer's
// current camera): outlines of lines `line_width` wide, so shapes stay readable at any zoom when
// the caller scales the width by the camera (the protocol overlay uses 1.5 logical pixels).
//   shapes    outlines colored by body state: static grey, kinematic blue, dynamic green (asleep
//             dark green, bullets orange), sensors yellow; discs show their rotation with a
//             radius line, chain segments their solid side with a tick (a tenth of the segment),
//             rounded polygons their
//             rounding as moved-out edges and vertex rings
//   aabbs     each shape's box, dim magenta, drawn first (under the outlines)
//   contacts  each touching manifold point, red (speculative points are not drawn)
//   normals   from each touching point along the contact normal, white, 6 line widths long
//   joints    center -> anchor lines on both bodies and the anchor gap, cyan; mouse targets as rings
// Only reads the world; order follows the dense lists (deterministic, though drawing need not be).

static bmf_color phys_debug_body_color(const bmf_phys_world* w, i32 body, i32 shape) {
    if (phys_shape_flags(w)[shape] & SHAPE_SENSOR) return 0xFFD24DFFu;
    u32 flags = phys_body_flags(w)[body];
    switch (flags & BODY_TYPE_MASK) {
    case BMF_PHYS_BODY_STATIC: return 0x9A9A9AFFu;
    case BMF_PHYS_BODY_KINEMATIC: return 0x4DA6FFFFu;
    default:
        if (flags & BODY_ASLEEP) return 0x3C7A3CFFu;
        return (flags & BODY_BULLET) ? 0xFF8C1AFFu : 0x66E066FFu;
    }
}

static void phys_debug_shape(i32 layer, const bmf_phys_geometry* g, bmf_phys_transform x, f32 width, bmf_color color) {
    switch (g->type) {
    case BMF_PHYS_SHAPE_CIRCLE: {
        bmf_v2 center = bmf_phys_transform_point(x, g->circle.center);
        bmf_draw_ring(layer, center, g->circle.radius, width, color);
        bmf_draw_line(layer, center, bmf_v2_add(center, bmf_v2_scale(bmf_v2_make(x.rotation.c, x.rotation.s), g->circle.radius)), width, color);
        break;
    }
    case BMF_PHYS_SHAPE_CAPSULE: {
        bmf_v2 p1 = bmf_phys_transform_point(x, g->capsule.center1), p2 = bmf_phys_transform_point(x, g->capsule.center2);
        f32 r = g->capsule.radius;
        bmf_draw_ring(layer, p1, r, width, color);
        bmf_draw_ring(layer, p2, r, width, color);
        bmf_v2 axis = bmf_v2_normalize_or_zero(bmf_v2_sub(p2, p1));
        bmf_v2 side = bmf_v2_scale(bmf_v2_make(-axis.y, axis.x), r);
        bmf_draw_line(layer, bmf_v2_add(p1, side), bmf_v2_add(p2, side), width, color);
        bmf_draw_line(layer, bmf_v2_sub(p1, side), bmf_v2_sub(p2, side), width, color);
        break;
    }
    case BMF_PHYS_SHAPE_POLYGON: {
        const bmf_phys_polygon* p = &g->polygon;
        for (i32 i = 0; i < p->count; i++) {
            bmf_v2 a = bmf_phys_transform_point(x, p->vertices[i]);
            bmf_v2 b = bmf_phys_transform_point(x, p->vertices[i + 1 < p->count ? i + 1 : 0]);
            if (p->radius > 0.0f) {
                bmf_v2 out = bmf_v2_scale(bmf_rot_apply(x.rotation, p->normals[i]), p->radius);
                bmf_draw_line(layer, bmf_v2_add(a, out), bmf_v2_add(b, out), width, color);
                bmf_draw_ring(layer, a, p->radius, width, color);
            } else {
                bmf_draw_line(layer, a, b, width, color);
            }
        }
        break;
    }
    default: {
        b32 chain = g->type == BMF_PHYS_SHAPE_CHAIN_SEGMENT;
        const bmf_phys_segment* s = chain ? &g->chain_segment.segment : &g->segment;
        bmf_v2 a = bmf_phys_transform_point(x, s->point1), b = bmf_phys_transform_point(x, s->point2);
        bmf_draw_line(layer, a, b, width, color);
        if (chain) {   // a tick on the solid (left) side, a tenth of the segment long (at least 4 line widths)
            f32 length = bmf_v2_length(bmf_v2_sub(b, a));
            bmf_v2 e = bmf_v2_normalize_or_zero(bmf_v2_sub(b, a));
            bmf_v2 middle = bmf_v2_scale(bmf_v2_add(a, b), 0.5f);
            bmf_draw_line(layer, middle, bmf_v2_add(middle, bmf_v2_scale(bmf_v2_make(-e.y, e.x), bmf_fmaxf(0.1f * length, 4.0f * width))), width, color);
        }
        break;
    }
    }
}

void bmf_phys_debug_draw(const bmf_phys_world* world, i32 layer, u32 flags, f32 line_width) {
    phys_check(world);
    BMF_ASSERT(layer >= 0 && layer < 256 && line_width > 0.0f && phys_finite(line_width) && "bmf_phys_debug_draw: layer 0..255, line_width > 0");
    const bmf_phys_world* w = world;
    f32 width = line_width;
    const bmf_pool_slot* shape_slots = phys_shape_slots(w);
    if (flags & BMF_PHYS_DRAW_AABBS) {   // first: the outlines go on top
        for (i32 i = 0; i < w->shapes.live_count; i++) {
            bmf_aabb box = phys_aabbs(w)[bmf_pool_dense_slot(shape_slots, i)];
            bmf_v2 corners[4] = { box.min, { box.max.x, box.min.y }, box.max, { box.min.x, box.max.y } };
            for (i32 k = 0; k < 4; k++) bmf_draw_line(layer, corners[k], corners[(k + 1) & 3], 0.5f * width, 0xB040B0FFu);
        }
    }
    if (flags & BMF_PHYS_DRAW_SHAPES) {
        for (i32 i = 0; i < w->shapes.live_count; i++) {
            i32 s = bmf_pool_dense_slot(shape_slots, i);
            i32 body = phys_shape_bodies(w)[s];
            phys_debug_shape(layer, &phys_geometries(w)[s], phys_transforms(w)[body], width, phys_debug_body_color(w, body, s));
        }
    }
    if (flags & (BMF_PHYS_DRAW_CONTACTS | BMF_PHYS_DRAW_NORMALS)) {
        for (i32 k = 0; k < w->contact_count; k++) {
            const phys_contact* c = &phys_contacts(w)[k];
            if ((c->flags & (PHYS_CONTACT_TOUCHING | PHYS_CONTACT_SENSOR)) != PHYS_CONTACT_TOUCHING) continue;
            for (i32 i = 0; i < c->manifold.point_count; i++) {
                const bmf_phys_manifold_point* p = &c->manifold.points[i];
                if (p->separation >= BMF_PHYS_SPECULATIVE_DISTANCE) continue;
                if (flags & BMF_PHYS_DRAW_CONTACTS) bmf_draw_circle(layer, p->point, 1.5f * width, 0xFF3B3BFFu);
                if (flags & BMF_PHYS_DRAW_NORMALS) bmf_draw_line(layer, p->point, bmf_v2_add(p->point, bmf_v2_scale(c->manifold.normal, 6.0f * width)), 0.5f * width, 0xFFFFFFFFu);
            }
        }
    }
    if ((flags & BMF_PHYS_DRAW_JOINTS) && w->max_joints > 0) {
        const bmf_pool_slot* slots = phys_joint_slots(w);
        for (i32 i = 0; i < w->joints.live_count; i++) {
            const bmf_phys_joint_desc* d = &phys_joint_descs(w)[bmf_pool_dense_slot(slots, i)];
            i32 b = phys_body_slot(w, d->body_b);
            bmf_v2 anchor_b = bmf_phys_transform_point(phys_transforms(w)[b], d->local_anchor_b);
            bmf_draw_line(layer, phys_centers(w)[b], anchor_b, width, 0x4DFFFFFFu);
            bmf_v2 anchor_a = d->target;
            if (d->type == BMF_PHYS_JOINT_MOUSE) bmf_draw_ring(layer, d->target, 4.0f * width, width, 0x4DFFFFFFu);
            if (d->type != BMF_PHYS_JOINT_MOUSE) {
                i32 a = phys_body_slot(w, d->body_a);
                anchor_a = bmf_phys_transform_point(phys_transforms(w)[a], d->local_anchor_a);
                bmf_draw_line(layer, phys_centers(w)[a], anchor_a, width, 0x4DFFFFFFu);
            }
            bmf_draw_line(layer, anchor_a, anchor_b, width, 0x4DFFFFFFu);
            bmf_draw_circle(layer, anchor_b, 1.5f * width, 0x4DFFFFFFu);
        }
    }
}

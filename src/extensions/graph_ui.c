/* The canvas, dotted grid, node cards and sampled Bezier wires are adapted
 * from CUI's src/cui_nodes.c (6e6b353) and the Agentic Solutions preview fork.
 * Copyright (c) 2026 The CUI authors. Licensed under CUI's MIT license. */
#include "graph_ui.h"
#include "cui_internal.h"

typedef struct { float x, y, scale; } GraphTransform;
typedef struct {
    const CedExtensionGraph *graph;
    const CedExtensionGraphView *view;
    cui_id wheel_id;
    int hover_node, hover_link, corner_node, hover_corner, hover_end;
    CedGraphAnchor hover_anchor;
    cui_vec2 mouse;
    bool hover, focus_visible;
} GraphPaint;

static const float min_zoom = .25f, max_zoom = 4;
enum { CORNER_EAST = 1, CORNER_SOUTH = 2 };
enum { LINK_END_NONE, LINK_END_FROM, LINK_END_TO };

static const char *const icon_labels[GRAPH_NODE_ICON_COUNT] = {
    "Box", "Folder", "Code", "Database", "Server", "Layers", "Terminal", "Globe", "Monitor",
};
static const char *const icon_glyphs[GRAPH_NODE_ICON_COUNT] = {
    CUI_ICON_BOX, CUI_ICON_FOLDER, CUI_ICON_CODE, CUI_ICON_DATABASE,
    CUI_ICON_SERVER, CUI_ICON_LAYERS, CUI_ICON_TERMINAL, CUI_ICON_GLOBE, CUI_ICON_MONITOR,
};

static GraphTransform graph_transform(cui_rect bounds, const CedExtensionGraphView *v) {
    float z = v->zoom * fminf(bounds.w / CED_GRAPH_WIDTH, bounds.h / (CED_GRAPH_HEIGHT - CED_GRAPH_TOP));
    return (GraphTransform){
        bounds.x + (bounds.w - CED_GRAPH_WIDTH * z) * .5f - v->pan.x * z,
        bounds.y + (bounds.h - (CED_GRAPH_HEIGHT - CED_GRAPH_TOP) * z) * .5f - v->pan.y * z, z
    };
}

static cui_vec2 screen(GraphTransform t, cui_vec2 p) {
    return (cui_vec2){t.x + p.x * t.scale, t.y + (p.y - CED_GRAPH_TOP) * t.scale};
}

static cui_vec2 world(GraphTransform t, cui_vec2 p) {
    return (cui_vec2){(p.x - t.x) / t.scale, CED_GRAPH_TOP + (p.y - t.y) / t.scale};
}

static int grid_spacing(float scale) {
    int spacing = 24;
    while (spacing * scale < 14) spacing *= 2;
    return spacing;
}

static cui_vec2 corner_point(const CedGraphNode *n, int corner) {
    return (cui_vec2){n->x + ((corner & CORNER_EAST) ? n->w : 0),
                      n->y + ((corner & CORNER_SOUTH) ? n->h : 0)};
}

static int corner_at(const CedGraphNode *n, cui_vec2 p, float scale) {
    float radius = fminf(8 / scale, fminf(n->w, n->h) * .3f);
    for (int i = 0; i < 4; i++) {
        cui_vec2 c = corner_point(n, i);
        if (fabsf(c.x - p.x) <= radius && fabsf(c.y - p.y) <= radius) return i;
    }
    return -1;
}

static cui_vec2 node_anchor(CedGraphNode n, CedGraphAnchor a) {
    float x = n.x, y = n.y;
    switch (a.side) {
    case GRAPH_TOP:    return (cui_vec2){x + n.w * a.offset, y};
    case GRAPH_RIGHT:  return (cui_vec2){x + n.w, y + n.h * a.offset};
    case GRAPH_BOTTOM: return (cui_vec2){x + n.w * a.offset, y + n.h};
    default:           return (cui_vec2){x, y + n.h * a.offset};
    }
}

static bool same_anchor(CedGraphAnchor a, CedGraphAnchor b) {
    return a.node == b.node && a.side == b.side && fabs(a.offset - b.offset) < 1e-6;
}

static CedGraphAnchor nearest_anchor(const CedExtensionGraph *g, cui_vec2 p, float scale) {
    CedGraphAnchor best = {.node = -1};
    float distance = 12 / scale;
    for (int i = g->node_count - 1; i >= 0; i--) {
        CedGraphNode n = g->nodes[i];
        double horizontal = cui__clampf((p.x - n.x) / n.w, 0, 1);
        double vertical = cui__clampf((p.y - n.y) / n.h, 0, 1);
        for (int side = 0; side < GRAPH_SIDE_COUNT; side++) {
            CedGraphAnchor a = {i, side, side % 2 ? vertical : horizontal};
            cui_vec2 end = node_anchor(n, a);
            float d = hypotf(end.x - p.x, end.y - p.y);
            if (d < distance && d <= fminf(n.w, n.h) * .25f) { best = a; distance = d; }
        }
    }
    if (best.node >= 0) {
        CedGraphNode n = g->nodes[best.node];
        CedGraphAnchor center = {best.node, best.side, .5};
        cui_vec2 mid = node_anchor(n, center);
        float length = best.side % 2 ? n.h : n.w;
        if (hypotf(mid.x - p.x, mid.y - p.y) <= fminf(14 / scale, length * .25f))
            best = center;
    }
    return best;
}

static int node_at(const CedExtensionGraph *g, cui_vec2 p) {
    for (int i = g->node_count - 1; i >= 0; i--) {
        const CedGraphNode *n = &g->nodes[i];
        if (cui__rect_contains((cui_rect){n->x,n->y,n->w,n->h}, p.x, p.y)) return i;
    }
    return -1;
}

static CedGraphNode displayed_node(const GraphPaint *paint, int i) {
    CedGraphNode n = paint->graph->nodes[i];
    const CedExtensionGraphView *view = paint->view;
    if (((view->pressed && view->moved) || view->geometry_pending) && view->drag_node == i) {
        n.x = view->drag_x;
        n.y = view->drag_y;
        n.w = view->drag_w;
        n.h = view->drag_h;
    }
    return n;
}

static cui_vec2 graph_endpoint(const GraphPaint *paint, GraphTransform t, CedGraphAnchor a) {
    return screen(t, node_anchor(displayed_node(paint, a.node), a));
}

static CedGraphAnchor link_anchor(const CedGraphLink *link, int end) {
    return end == LINK_END_FROM ? link->from : link->to;
}

static void hover_endpoint(GraphPaint *paint, GraphTransform t) {
    float best = 8;
    cui_vec2 mouse = screen(t, paint->mouse);
    for (int i = paint->graph->link_count - 1; i >= 0; i--) {
        if (!paint->view->selected_links[i]) continue;
        const CedGraphLink *link = &paint->graph->links[i];
        for (int end = LINK_END_FROM; end <= LINK_END_TO; end++) {
            cui_vec2 p = graph_endpoint(paint, t, link_anchor(link, end));
            float distance = hypotf(mouse.x - p.x, mouse.y - p.y);
            if (distance < best) {
                best = distance;
                paint->hover_link = i;
                paint->hover_end = end;
            }
        }
    }
}

typedef struct {
    cui_vec2 point;
    int side;
    bool attached;
} WireEnd;

static WireEnd displayed_end(const GraphPaint *paint, GraphTransform t, int i, int end) {
    const CedExtensionGraphView *v = paint->view;
    const CedGraphLink *link = &paint->graph->links[i];
    CedGraphAnchor a = link_anchor(link, end);
    if (v->drag_link == i && v->drag_end == end) {
        if (v->endpoint_pending) a = v->endpoint_drop;
        else if (v->pressed && v->moved) {
            a = paint->hover_anchor;
            if (a.node < 0) {
                int opposite = end == LINK_END_FROM ? link->to.side : link->from.side;
                return (WireEnd){screen(t, paint->mouse), (opposite + 2) % GRAPH_SIDE_COUNT, false};
            }
        }
    }
    return (WireEnd){graph_endpoint(paint, t, a), a.side, true};
}

static cui_vec2 along(cui_vec2 a, int side, float distance, float perpendicular) {
    static const cui_vec2 normals[] = {{0,-1}, {1,0}, {0,1}, {-1,0}};
    cui_vec2 n = normals[side];
    return (cui_vec2){a.x + n.x * distance - n.y * perpendicular, a.y + n.y * distance + n.x * perpendicular};
}

enum { CURVE_POINTS = 96 };
static int sample_curve(cui_vec2 a, cui_vec2 b, cui_vec2 c, cui_vec2 d, float length, cui_vec2 *out) {
    int n = (int)CUI_CLAMP(length / 5, 12, CURVE_POINTS - 1);
    for (int i = 0; i <= n; i++) {
        float t = (float)i / n, u = 1 - t;
        float w0 = u * u * u, w1 = 3 * u * u * t, w2 = 3 * u * t * t, w3 = t * t * t;
        out[i] = (cui_vec2){w0*a.x + w1*b.x + w2*c.x + w3*d.x,
                            w0*a.y + w1*b.y + w2*c.y + w3*d.y};
    }
    return n + 1;
}

static int wire_points(cui_vec2 a, int from, cui_vec2 d, int to, float z, cui_vec2 *pts) {
    float dist = hypotf(d.x - a.x, d.y - a.y);
    float k = CUI_CLAMP(dist * .46f, 20 * z, 160 * z);
    return sample_curve(a, along(a, from, k, 0), along(d, to, k, 0), d, dist + 2*k, pts);
}

/* Clip each segment before expanding its pattern. Very distant nodes can
 * otherwise produce millions of offscreen dashes. */
static bool clip_axis(float a, float b, float lo, float hi, double *start, double *end) {
    if (a == b) return a >= lo && a <= hi;
    double low = ((double)lo - a) / ((double)b - a);
    double high = ((double)hi - a) / ((double)b - a);
    *start = fmax(*start, fmin(low, high));
    *end = fmin(*end, fmax(low, high));
    return *start <= *end;
}

static cui_vec2 along_segment(cui_vec2 a, cui_vec2 b, double t) {
    return (cui_vec2){a.x + ((double)b.x - a.x) * t, a.y + ((double)b.y - a.y) * t};
}

static void draw_pattern(cui_ctx *ui, const cui_vec2 *pts, int count, int style, float th, cui_color color, cui_rect clip) {
    double traveled = 0;
    for (int i = 1; i < count; i++) {
        cui_vec2 a = pts[i - 1], b = pts[i];
        double len = hypot((double)b.x - a.x, (double)b.y - a.y);
        double start = 0, end = 1;
        if (len > 0 && clip_axis(a.x, b.x, clip.x - th, clip.x + clip.w + th, &start, &end) &&
            clip_axis(a.y, b.y, clip.y - th, clip.y + clip.h + th, &start, &end)) {
            double lo = traveled + start * len, hi = traveled + end * len;
            if (style == GRAPH_DOTTED) {
                for (double dot = ceil(lo / 7) * 7; dot < hi; dot += 7)
                    cui_draw_circle(ui, along_segment(a, b, (dot - traveled) / len), th * .72f, color);
            } else {
                for (double dash = floor(lo / 16) * 16; dash < hi; dash += 16) {
                    double x = fmax(lo, dash), y = fmin(hi, dash + 10);
                    if (x < y) cui_draw_line(ui, along_segment(a, b, (x - traveled) / len),
                                             along_segment(a, b, (y - traveled) / len), th, color);
                }
            }
        }
        traveled += len;
    }
}

static void draw_wire(cui_ctx *ui, cui_vec2 a, int from, cui_vec2 d, int to, int style, float z,
                      cui_color color, bool selected, cui_rect clip) {
    cui_vec2 pts[CURVE_POINTS];
    int count = wire_points(a, from, d, to, z, pts);
    float th = cui__clampf(1.75f * z, 1.1f, 3) + (selected ? 2 : 0);
    if (style == GRAPH_SOLID) cui_draw_polyline(ui, pts, count, th, color, false);
    else draw_pattern(ui, pts, count, style, th, color, clip);
}

static int link_at(const GraphPaint *paint, GraphTransform t) {
    int hit = -1;
    float best = 7 * 7;
    cui_vec2 mouse = screen(t, paint->mouse);
    for (int i = paint->graph->link_count - 1; i >= 0; i--) {
        const CedGraphLink *link = &paint->graph->links[i];
        cui_vec2 pts[CURVE_POINTS];
        int count = wire_points(graph_endpoint(paint, t, link->from), link->from.side,
                                graph_endpoint(paint, t, link->to), link->to.side, t.scale, pts);
        for (int j = 1; j < count; j++) {
            cui_vec2 a = pts[j - 1], b = pts[j];
            float dx = b.x - a.x, dy = b.y - a.y, length = dx*dx + dy*dy;
            if (!length) continue;
            float at = cui__clampf(((mouse.x - a.x)*dx + (mouse.y - a.y)*dy) / length, 0, 1);
            float x = mouse.x - a.x - at*dx, y = mouse.y - a.y - at*dy;
            if (x*x + y*y < best) { best = x*x + y*y; hit = i; }
        }
    }
    return hit;
}

static void draw_endpoint(cui_ctx *ui, cui_vec2 tip, int side, bool arrow, float z, cui_color color) {
    if (arrow) {
        cui_vec2 head[] = {along(tip, side, 11*z, -4.5f*z), tip, along(tip, side, 11*z, 4.5f*z)};
        cui_draw_polyline(ui, head, CUI_COUNTOF(head), cui__clampf(1.8f*z, 1.1f, 3), color, false);
    } else {
        cui_draw_circle(ui, tip, fmaxf(2, 2.7f*z), color);
    }
}

static void draw_node_contents(cui_ctx *ui, cui_rect card, float zoom, const char *label, int len, const char *glyph) {
    const cui_font font = CUI_FONT_MEDIUM;
    float footer = fminf(24 * zoom, card.h * .4f);
    cui_rect body = {card.x, card.y, card.w, card.h - footer};
    float icon = fminf(28 * zoom, fminf(body.w, body.h) * .72f);
    if (icon >= 3) cui_draw_icon(ui, glyph, body, icon, CUI_C(ui, TEXT_SECONDARY));

    float hair = fminf(1, zoom);
    cui_draw_rect(ui, (cui_rect){card.x + hair, card.y + body.h, card.w - 2 * hair, hair},
                  CUI_CORNERS(0), CUI_C(ui, BORDER));

    float size = fminf(cui__fs(ui, ui->theme.text_body) * zoom, footer * .7f);
    if (!len || size < 3) return;
    float available = card.w - 16 * zoom;
    float width = cui__text_width(ui, font, size, label, len, false);
    char shortened[128 * 4 + 3];
    if (width > available) {
        static const char ellipsis[] = "\xe2\x80\xa6";
        float ellipsis_width = cui__text_width(ui, font, size, ellipsis, 3, false);
        if (ellipsis_width > available) return;
        int cut = cui__text_hit(ui, font, size, label, len, available - ellipsis_width);
        memcpy(shortened, label, (size_t)cut);
        for (;;) {
            memcpy(shortened + cut, ellipsis, 3);
            width = cui__text_width(ui, font, size, shortened, cut + 3, false);
            if (width <= available || !cut) break;
            cut = cui__utf8_prev(label, cut);
        }
        label = shortened;
        len = cut + 3;
    }
    float line = cui__font_line_height(ui, font, size);
    cui__draw_text_line(ui, font, size, card.x + (card.w - width) * .5f,
                        card.y + body.h + (footer - line) * .5f, CUI_C(ui, FOREGROUND), label, len, false);
}

static void draw_card(cui_ctx *ui, GraphTransform t, CedGraphNode node, bool hovered, bool raised, bool selected) {
    float z = t.scale;
    cui_vec2 pos = screen(t, (cui_vec2){node.x, node.y});
    cui_rect r = {pos.x, pos.y, node.w*z, node.h*z};
    cui_corners radius = CUI_CORNERS(ui->theme.radius_control * z);
    bool dark = ui->mode == CUI_THEME_DARK;
    cui_color bg = dark ? CUI_C(ui, SURFACE_RAISED) : CUI_C(ui, SURFACE);
    cui_color border = raised || selected ? CUI_C(ui, ACCENT) : cui_mix(CUI_C(ui, BORDER), CUI_C(ui, BORDER_STRONG), hovered ? .7f : 0);
    if (raised) cui__draw_elevation(ui, r, radius, CUI_ELEVATION_FLOATING, 1);
    cui_draw_rect_border(ui, r, radius, bg, border, selected ? 2 : 1);
    if (dark) cui__draw_top_light(ui, r, radius, .045f);
    draw_node_contents(ui, r, z, node.label, (int)strlen(node.label), icon_glyphs[node.icon]);
}

static void graph_wheel_target(cui_ctx *ui, cui_id id, cui_rect bounds) {
    cui_rect clip = ui->dl.clip_stack[ui->dl.clip_depth - 1];
    float scale = ui->scale;
    cui_rect visible = cui__rect_intersect(bounds, (cui_rect){clip.x / scale, clip.y / scale, clip.w / scale, clip.h / scale});
    cui_scroll_state *state = cui_state(ui, id, sizeof *state);
    state->view_w = bounds.w;
    state->view_h = bounds.h;
    state->content_w = bounds.w + 1;
    state->content_h = bounds.h + 1;
    cui__paint_add_hit(ui, id, visible, CUI_NF_SCROLL_X | CUI_NF_SCROLL_Y);
}

static void paint_graph(cui_ctx *ui, cui_node *node, void *data) {
    cui_rect bounds = node->rect;
    const GraphPaint *paint = data;
    const CedExtensionGraph *g = paint->graph;
    const CedExtensionGraphView *v = paint->view;
    GraphTransform t = graph_transform(bounds, v);
    if (t.scale <= 0) return;
    cui_push_clip(ui, bounds);
    graph_wheel_target(ui, paint->wheel_id, bounds);
    bool dark = ui->mode == CUI_THEME_DARK;
    cui_color bg = dark ? cui_mix(CUI_C(ui, BACKGROUND), CUI_C(ui, SURFACE), .45f) : CUI_C(ui, SURFACE_MUTED);
    cui_draw_rect(ui, bounds, CUI_CORNERS(0), bg);
    float step = grid_spacing(t.scale) * t.scale;
    float x0 = t.x + ceilf((bounds.x - t.x) / step) * step;
    float y0 = t.y + ceilf((bounds.y - t.y) / step) * step;
    cui_color dot = cui_alpha(CUI_C(ui, BORDER_STRONG), dark ? .32f : .42f);
    for (float y = y0; y < bounds.y+bounds.h; y += step)
        for (float x = x0; x < bounds.x+bounds.w; x += step)
            cui_draw_circle(ui, (cui_vec2){x,y}, .55f, dot);

    cui_color acc = CUI_C(ui, ACCENT);
    for (int i = 0; i < g->link_count; i++) {
        const CedGraphLink *l = &g->links[i];
        WireEnd from = displayed_end(paint, t, i, LINK_END_FROM), to = displayed_end(paint, t, i, LINK_END_TO);
        draw_wire(ui, from.point, from.side, to.point, to.side,
                  l->style, t.scale, v->selected_links[i] || paint->hover_link == i ? acc : cui_alpha(acc, .78f),
                  v->selected_links[i], bounds);
    }
    int raised = v->pressed && v->moved ? v->drag_node : -1;
    for (int i = 0; i < g->node_count; i++)
        if (i != raised) draw_card(ui, t, displayed_node(paint, i), paint->hover_node == i, false, v->selected_nodes[i]);
    if (raised >= 0) draw_card(ui, t, displayed_node(paint, raised), false, true, v->selected_nodes[raised]);

    for (int i = 0; i < g->link_count; i++) {
        const CedGraphLink *l = &g->links[i];
        for (int end = LINK_END_FROM; end <= LINK_END_TO; end++) {
            WireEnd e = displayed_end(paint, t, i, end);
            bool arrow = l->direction == GRAPH_BOTH ||
                l->direction == (end == LINK_END_FROM ? GRAPH_BACKWARD : GRAPH_FORWARD);
            if (e.attached) draw_endpoint(ui, e.point, e.side, arrow, t.scale, acc);
            if (g->link_end_edits && v->selected_links[i]) {
                bool active = (paint->hover_link == i && paint->hover_end == end) || !e.attached;
                cui_draw_circle(ui, e.point, active ? 6 : 5, acc);
                cui_draw_circle(ui, e.point, active ? 4 : 3, CUI_C(ui, SURFACE));
            }
        }
    }
    bool wiring = v->linking || (v->pressed && v->moved && v->press_anchor.node >= 0);
    if (wiring) {
        CedGraphAnchor from = v->linking ? v->from : v->press_anchor;
        cui_vec2 a = graph_endpoint(paint, t, from);
        if (paint->hover) {
            CedGraphAnchor target = paint->hover_anchor;
            cui_vec2 d = target.node >= 0 ? graph_endpoint(paint, t, target) : screen(t, paint->mouse);
            int side = target.node >= 0 ? target.side : (from.side + 2) % GRAPH_SIDE_COUNT;
            draw_wire(ui, a, from.side, d, side, GRAPH_SOLID, t.scale, cui_alpha(acc, .78f), false, bounds);
        }
        cui_draw_circle(ui, a, 5, acc);
    }
    if (paint->hover_anchor.node >= 0 && raised < 0) {
        cui_vec2 tip = graph_endpoint(paint, t, paint->hover_anchor);
        cui_draw_circle(ui, tip, 7, cui_alpha(acc, .24f));
        cui_draw_circle(ui, tip, 3, acc);
    }
    int corner = raised >= 0 ? v->resize_corner : paint->hover_corner;
    int corner_node = raised >= 0 ? raised : paint->corner_node;
    if (corner >= 0) {
        CedGraphNode n = displayed_node(paint, corner_node);
        cui_vec2 grip = screen(t, corner_point(&n, corner));
        cui_draw_rect_border(ui, (cui_rect){grip.x - 4, grip.y - 4, 8, 8}, CUI_CORNERS(1),
                             CUI_C(ui, SURFACE), acc, 1.5f);
    }
    if (paint->focus_visible) cui__draw_focus_ring(ui, cui__rect_inset(bounds, 2), CUI_CORNERS(0), 1);
    cui_pop_clip(ui);
}

static cJSON *position_edit(const char *type, int node, int x, int y) {
    cJSON *edit = cJSON_CreateObject();
    if (edit && cJSON_AddStringToObject(edit, "type", type) &&
        (node < 0 || cJSON_AddNumberToObject(edit, "node", node)) &&
        cJSON_AddNumberToObject(edit, "x", x) && cJSON_AddNumberToObject(edit, "y", y)) return edit;
    cJSON_Delete(edit);
    return NULL;
}

static cJSON *resize_edit(const CedExtensionGraphView *v) {
    cJSON *edit = position_edit("resizeNode", v->drag_node, v->drag_x, v->drag_y);
    if (edit && cJSON_AddNumberToObject(edit, "width", v->drag_w) && cJSON_AddNumberToObject(edit, "height", v->drag_h))
        return edit;
    cJSON_Delete(edit);
    return NULL;
}

static bool add_anchor(cJSON *link, const char *name, CedGraphAnchor a) {
    cJSON *end = cJSON_AddObjectToObject(link, name);
    return end && cJSON_AddNumberToObject(end, "node", a.node) && cJSON_AddStringToObject(end, "side", ced_graph_sides[a.side]) &&
        cJSON_AddNumberToObject(end, "offset", a.offset);
}

static cJSON *link_edit(const CedExtensionGraph *g, CedGraphAnchor from, CedGraphAnchor to) {
    if (same_anchor(from, to)) return NULL;
    if (g->link_count == CED_GRAPH_MAX_LINKS) return NULL;
    cJSON *edit = cJSON_CreateObject(), *link = edit ? cJSON_AddObjectToObject(edit, "link") : NULL;
    if (link && cJSON_AddStringToObject(edit, "type", "addLink") &&
        add_anchor(link, "from", from) && add_anchor(link, "to", to) &&
        cJSON_AddStringToObject(link, "style", ced_graph_styles[GRAPH_SOLID]) &&
        cJSON_AddStringToObject(link, "direction", ced_graph_directions[GRAPH_FORWARD])) return edit;
    cJSON_Delete(edit);
    return NULL;
}

static cJSON *move_link_end(CedExtensionGraphView *v, const CedExtensionGraph *g, CedGraphAnchor a) {
    const CedGraphLink *link = &g->links[v->drag_link];
    if (a.node < 0 || same_anchor(a, link->from) || same_anchor(a, link->to)) return NULL;
    cJSON *edit = cJSON_CreateObject();
    if (edit && cJSON_AddStringToObject(edit, "type", "moveLinkEnd") &&
        cJSON_AddNumberToObject(edit, "linkIndex", v->drag_link) &&
        cJSON_AddStringToObject(edit, "end", v->drag_end == LINK_END_FROM ? "from" : "to") &&
        add_anchor(edit, "anchor", a)) {
        v->endpoint_drop = a;
        return edit;
    }
    cJSON_Delete(edit);
    return NULL;
}

static void clear_selection(CedExtensionGraphView *v) {
    memset(v->selected_nodes, 0, sizeof v->selected_nodes);
    memset(v->selected_links, 0, sizeof v->selected_links);
}

static void select_at(CedExtensionGraphView *v, int node, int link, bool extend) {
    if (!extend) clear_selection(v);
    if (node >= 0) v->selected_nodes[node] = !extend || !v->selected_nodes[node];
    else if (link >= 0) v->selected_links[link] = !extend || !v->selected_links[link];
}

static cJSON *finish_gesture(CedExtensionGraphView *v, const GraphPaint *paint, bool editable, bool extend) {
    const CedExtensionGraph *g = paint->graph;
    CedGraphAnchor to = paint->hover_anchor;
    if (v->drag_end != LINK_END_NONE)
        return editable && v->moved ? move_link_end(v, g, to) : NULL;
    if (editable && v->moved && v->drag_node >= 0) {
        const CedGraphNode *node = &g->nodes[v->drag_node];
        if (v->resize_corner >= 0) {
            if (v->drag_x != node->x || v->drag_y != node->y || v->drag_w != node->w || v->drag_h != node->h)
                return resize_edit(v);
        } else if (v->drag_x != node->x || v->drag_y != node->y)
            return position_edit("moveNode", v->drag_node, v->drag_x, v->drag_y);
        return NULL;
    }
    if (editable && to.node >= 0 && (v->linking || v->press_anchor.node >= 0)) {
        if (v->linking || v->moved) {
            cJSON *edit = link_edit(g, v->linking ? v->from : v->press_anchor, to);
            if (edit) v->linking = false;
            return edit;
        }
        v->from = to;
        v->linking = true;
    } else if (paint->hover && !v->moved) {
        v->linking = false;
        select_at(v, paint->hover_corner >= 0 ? paint->corner_node : paint->hover_node, paint->hover_link, extend);
    }
    return NULL;
}

static int graph_position(float position) {
    return (int)roundf(cui__clampf(position, -CED_GRAPH_MAX_COORDINATE, CED_GRAPH_MAX_COORDINATE));
}

static int snap_to_grid(float position, int origin, int spacing, int min, int max) {
    double first = ceil((double)(min - origin) / spacing);
    double last = floor((double)(max - origin) / spacing);
    if (first > last) return (int)roundf(cui__clampf(position, min, max));
    double nearest = round(((double)position - origin) / spacing);
    return origin + (int)CUI_CLAMP(nearest, first, last) * spacing;
}

static void drag_geometry(CedExtensionGraphView *v, const CedGraphNode *n, float dx, float dy, int spacing) {
    const int limit = CED_GRAPH_MAX_COORDINATE;
    if (v->resize_corner < 0) {
        v->drag_x = snap_to_grid(n->x + dx, 0, spacing, -limit, limit);
        v->drag_y = snap_to_grid(n->y + dy, CED_GRAPH_TOP, spacing, -limit, limit);
        v->drag_w = n->w;
        v->drag_h = n->h;
        return;
    }
    bool east = (v->resize_corner & CORNER_EAST) != 0, south = (v->resize_corner & CORNER_SOUTH) != 0;
    int right = n->x + n->w, bottom = n->y + n->h;
    /* Snap the dragged edges and keep the opposite corner fixed. */
    if (east) {
        v->drag_x = n->x;
        v->drag_w = snap_to_grid(right + dx, 0, spacing, n->x + 40, n->x + CED_GRAPH_WIDTH) - n->x;
    } else {
        v->drag_x = snap_to_grid(n->x + dx, 0, spacing, CUI_MAX(-limit, right - CED_GRAPH_WIDTH),
                                 CUI_MIN(limit, right - 40));
        v->drag_w = right - v->drag_x;
    }
    if (south) {
        v->drag_y = n->y;
        v->drag_h = snap_to_grid(bottom + dy, CED_GRAPH_TOP, spacing, n->y + 28, n->y + CED_GRAPH_HEIGHT) - n->y;
    } else {
        v->drag_y = snap_to_grid(n->y + dy, CED_GRAPH_TOP, spacing, CUI_MAX(-limit, bottom - CED_GRAPH_HEIGHT),
                                 CUI_MIN(limit, bottom - 28));
        v->drag_h = bottom - v->drag_y;
    }
}

static void clamp_pan(CedExtensionGraphView *v) {
    v->pan.x = cui__clampf(v->pan.x, -CED_GRAPH_MAX_COORDINATE, CED_GRAPH_MAX_COORDINATE);
    v->pan.y = cui__clampf(v->pan.y, -CED_GRAPH_MAX_COORDINATE, CED_GRAPH_MAX_COORDINATE);
}

static GraphTransform graph_scroll(cui_ctx *ui, CedExtensionGraphView *v, cui_canvas_result hit, cui_id wheel_id,
                                  cui_rect bounds, GraphTransform t) {
    if (!hit.hovered || ui->scroll_target != wheel_id || v->pressed || v->panning) return t;
    float dx = ui->scroll_dx, dy = ui->scroll_dy;
    if (!dx && !dy) return t;
    ui->scroll_dx = ui->scroll_dy = 0;
    if (ui->mods & CUI_MOD_PRIMARY) {
        cui_vec2 anchor = world(t, hit.mouse);
        v->zoom = cui__clampf(v->zoom * powf(1.12f, dy != 0 ? dy : dx), min_zoom, max_zoom);
        GraphTransform updated = graph_transform(bounds, v);
        cui_vec2 pos = screen(updated, anchor);
        v->pan.x += (pos.x - hit.mouse.x) / updated.scale;
        v->pan.y += (pos.y - hit.mouse.y) / updated.scale;
    } else if (ui->mods & CUI_MOD_SHIFT) {
        v->pan.x -= (dx != 0 ? dx : dy) * 40 / t.scale;
    } else {
        v->pan.x -= dx * 40 / t.scale;
        v->pan.y -= dy * 40 / t.scale;
    }
    clamp_pan(v);
    return graph_transform(bounds, v);
}

static bool graph_pan(cui_ctx *ui, CedExtensionGraphView *v, GraphTransform t, cui_canvas_result hit) {
    if (!v->panning && hit.hovered) {
        bool space = cui_key_down(ui, CUI_KEY_SPACE) && hit.pressed && cui_mouse_clicked(ui, CUI_MOUSE_LEFT);
        if (space || cui_mouse_clicked(ui, CUI_MOUSE_MIDDLE)) {
            v->panning = true;
            v->pan_with_space = space;
            v->pan_pointer = hit.mouse;
            v->pressed = false;
        }
    }
    if (!v->panning) return false;
    cui_mouse_button button = v->pan_with_space ? CUI_MOUSE_LEFT : CUI_MOUSE_MIDDLE;
    if (!cui_mouse_down(ui, button) || !ui->mouse_inside) v->panning = false;
    else {
        v->pan.x += (v->pan_pointer.x - hit.mouse.x) / t.scale;
        v->pan.y += (v->pan_pointer.y - hit.mouse.y) / t.scale;
        clamp_pan(v);
        v->pan_pointer = hit.mouse;
        cui__set_cursor(ui, CUI_CURSOR_MOVE);
    }
    return true;
}

static cJSON *graph_input(cui_ctx *ui, CedExtensionGraphView *v, GraphPaint *p, cui_canvas_result hit,
                          bool editable, bool busy) {
    cui_rect bounds = {0, 0, hit.rect.w, hit.rect.h};
    GraphTransform t = graph_transform(bounds, v);
    if (t.scale <= 0 || !ui->window_focused || cui_is_disabled(ui) || v->editing) {
        v->pressed = v->panning = false;
        return NULL;
    }
    t = graph_scroll(ui, v, hit, p->wheel_id, bounds, t);
    if (graph_pan(ui, v, t, hit) || busy) return NULL;
    p->mouse = world(t, hit.mouse);
    p->hover = hit.hovered;
    if (p->hover) {
        p->hover_node = node_at(p->graph, p->mouse);
        bool wiring = v->linking || (v->pressed && (v->press_anchor.node >= 0 || v->drag_end != LINK_END_NONE));
        if (editable && !wiring && !v->pressed && p->graph->link_end_edits) hover_endpoint(p, t);
        if (editable && p->hover_end == LINK_END_NONE) {
            p->hover_anchor = nearest_anchor(p->graph, p->mouse, t.scale);
            int node = p->hover_node >= 0 ? p->hover_node : p->hover_anchor.node;
            if (!wiring && node >= 0) {
                p->hover_corner = corner_at(&p->graph->nodes[node], p->mouse, t.scale);
                if (p->hover_corner >= 0) {
                    p->corner_node = node;
                    p->hover_anchor.node = -1;
                }
            }
        }
        if (p->hover_end == LINK_END_NONE && p->corner_node < 0 && p->hover_node < 0 && p->hover_anchor.node < 0)
            p->hover_link = link_at(p, t);
    }
    if (cui_key_pressed(ui, CUI_KEY_ESCAPE) && (p->hover || v->pressed)) {
        v->linking = false;
        if (v->pressed && v->drag_end != LINK_END_NONE) v->pressed = false;
    }
    if (p->hover && hit.pressed && cui_mouse_clicked(ui, CUI_MOUSE_LEFT)) {
        v->pressed = true;
        v->moved = false;
        v->press = p->mouse;
        v->press_anchor = p->hover_anchor;
        v->drag_link = p->hover_link;
        v->drag_end = p->hover_end;
        v->resize_corner = p->hover_corner;
        v->drag_node = editable && !v->linking && v->drag_end == LINK_END_NONE && v->press_anchor.node < 0
            ? (p->hover_corner >= 0 ? p->corner_node : p->hover_node) : -1;
    }
    int corner = v->pressed ? v->resize_corner : p->hover_corner;
    if (corner >= 0) cui__set_cursor(ui, corner == 0 || corner == (CORNER_EAST | CORNER_SOUTH)
                                     ? CUI_CURSOR_RESIZE_NWSE : CUI_CURSOR_RESIZE_NESW);
    else if (v->pressed && (v->drag_node >= 0 || v->drag_end != LINK_END_NONE)) cui__set_cursor(ui, CUI_CURSOR_MOVE);
    else if (p->hover_anchor.node >= 0 || p->hover_node >= 0 || p->hover_link >= 0) cui__set_cursor(ui, CUI_CURSOR_HAND);
    if (!v->pressed) return NULL;

    bool extend = (ui->mods & (CUI_MOD_SHIFT | CUI_MOD_CTRL | CUI_MOD_PRIMARY)) != 0;
    float dx = p->mouse.x - v->press.x, dy = p->mouse.y - v->press.y;
    if (ui->mouse_inside) {
        v->moved |= hypotf(dx, dy) * t.scale >= 3;
        if (v->moved && v->drag_node >= 0) {
            const CedGraphNode *n = &p->graph->nodes[v->drag_node];
            if (!v->selected_nodes[v->drag_node]) select_at(v, v->drag_node, -1, extend);
            drag_geometry(v, n, dx, dy, grid_spacing(t.scale));
        }
    }
    if (!hit.pressed) {
        cJSON *edit = ui->mreleased[CUI_MOUSE_LEFT] && ui->mouse_inside ? finish_gesture(v, p, editable, extend) : NULL;
        v->pressed = false;
        return edit;
    }
    return NULL;
}

enum { REMOVE_SELECTED_NODES = 1, REMOVE_SELECTED_LINKS = 2 };

static bool any_selected(const bool *selected, int count) {
    for (int i = 0; i < count; i++) if (selected[i]) return true;
    return false;
}

static bool append_removals(cJSON *edit, const char *name, int count, int single, const bool *selected) {
    cJSON *items = cJSON_AddArrayToObject(edit, name);
    if (!items) return false;
    for (int i = 0; i < count; i++) {
        if ((single == i || (selected && selected[i])) &&
            !ced_ext_json_append(items, cJSON_CreateNumber(i))) return false;
    }
    return true;
}

static cJSON *remove_elements(const CedExtensionGraph *g, const CedExtensionGraphView *v, int node, int link, int mask) {
    const bool *nodes = mask & REMOVE_SELECTED_NODES ? v->selected_nodes : NULL;
    const bool *links = mask & REMOVE_SELECTED_LINKS ? v->selected_links : NULL;
    if (node < 0 && link < 0 && !(nodes && any_selected(nodes, g->node_count)) &&
        !(links && any_selected(links, g->link_count))) return NULL;
    cJSON *edit = cJSON_CreateObject();
    if (edit && cJSON_AddStringToObject(edit, "type", "removeElements") &&
        append_removals(edit, "nodes", g->node_count, node, nodes) &&
        append_removals(edit, "links", g->link_count, link, links)) return edit;
    cJSON_Delete(edit);
    return NULL;
}

static cJSON *graph_menu(cui_ctx *ui, CedExtensionGraphView *v, const GraphPaint *paint, bool editable) {
    const CedExtensionGraph *g = paint->graph;
    if (paint->hover && cui_mouse_clicked(ui, CUI_MOUSE_RIGHT)) {
        v->menu_key = v->key;
        v->menu_node = paint->hover_node;
        v->menu_link = paint->hover_link;
        v->menu_point = paint->mouse;
        v->linking = v->pressed = false;
    }
    cJSON *edit = NULL;
    bool has_directory = v->menu_node >= 0 && v->menu_node < g->node_count &&
        g->directories[v->menu_node][strspn(g->directories[v->menu_node], " \t")];
    if (!editable && !has_directory) return NULL;
    cui_context_menu(ui, "graph-context") {
        /* The canvas is the trigger, but the menu should fit its items. */
        ui->nodes[cui__current(ui)].min_w = 180;
        bool stale = v->menu_key != v->key;
        if (v->menu_node >= 0 && v->menu_node < g->node_count) {
            if (has_directory && cui_menu_item(ui, "Open Directory in CED", .icon = CUI_ICON_FOLDER_OPEN, .disabled = stale))
                v->directory_node = v->menu_node;
            if (editable && cui_menu_item(ui, "Edit Node…", .icon = CUI_ICON_SQUARE_PEN, .disabled = stale)) {
                const CedGraphNode *n = &g->nodes[v->menu_node];
                memcpy(v->label, n->label, sizeof v->label);
                v->icon = n->icon;
                memcpy(v->directory, g->directories[v->menu_node], sizeof v->directory);
                v->editing = true;
            }
            if (editable && cui_menu_item(ui, "Remove Node", .icon = CUI_ICON_TRASH_2, .danger = true, .disabled = stale))
                edit = remove_elements(g, v, v->menu_node, -1, 0);
        } else if (editable && v->menu_link >= 0 && v->menu_link < g->link_count) {
            if (cui_menu_item(ui, "Remove Link", .icon = CUI_ICON_TRASH_2, .danger = true, .disabled = stale))
                edit = remove_elements(g, v, -1, v->menu_link, 0);
        } else if (editable && cui_menu_item(ui, "Add Node", .icon = CUI_ICON_PLUS,
                                 .disabled = stale || g->node_count == CED_GRAPH_MAX_NODES)) {
            edit = position_edit("addNode", -1, graph_position(v->menu_point.x), graph_position(v->menu_point.y));
        }
        if (editable && any_selected(v->selected_nodes, g->node_count) &&
            cui_menu_item(ui, "Remove Selected Nodes", .icon = CUI_ICON_TRASH_2, .danger = true, .disabled = stale))
            edit = remove_elements(g, v, -1, -1, REMOVE_SELECTED_NODES);
        if (editable && any_selected(v->selected_links, g->link_count) &&
            cui_menu_item(ui, "Remove Selected Links", .icon = CUI_ICON_TRASH_2, .danger = true, .disabled = stale))
            edit = remove_elements(g, v, -1, -1, REMOVE_SELECTED_LINKS);
    }
    return edit;
}

static cJSON *node_details_edit(const CedExtensionGraphView *v, const CedExtensionGraph *g) {
    cJSON *edit = cJSON_CreateObject();
    if (edit && cJSON_AddStringToObject(edit, "type", "editNode") &&
        cJSON_AddNumberToObject(edit, "node", v->menu_node) &&
        cJSON_AddStringToObject(edit, "label", v->label)) {
        if (g->node_details) {
            const char *directory = v->directory[strspn(v->directory, " \t")] ? v->directory : "";
            if (cJSON_AddStringToObject(edit, "icon", ced_graph_node_icons[v->icon]) &&
                cJSON_AddStringToObject(edit, "localDirectoryPath", directory)) return edit;
        } else {
            const CedGraphNode *node = &g->nodes[v->menu_node];
            if (cJSON_AddNumberToObject(edit, "width", node->w) &&
                cJSON_AddNumberToObject(edit, "height", node->h)) return edit;
        }
    }
    cJSON_Delete(edit);
    return NULL;
}

static cJSON *node_dialog(cui_ctx *ui, CedExtensionGraphView *v, const CedExtensionGraph *g) {
    cJSON *edit = NULL;
    cui_dialog(ui, "Edit Node", &v->editing, .width = 400) {
        bool submitted = (cui_input(ui, "node-label", v->label, sizeof v->label, .label = "Label", .autofocus = true)
                          & CUI_SUBMITTED) != 0;
        if (g->node_details) {
            cui_select(ui, "node-icon", icon_labels, GRAPH_NODE_ICON_COUNT, &v->icon,
                       .label = "Icon", .icons = icon_glyphs, .searchable = true);
            submitted |= (cui_input(ui, "node-directory", v->directory, sizeof v->directory,
                                    .label = "Local Directory Path") & CUI_SUBMITTED) != 0;
        }
        int characters = 0;
        for (const unsigned char *p = (const unsigned char *)v->label; *p; p++)
            if ((*p & 0xc0) != 0x80) characters++;
        if (characters > 128) cui_secondary(ui, "Labels can contain up to 128 characters.");
        cui_dialog_footer(ui) {
            if (cui_button(ui, "Close", .variant = CUI_BUTTON_DEFAULT)) v->editing = false;
            bool save = cui_button(ui, "Save", .variant = CUI_BUTTON_PRIMARY, .disabled = characters > 128);
            if (v->editing && characters <= 128 && (save || submitted)) {
                edit = node_details_edit(v, g);
                if (edit) v->editing = false;
            }
        }
    }
    return edit;
}

static cui_canvas_result graph_canvas(cui_ctx *ui, GraphPaint *paint, bool *keyboard) {
    cui_id id = cui_make_id(ui, "extension-graph");
    cui_interact input = cui__interact(ui, id, CUI_IF_FOCUSABLE | CUI_IF_DRAG);
    cui_rect rect = cui__prev_rect(ui, id);
    int index = cui__leaf(ui, id, CUI_FILL, CUI_FILL);
    cui__mark_interactive(ui, index, CUI_IF_FOCUSABLE);
    ui->nodes[index].paint = paint_graph;
    ui->nodes[index].paint_data = paint;
    ui->last_id = id;
    paint->focus_visible = input.focus_visible;
    *keyboard = input.keyboard_focused && ui->window_focused && !ui->modal_layer && !ui->prev_modal_layer;
    return (cui_canvas_result){.rect = rect, .hovered = input.hovered, .pressed = input.pressed,
        .mouse = {ui->mx - rect.x, ui->my - rect.y}};
}

cJSON *ced_extension_graph_body(cui_ctx *ui, CedExtensionGraphView *v, const CedExtensionPreview *preview, bool editable, bool busy) {
    v->directory_node = -1;
    if (!v->zoom) v->zoom = 1;
    if (v->key != preview->key) {
        v->key = preview->key;
        v->editing = v->linking = v->pressed = false;
    }
    if (v->serial != preview->serial) {
        const CedExtensionGraph *g = preview->graph;
        bool moved = v->geometry_pending && v->drag_node >= 0 && v->drag_node < g->node_count &&
            g->nodes[v->drag_node].x == v->drag_x && g->nodes[v->drag_node].y == v->drag_y &&
            g->nodes[v->drag_node].w == v->drag_w && g->nodes[v->drag_node].h == v->drag_h;
        bool reattached = v->endpoint_pending && v->drag_link >= 0 && v->drag_link < g->link_count &&
            same_anchor(link_anchor(&g->links[v->drag_link], v->drag_end), v->endpoint_drop);
        if (!moved && !reattached) clear_selection(v);
    }
    if (!busy || v->serial != preview->serial) v->geometry_pending = v->endpoint_pending = false;
    v->serial = preview->serial;

    GraphPaint *paint = cui__frame_alloc(ui, sizeof *paint);
    *paint = (GraphPaint){.graph = preview->graph, .view = v, .hover_node = -1, .hover_link = -1,
        .hover_corner = -1, .corner_node = -1, .hover_anchor = {.node = -1},
        .wheel_id = cui_make_id(ui, "extension-graph-wheel")};
    bool keyboard;
    cui_box_begin(ui, &(cui_box){.dir = CUI_STACK, .width = CUI_FILL, .height = CUI_FILL,
                                 .align = CUI_ALIGN_END, .justify = CUI_JUSTIFY_END, .clip = true});
    cui_canvas_result hit = graph_canvas(ui, paint, &keyboard);
    cui_id canvas = ui->last_id;
    cui_row(ui, .pad_right = 12, .pad_bottom = 12, .gap = 6) {
        if (cui_icon_button(ui, CUI_ICON_ZOOM_OUT, .size = CUI_SIZE_SM, .variant = CUI_BUTTON_SECONDARY,
                            .tooltip = "Zoom out", .disabled = v->zoom <= min_zoom))
            v->zoom = fmaxf(min_zoom, v->zoom / 1.25f);
        if (cui_icon_button(ui, CUI_ICON_ZOOM_IN, .size = CUI_SIZE_SM, .variant = CUI_BUTTON_SECONDARY,
                            .tooltip = "Zoom in", .disabled = v->zoom >= max_zoom))
            v->zoom = fminf(max_zoom, v->zoom * 1.25f);
    }
    cui_box_end(ui);
    ui->last_id = canvas; /* Keep the context menu attached to the canvas. */
    cui_popup *menu = cui__popup_get(ui, cui_make_id(ui, "graph-context") ^ 0xC7Cu, false);
    bool menu_open = menu && menu->open;
    /* CUI keeps a context menu open on its trigger, which here fills the canvas. */
    if (menu_open && ui->hot_layer != menu->id &&
        (cui_mouse_clicked(ui, CUI_MOUSE_LEFT) || cui_mouse_clicked(ui, CUI_MOUSE_MIDDLE)))
        cui__popup_set(ui, menu->id, false);

    cJSON *edit = NULL;
    if (!menu_open || cui_mouse_clicked(ui, CUI_MOUSE_RIGHT))
        edit = graph_input(ui, v, paint, hit, editable, busy);
    if (!edit && editable && !busy && keyboard && !v->editing && !v->pressed && !v->panning &&
        (cui_key_pressed(ui, CUI_KEY_DELETE) || cui_key_pressed(ui, CUI_KEY_BACKSPACE))) {
        edit = remove_elements(preview->graph, v, -1, -1, REMOVE_SELECTED_NODES | REMOVE_SELECTED_LINKS);
        if (edit) {
            ui->kpressed[CUI_KEY_DELETE] = ui->kpressed[CUI_KEY_BACKSPACE] = 0;
            v->linking = false;
        }
    }
    if (!edit && !busy && !v->editing && !v->panning) edit = graph_menu(ui, v, paint, editable);
    if (!edit) edit = node_dialog(ui, v, preview->graph);
    return edit;
}

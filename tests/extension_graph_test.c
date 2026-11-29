#include "extensions/graph_ui.h"
#include "extension_temp.h"
#include "file_operations.h"
#include "cui_internal.h"
#include <cui/cui_render.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH = 960, HEIGHT = 650 };

static cJSON *frame(cui_ctx *ui, CedExtensionGraphView *view, const CedExtensionPreview *preview, bool editable) {
    cui_begin_frame(ui, .016f);
    cJSON *edit = ced_extension_graph_body(ui, view, preview, editable, false);
    cui_end_frame(ui);
    return edit;
}

static cui_vec2 point(cui_ctx *ui, float x, float y) {
    cui_rect r = cui_get_rect(ui, cui_make_id(ui, "extension-graph"));
    const float h = CED_GRAPH_HEIGHT - CED_GRAPH_TOP;
    float z = r.w / CED_GRAPH_WIDTH < r.h / h ? r.w / CED_GRAPH_WIDTH : r.h / h;
    assert(z > 0);
    return (cui_vec2){r.x + (r.w - CED_GRAPH_WIDTH*z)*.5f + x*z,
                      r.y + (r.h - h*z)*.5f + (y-CED_GRAPH_TOP)*z};
}

static void move(cui_ctx *ui, float x, float y) {
    cui_vec2 p = point(ui, x, y);
    cui_input_mouse_move(ui, p.x, p.y);
}

static void click_zoom(cui_ctx *ui, CedExtensionGraphView *view, const CedExtensionPreview *preview,
                       const char *label, const char *icon) {
    cui_id id = cui__hash_str(icon, cui_make_id(ui, label));
    cui_rect button = cui_get_rect(ui, id);
    cui_rect canvas = cui_get_rect(ui, cui_make_id(ui, "extension-graph"));
    assert(button.w > 0 && button.h > 0);
    assert(button.x > canvas.x + canvas.w - 84 && button.x + button.w < canvas.x + canvas.w);
    assert(button.y + button.h == canvas.y + canvas.h - 12);
    cui_input_mouse_move(ui, button.x + button.w * .5f, button.y + button.h * .5f);
    assert(!frame(ui, view, preview, true));
    cui_input_mouse_button(ui, CUI_MOUSE_LEFT, true);
    assert(!frame(ui, view, preview, true));
    cui_input_mouse_button(ui, CUI_MOUSE_LEFT, false);
    assert(!frame(ui, view, preview, true));
    assert(!frame(ui, view, preview, true));
}

static cJSON *click_at(cui_ctx *ui, CedExtensionGraphView *view, const CedExtensionPreview *preview,
                       cui_vec2 point) {
    cui_input_mouse_move(ui, point.x, point.y);
    cui_input_mouse_button(ui, CUI_MOUSE_LEFT, true);
    assert(!frame(ui, view, preview, true));
    cui_input_mouse_button(ui, CUI_MOUSE_LEFT, false);
    return frame(ui, view, preview, true);
}

static void settle_ui(cui_ctx *ui, CedExtensionGraphView *view, const CedExtensionPreview *preview) {
    for (int i = 0; i < 24; i++) assert(!frame(ui, view, preview, true));
}

static void open_menu(cui_ctx *ui, CedExtensionGraphView *view, const CedExtensionPreview *preview, float x, float y) {
    move(ui, x, y);
    cui_input_mouse_button(ui, CUI_MOUSE_RIGHT, true);
    assert(!frame(ui, view, preview, true));
    cui_input_mouse_button(ui, CUI_MOUSE_RIGHT, false);
    settle_ui(ui, view, preview);
}

static cui_rect item_rect(cui_ctx *ui, cui_id scope, const char *label) {
    cui_push_id_int(ui, (int)scope);
    cui_rect r = cui_get_rect(ui, cui_make_id(ui, label));
    cui_pop_id(ui);
    return r;
}

static cJSON *click_item(cui_ctx *ui, CedExtensionGraphView *view, const CedExtensionPreview *preview,
                        cui_id scope, const char *label) {
    cui_rect r = item_rect(ui, scope, label);
    assert(r.w > 0 && r.h > 0);
    return click_at(ui, view, preview, (cui_vec2){r.x + r.w * .5f, r.y + r.h * .5f});
}

static void test_menu(cui_ctx *ui, CedExtensionGraphView *view, const CedExtensionPreview *preview) {
    assert(!click_at(ui, view, preview, point(ui, 150, 170)));
    assert(view->selected_nodes[0]);
    cui_input_key(ui, CUI_KEY_NONE, false, CUI_MOD_SHIFT);
    assert(!click_at(ui, view, preview, point(ui, 560, 285)));
    assert(view->selected_nodes[0] && view->selected_nodes[1]);
    assert(!click_at(ui, view, preview, point(ui, 360, 227.5f)));
    assert(view->selected_links[0] && view->selected_nodes[0] && view->selected_nodes[1]);
    cui_input_key(ui, CUI_KEY_NONE, false, 0);

    cui_input_mouse_leave(ui);
    cui_input_key(ui, CUI_KEY_DELETE, true, 0);
    cJSON *edit = frame(ui, view, preview, true);
    cui_input_key(ui, CUI_KEY_DELETE, false, 0);
    assert(edit && !strcmp(ced_ext_json_string(edit, "type"), "removeElements"));
    assert(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(edit, "nodes")) == 2);
    assert(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(edit, "links")) == 1);
    cJSON_Delete(edit);

    cui_id menu = cui_make_id(ui, "graph-context") ^ 0xC7Cu;
    open_menu(ui, view, preview, 350, 420);
    assert(cui__popup_get(ui, menu, false)->open);
    assert(!click_at(ui, view, preview, point(ui, 760, 170)));
    assert(!cui__popup_get(ui, menu, false)->open);
    assert(view->selected_nodes[0] && view->selected_nodes[1] && view->selected_links[0]);
    settle_ui(ui, view, preview);

    open_menu(ui, view, preview, 360, 227.5f);
    assert(view->menu_link == 0 && view->menu_node < 0);
    edit = click_item(ui, view, preview, menu, "Remove Link");
    assert(edit && !strcmp(ced_ext_json_string(edit, "type"), "removeElements"));
    assert(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(edit, "nodes")) == 0);
    assert(cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(edit, "links"), 0)->valueint == 0);
    cJSON_Delete(edit);
    settle_ui(ui, view, preview);

    open_menu(ui, view, preview, 350, 420);
    assert(view->menu_node < 0);
    cui_rect add = item_rect(ui, menu, "Add Node");
    assert(add.w > 0 && add.w < 300);
    edit = click_item(ui, view, preview, menu, "Remove Selected Nodes");
    assert(edit && !strcmp(ced_ext_json_string(edit, "type"), "removeElements"));
    assert(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(edit, "nodes")) == 2);
    cJSON_Delete(edit);
    settle_ui(ui, view, preview);

    open_menu(ui, view, preview, 350, 420);
    edit = click_item(ui, view, preview, menu, "Add Node");
    assert(edit && !strcmp(ced_ext_json_string(edit, "type"), "addNode"));
    assert(cJSON_GetObjectItemCaseSensitive(edit, "x")->valueint == 350);
    assert(cJSON_GetObjectItemCaseSensitive(edit, "y")->valueint == 420);
    cJSON_Delete(edit);
    settle_ui(ui, view, preview);

    open_menu(ui, view, preview, 560, 285);
    assert(view->menu_node == 1 && item_rect(ui, menu, "Open Directory in CED").w == 0);
    assert(!click_at(ui, view, preview, point(ui, 760, 170)));
    settle_ui(ui, view, preview);
    open_menu(ui, view, preview, 150, 170);
    assert(view->menu_node == 0 && item_rect(ui, menu, "Remove Node").w > 0);
    assert(item_rect(ui, menu, "Open Directory in CED").w > 0);
    assert(!click_item(ui, view, preview, menu, "Open Directory in CED"));
    assert(view->directory_node == 0);
    settle_ui(ui, view, preview);
    open_menu(ui, view, preview, 150, 170);
    assert(!click_item(ui, view, preview, menu, "Edit Node…"));
    settle_ui(ui, view, preview);
    assert(view->editing && !strcmp(view->label, "A") && view->icon == 1);
    assert(!strcmp(view->directory, "../project"));
    cui_id dialog = cui_make_id(ui, "Edit Node") ^ 0xD1A106u;
    assert(item_rect(ui, dialog, "node-width").w == 0 && item_rect(ui, dialog, "node-height").w == 0);
    assert(!click_item(ui, view, preview, dialog, "node-icon"));
    settle_ui(ui, view, preview);
    cui_input_text(ui, "Monitor");
    assert(!frame(ui, view, preview, true));
    cui_push_id_int(ui, (int)dialog);
    cui_id list = cui_make_id(ui, "node-icon") ^ 0x5E1Eu;
    cui_push_id_int(ui, (int)list);
    cui_push_id_int(ui, GRAPH_NODE_ICON_COUNT - 1);
    cui_rect option = cui_get_rect(ui, cui_make_id(ui, "Monitor"));
    cui_pop_id(ui);
    cui_pop_id(ui);
    cui_pop_id(ui);
    assert(option.w > 0 && option.h > 0);
    assert(!click_at(ui, view, preview, (cui_vec2){option.x + option.w * .5f, option.y + option.h * .5f}));
    settle_ui(ui, view, preview);
    assert(view->icon == GRAPH_NODE_ICON_COUNT - 1);
    assert(!click_item(ui, view, preview, dialog, "node-directory"));
    cui_input_key(ui, CUI_KEY_A, true, CUI_MOD_PRIMARY);
    assert(!frame(ui, view, preview, true));
    cui_input_key(ui, CUI_KEY_A, false, 0);
    cui_input_key(ui, CUI_KEY_NONE, false, 0);
    cui_input_text(ui, "./new project");
    assert(!frame(ui, view, preview, true));
    assert(!strcmp(view->directory, "./new project"));
    memcpy(view->label, "Renamed", sizeof "Renamed");
    edit = click_item(ui, view, preview, dialog, "Save");
    assert(edit && !strcmp(ced_ext_json_string(edit, "type"), "editNode"));
    assert(!strcmp(ced_ext_json_string(edit, "label"), "Renamed"));
    assert(!strcmp(ced_ext_json_string(edit, "icon"), "monitor"));
    assert(!strcmp(ced_ext_json_string(edit, "localDirectoryPath"), "./new project"));
    assert(!cJSON_GetObjectItemCaseSensitive(edit, "width") && !cJSON_GetObjectItemCaseSensitive(edit, "height"));
    cJSON_Delete(edit);
    settle_ui(ui, view, preview);

    open_menu(ui, view, preview, 150, 170);
    edit = click_item(ui, view, preview, menu, "Remove Node");
    assert(edit && !strcmp(ced_ext_json_string(edit, "type"), "removeElements"));
    assert(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(edit, "nodes")) == 1);
    cJSON_Delete(edit);
    settle_ui(ui, view, preview);
}

static void test_scroll(cui_ctx *ui, CedExtensionGraphView *view, const CedExtensionPreview *preview) {
    move(ui, 420, 270);
    cui_input_scroll(ui, 0, -1);
    assert(!frame(ui, view, preview, true));
    assert(view->pan.x == 0 && view->pan.y == 40 && view->zoom == 1);

    cui_input_key(ui, CUI_KEY_NONE, false, CUI_MOD_SHIFT);
    cui_input_scroll(ui, 0, -1);
    assert(!frame(ui, view, preview, true));
    assert(view->pan.x == 40 && view->pan.y == 40 && view->zoom == 1);

    cui_input_key(ui, CUI_KEY_NONE, false, CUI_MOD_PRIMARY);
    cui_input_scroll(ui, 0, 1);
    assert(!frame(ui, view, preview, true));
    assert(fabsf(view->zoom - 1.12f) < .001f);
    /* Before zooming, the pointer at (420, 270) is over world (460, 310). */
    assert(fabsf((460 - 480 - view->pan.x) * view->zoom + 480 - 420) < .001f);
    assert(fabsf((310 - 352 - view->pan.y) * view->zoom + 352 - 270) < .001f);
    cui_input_key(ui, CUI_KEY_NONE, false, 0);
    view->pan = (cui_vec2){0, 0};
    view->zoom = 1;
    assert(!frame(ui, view, preview, true));
}

static void test_resize(cui_ctx *ui, CedExtensionGraphView *view, const CedExtensionPreview *preview,
                        float x, float y, float dx, float dy, int left, int top, int width, int height) {
    move(ui, x, y);
    assert(!frame(ui, view, preview, true));
    cui_cursor cursor = (dx < 0) == (dy < 0) ? CUI_CURSOR_RESIZE_NWSE : CUI_CURSOR_RESIZE_NESW;
    assert(ui->cursor == cursor);
    cui_input_mouse_button(ui, CUI_MOUSE_LEFT, true);
    assert(!frame(ui, view, preview, true));
    move(ui, x + dx, y + dy);
    assert(!frame(ui, view, preview, true));
    assert(ui->cursor == cursor);
    assert(view->drag_x == left && view->drag_y == top && view->drag_w == width && view->drag_h == height);
    cui_input_mouse_button(ui, CUI_MOUSE_LEFT, false);
    cJSON *edit = frame(ui, view, preview, true);
    assert(edit && !strcmp(ced_ext_json_string(edit, "type"), "resizeNode"));
    assert(cJSON_GetObjectItemCaseSensitive(edit, "x")->valueint == left);
    assert(cJSON_GetObjectItemCaseSensitive(edit, "y")->valueint == top);
    assert(cJSON_GetObjectItemCaseSensitive(edit, "width")->valueint == width);
    assert(cJSON_GetObjectItemCaseSensitive(edit, "height")->valueint == height);
    cJSON_Delete(edit);
}

static cJSON *drag_between(cui_ctx *ui, CedExtensionGraphView *view, const CedExtensionPreview *preview,
                           float x, float y, float end_x, float end_y) {
    move(ui, x, y);
    assert(!frame(ui, view, preview, true));
    cui_input_mouse_button(ui, CUI_MOUSE_LEFT, true);
    assert(!frame(ui, view, preview, true));
    move(ui, end_x, end_y);
    assert(!frame(ui, view, preview, true));
    cui_input_mouse_button(ui, CUI_MOUSE_LEFT, false);
    return frame(ui, view, preview, true);
}

static void assert_anchor(cJSON *anchor, int node, const char *side, double offset) {
    assert(cJSON_GetObjectItemCaseSensitive(anchor, "node")->valueint == node);
    assert(!strcmp(ced_ext_json_string(anchor, "side"), side));
    assert(fabs(cJSON_GetObjectItemCaseSensitive(anchor, "offset")->valuedouble - offset) < 1e-6);
}

static void test_zoomed_grid(cui_ctx *ui, CedExtensionGraphView *view, const CedExtensionPreview *preview) {
    /* At 50%, only every other 24-unit grid point is visible. */
    view->zoom = .5f;
    view->pan = (cui_vec2){80, -35};
    assert(!frame(ui, view, preview, true));
    const float center_x = CED_GRAPH_WIDTH * .5f;
    const float center_y = (CED_GRAPH_TOP + CED_GRAPH_HEIGHT) * .5f;
    float x = center_x + (150 - center_x - view->pan.x) * view->zoom;
    float y = center_y + (170 - center_y - view->pan.y) * view->zoom;
    cJSON *edit = drag_between(ui, view, preview, x, y, x - 131 * view->zoom, y + 55 * view->zoom);
    assert(edit && !strcmp(ced_ext_json_string(edit, "type"), "moveNode"));
    assert(cJSON_GetObjectItemCaseSensitive(edit, "x")->valueint == -48);
    assert(cJSON_GetObjectItemCaseSensitive(edit, "y")->valueint == 180);
    cJSON_Delete(edit);
    view->zoom = 1;
    view->pan = (cui_vec2){0, 0};
    assert(!frame(ui, view, preview, true));
}

static void test_link_ends(cui_ctx *ui, CedExtensionGraphView *view, CedExtensionPreview *preview) {
    CedExtensionGraph *graph = preview->graph;
    assert(!click_at(ui, view, preview, point(ui, 360, 227.5f)));
    assert(view->selected_links[0]);
    assert(!drag_between(ui, view, preview, 220, 170, 400, 400));
    assert(view->selected_links[0]);

    cJSON *edit = drag_between(ui, view, preview, 220, 170, 155, 143);
    assert(edit && !strcmp(ced_ext_json_string(edit, "type"), "moveLinkEnd"));
    assert(cJSON_GetObjectItemCaseSensitive(edit, "linkIndex")->valueint == 0);
    assert(!strcmp(ced_ext_json_string(edit, "end"), "from"));
    assert_anchor(cJSON_GetObjectItemCaseSensitive(edit, "anchor"), 0, "top", .5);
    cJSON_Delete(edit);

    edit = drag_between(ui, view, preview, 500, 285, 130, 200);
    assert(edit && !strcmp(ced_ext_json_string(edit, "type"), "moveLinkEnd"));
    assert(!strcmp(ced_ext_json_string(edit, "end"), "to"));
    assert_anchor(cJSON_GetObjectItemCaseSensitive(edit, "anchor"), 0, "bottom", .25);
    cJSON_Delete(edit);

    CedGraphAnchor old = graph->links[0].to;
    graph->links[0].to = view->endpoint_drop;
    view->endpoint_pending = true;
    preview->serial++;
    assert(!frame(ui, view, preview, true));
    assert(view->selected_links[0] && !view->endpoint_pending);
    graph->links[0].to = old;

    assert(!click_at(ui, view, preview, point(ui, 400, 400)));
    edit = drag_between(ui, view, preview, 155, 143, 575, 323);
    assert(edit && !strcmp(ced_ext_json_string(edit, "type"), "addLink"));
    cJSON *link = cJSON_GetObjectItemCaseSensitive(edit, "link");
    assert(!strcmp(ced_ext_json_string(link, "style"), "solid"));
    assert(!strcmp(ced_ext_json_string(link, "direction"), "forward"));
    assert_anchor(cJSON_GetObjectItemCaseSensitive(link, "from"), 0, "top", .5);
    assert_anchor(cJSON_GetObjectItemCaseSensitive(link, "to"), 1, "bottom", .5);
    cJSON_Delete(edit);
}

static void test_refresh(void) {
    CedExtensions *manager = calloc(1, sizeof *manager);
    assert(manager);
    manager->trusted = true;
    manager->job.running = true; /* Hold the renderer's reply while drawing the prior graph. */
    CedExtensionInstance *instance = &manager->instances[0];
    instance->manager = manager;
    instance->record.granted = CED_EXT_READ | CED_EXT_EDIT;
    instance->document_grants[0] = 1;
    instance->grant_count = 1;
    CedExtensionRenderer renderer = {0};
    CedDocument document = {.id = 1, .version = 1};
    const CedExtensionPreview *preview = ced_extensions_preview(instance, &renderer, &document);
    CedExtensionGraph *ready = calloc(1, sizeof *ready);
    assert(ready);
    manager->preview.graph = ready;
    manager->preview.graph_version = document.version;
    manager->preview.serial = 1;

    uint64_t key = preview->key;
    document.version++;
    ced_extensions_document_changed(manager, &document, 1);
    preview = ced_extensions_preview(instance, &renderer, &document);
    assert(preview->graph == ready && preview->graph_version == 1 && preview->serial == 1);
    assert(preview->version == document.version && preview->key != key);
    cJSON *edit = cJSON_CreateObject();
    assert(edit && !ced_extensions_graph_edit(instance, &renderer, &document, edit));
    cJSON_Delete(edit);

    instance->grant_count = 0;
    assert(!ced_extensions_preview(instance, &renderer, &document)->graph);
    ced_extensions_preview_clear(manager);
    free(manager);
}

static void test_keep_diagram(void) {
    CedExtensions *manager = calloc(1, sizeof *manager);
    assert(manager);
    manager->trusted = true;
    manager->count = 1;
    CedExtensionInstance *instance = &manager->instances[0];
    instance->manager = manager;
    instance->record.granted = CED_EXT_READ;
    instance->document_grants[0] = 1;
    instance->grant_count = 1;
    CedDocument document = {.id = 1, .version = 1, .path = "diagram.asln"};
    CedExtensionGraph *graph = calloc(1, sizeof *graph);
    assert(graph);
    graph->node_count = 1;
    manager->preview = (CedExtensionPreview){.owner = instance, .document = 1,
        .graph_version = 1, .serial = 1, .graph = graph};
    ced_extensions_keep_diagram(manager, &document);
    ced_extensions_workspace(manager, "project", document.id);
    assert(!manager->preview.graph && !ced_extensions_authorized(instance, &document));
    const CedExtensionPreview *kept = ced_extensions_kept_diagram(manager, &document);
    assert(kept && kept->graph->node_count == 1);
    document.version++;
    assert(!ced_extensions_kept_diagram(manager, &document));
    document.version--;
    ced_extensions_document_closed(manager, document.id);
    assert(!ced_extensions_kept_diagram(manager, &document) && !manager->kept_grant_pending);
    free(manager);
}

static bool record_folder(void *user, const char *path) {
    char *opened = user;
    snprintf(opened, CED_PATH, "%s", path);
    return true;
}

static void test_open_directory(void) {
    char root[CED_PATH], parent[CED_PATH], folder[CED_PATH], opened[CED_PATH] = {0}, error[CED_ERROR];
    extension_temp("ced-graph-directory-XXXXXX", root, parent);
    assert(ced_join(folder, sizeof folder, root, "Local Project") && !mkdir(folder, 0700));
    CedExtensions *manager = calloc(1, sizeof *manager);
    assert(manager);
    manager->trusted = true;
    manager->host = (CedExtensionHost){.user = opened, .open_folder = record_folder};
    CedExtensionInstance *instance = &manager->instances[0];
    instance->manager = manager;
    instance->record.granted = CED_EXT_READ;
    instance->document_grants[0] = 1;
    instance->grant_count = 1;
    CedDocument document = {.id = 1, .version = 1};
    assert(ced_join(document.path, sizeof document.path, root, "diagram.asln"));
    CedExtensionGraph *graph = calloc(1, sizeof *graph);
    assert(graph);
    graph->node_count = 1;
    manager->preview = (CedExtensionPreview){.owner = instance, .document = 1, .graph_version = 1, .graph = graph};

    strcpy(graph->directories[0], "./Local Project");
    assert(ced_extensions_open_graph_directory(instance, &document, 0));
    assert(ced_ext_path_equal(opened, folder));
    strcpy(graph->directories[0], "missing");
    assert(!ced_extensions_open_graph_directory(instance, &document, 0));
    snprintf(graph->directories[0], sizeof graph->directories[0], "%s", folder);
    assert(ced_extensions_open_graph_directory(instance, &document, 0));
    document.version++;
    assert(!ced_extensions_open_graph_directory(instance, &document, 0));
    ced_extensions_preview_clear(manager);
    free(manager);
    assert(ced_file_delete(parent, root, error));
}

int main(void) {
    test_open_directory();
    test_refresh();
    test_keep_diagram();
    const char *json = "{\"nodes\":[{\"label\":\"A\",\"x\":100,\"y\":140,\"width\":120,\"height\":60,\"icon\":\"folder\",\"localDirectoryPath\":\"../project\"},"
        "{\"label\":\"B\",\"x\":500,\"y\":250,\"width\":140,\"height\":70}],"
        "\"links\":[{\"from\":{\"node\":0,\"side\":\"right\",\"offset\":0.5},"
        "\"to\":{\"node\":1,\"side\":\"left\",\"offset\":0.5},\"style\":\"dashed\",\"direction\":\"both\"}]}";
    cJSON *body = cJSON_Parse(json);
    char error[CED_ERROR] = {0};
    CedExtensionGraph *graph = ced_extension_graph_decode(body, error);
    assert(graph && graph->node_count == 2 && graph->link_count == 1);
    cJSON *end = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(body, "links"), 0), "to");
    cJSON_SetNumberValue(cJSON_GetObjectItemCaseSensitive(end, "node"), 2);
    assert(!ced_extension_graph_decode(body, error));
    cJSON_Delete(body);

    assert(graph->nodes[0].icon == 1 && graph->nodes[1].icon == 0);
    assert(!strcmp(graph->directories[0], "../project") && !graph->directories[1][0]);
    graph->node_details = graph->link_end_edits = true;
    CedExtensionPreview preview = {.key = 1, .graph = graph};
    CedExtensionGraphView view = {0};
    cui_sw_renderer *sw = cui_sw_create();
    cui_ctx *ui = cui_create(&(cui_ctx_desc){.renderer = cui_sw_iface(sw)});
    assert(sw && ui);
    cui_set_viewport(ui, WIDTH, HEIGHT, 1);
    cui_input_mouse_leave(ui);
    assert(!frame(ui, &view, &preview, true));
    assert(!frame(ui, &view, &preview, true));
    unsigned char *pixels = malloc(WIDTH * HEIGHT * 4); assert(pixels);
    cui_vec2 edge = point(ui, 158, 140);
    size_t pixel = ((size_t)(int)edge.y * WIDTH + (int)edge.x) * 4;
    cui_sw_render(sw, cui_get_draw_data(ui), pixels, WIDTH, HEIGHT, WIDTH*4, CUI_SW_RGBA);
    cui_rect canvas = cui_get_rect(ui, cui_make_id(ui, "extension-graph"));
    assert(canvas.x == 0 && canvas.y == 0 && canvas.w == WIDTH && canvas.h == HEIGHT);
    float old_top = canvas.y + (canvas.h - (CED_GRAPH_HEIGHT - CED_GRAPH_TOP)) * .5f;
    assert(old_top > canvas.y + 5);
    size_t margin = ((size_t)((int)canvas.y + 4) * WIDTH + 4) * 4;
    cui_color background = cui_color_of(ui, CUI_COLOR_SURFACE_MUTED);
    assert(!memcmp(pixels + margin, &background, sizeof background));

    assert(!click_at(ui, &view, &preview, point(ui, 360, 227.5f)));
    assert(view.selected_links[0]);
    click_zoom(ui, &view, &preview, "Zoom in", CUI_ICON_ZOOM_IN);
    assert(view.zoom == 1.25f && view.selected_links[0]);
    preview.key++;
    assert(!frame(ui, &view, &preview, true));
    assert(view.zoom == 1.25f);
    click_zoom(ui, &view, &preview, "Zoom out", CUI_ICON_ZOOM_OUT);
    assert(view.zoom == 1 && view.selected_links[0]);
    assert(!click_at(ui, &view, &preview, point(ui, 400, 400)));
    cui_input_mouse_leave(ui);
    assert(!frame(ui, &view, &preview, true));
    cui_sw_render(sw, cui_get_draw_data(ui), pixels, WIDTH, HEIGHT, WIDTH*4, CUI_SW_RGBA);
    unsigned char resting[4];
    memcpy(resting, pixels + pixel, sizeof resting);

    move(ui, 150, 170);
    assert(!frame(ui, &view, &preview, true));
    cui_sw_render(sw, cui_get_draw_data(ui), pixels, WIDTH, HEIGHT, WIDTH*4, CUI_SW_RGBA);
    assert(memcmp(resting, pixels + pixel, sizeof resting));
    cui_input_mouse_button(ui, CUI_MOUSE_LEFT, true);
    assert(!frame(ui, &view, &preview, true));
    move(ui, 222, 220);
    assert(!frame(ui, &view, &preview, true));
    assert(view.pressed && view.moved && view.drag_x == 168 && view.drag_y == 180);
    cui_input_mouse_button(ui, CUI_MOUSE_LEFT, false);
    cJSON *edit = frame(ui, &view, &preview, true);
    assert(edit && !strcmp(ced_ext_json_string(edit, "type"), "moveNode"));
    assert(cJSON_GetObjectItemCaseSensitive(edit, "node")->valueint == 0);
    assert(cJSON_GetObjectItemCaseSensitive(edit, "x")->valueint == 168);
    assert(cJSON_GetObjectItemCaseSensitive(edit, "y")->valueint == 180);
    cJSON_Delete(edit);

    move(ui, 130, 140);
    assert(!frame(ui, &view, &preview, true));
    cui_input_mouse_button(ui, CUI_MOUSE_LEFT, true);
    assert(!frame(ui, &view, &preview, true));
    move(ui, 605, 250);
    assert(!frame(ui, &view, &preview, true));
    cui_input_mouse_button(ui, CUI_MOUSE_LEFT, false);
    edit = frame(ui, &view, &preview, true);
    assert(edit && !strcmp(ced_ext_json_string(edit, "type"), "addLink"));
    cJSON *link = cJSON_GetObjectItemCaseSensitive(edit, "link");
    assert(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(link, "from"), "offset")->valuedouble == .25);
    assert(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(link, "to"), "offset")->valuedouble == .75);
    cJSON_Delete(edit);

    move(ui, 150, 170);
    cui_input_mouse_button(ui, CUI_MOUSE_LEFT, true);
    assert(!frame(ui, &view, &preview, true));
    preview.key++;
    move(ui, 222, 220);
    cui_input_mouse_button(ui, CUI_MOUSE_LEFT, false);
    assert(!frame(ui, &view, &preview, true));

    test_link_ends(ui, &view, &preview);
    test_menu(ui, &view, &preview);
    test_scroll(ui, &view, &preview);
    test_resize(ui, &view, &preview, 100, 140, -30, -22, 72, 108, 148, 92);
    test_resize(ui, &view, &preview, 220, 140, 30, -22, 100, 108, 140, 92);
    test_resize(ui, &view, &preview, 100, 200, -30, 20, 72, 140, 148, 88);
    test_resize(ui, &view, &preview, 220, 200, 30, 20, 100, 140, 140, 88);
    test_resize(ui, &view, &preview, 100, 140, 123, 61, 168, 156, 52, 44);

    move(ui, 150, 170);
    cui_input_mouse_button(ui, CUI_MOUSE_LEFT, true);
    assert(!frame(ui, &view, &preview, true));
    move(ui, 150, 76);
    assert(!frame(ui, &view, &preview, true));
    cui_input_mouse_button(ui, CUI_MOUSE_LEFT, false);
    edit = frame(ui, &view, &preview, true);
    assert(edit && cJSON_GetObjectItemCaseSensitive(edit, "y")->valueint == 36);
    cJSON_Delete(edit);

    move(ui, 400, 400);
    cui_input_mouse_button(ui, CUI_MOUSE_MIDDLE, true);
    assert(!frame(ui, &view, &preview, true));
    move(ui, 450, 430);
    assert(!frame(ui, &view, &preview, true));
    cui_input_mouse_button(ui, CUI_MOUSE_MIDDLE, false);
    assert(!frame(ui, &view, &preview, true));
    assert(view.pan.x == -50 && view.pan.y == -30);
    test_zoomed_grid(ui, &view, &preview);

    graph->nodes[1].x = CED_GRAPH_MAX_COORDINATE;
    assert(!frame(ui, &view, &preview, true));
    free(pixels);
    cui_destroy(ui);
    cui_sw_destroy(sw);
    free(graph);
    puts("OK: native graph scroll, resize, link endpoints, selection and removal");
}

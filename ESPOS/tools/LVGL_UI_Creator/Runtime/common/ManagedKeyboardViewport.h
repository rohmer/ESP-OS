#pragma once
#include <lvgl.h>
#include <stdbool.h>
#include <stdint.h>

static inline void lvgl_runtime_viewport_transform_area(const lv_obj_t *object, lv_area_t *area,
    lv_obj_point_transform_flag_t flags)
{
    lv_point_t points[4] = {{area->x1, area->y1}, {area->x2, area->y1},
                            {area->x1, area->y2}, {area->x2, area->y2}};
    lv_obj_transform_point_array(object, points, 4, flags);
    area->x1 = area->x2 = points[0].x; area->y1 = area->y2 = points[0].y;
    for(unsigned i = 1; i < 4; ++i) {
        if(points[i].x < area->x1) area->x1 = points[i].x;
        if(points[i].x > area->x2) area->x2 = points[i].x;
        if(points[i].y < area->y1) area->y1 = points[i].y;
        if(points[i].y > area->y2) area->y2 = points[i].y;
    }
}

/* Fit a project-managed keyboard to the visible display, without changing the
 * authored canvas. The caller owns focus/reveal and resize-event lifetimes.
 * Keeping this helper C-compatible gives compiled-C and Protobuf exports the
 * same geometry, including padded parents and portrait displays. */
static inline bool lvgl_runtime_fit_managed_keyboard_viewport(lv_obj_t *keyboard, int32_t authored_height)
{
    lv_obj_t *parent = lv_obj_get_parent(keyboard);
    if (!parent) return false;
    lv_display_t *display = lv_obj_get_display(keyboard);
    lv_obj_update_layout(parent);
    lv_area_t content;
    lv_obj_get_content_coords(parent, &content);
    lv_area_t visible = {0, 0, lv_display_get_horizontal_resolution(display) - 1,
                        lv_display_get_vertical_resolution(display) - 1};
    /* LVGL object coords are logical, while the display viewport is physical.
     * Invert the complete parent transform before intersecting them; otherwise
     * an 800-pixel display would shrink a 1024-wide fitted keyboard twice. */
    lvgl_runtime_viewport_transform_area(parent, &visible, LV_OBJ_POINT_TRANSFORM_FLAG_INVERSE_RECURSIVE);
    for (lv_obj_t *clip = parent; clip; clip = lv_obj_get_parent(clip)) {
        if (clip == parent || !lv_obj_is_overflow_visible(clip)) {
            lv_area_t area;
            lv_obj_get_content_coords(clip, &area);
            if(clip != parent) {
                lvgl_runtime_viewport_transform_area(clip, &area, LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);
                lvgl_runtime_viewport_transform_area(parent, &area, LV_OBJ_POINT_TRANSFORM_FLAG_INVERSE_RECURSIVE);
            }
            if (visible.x1 < area.x1) visible.x1 = area.x1;
            if (visible.y1 < area.y1) visible.y1 = area.y1;
            if (visible.x2 > area.x2) visible.x2 = area.x2;
            if (visible.y2 > area.y2) visible.y2 = area.y2;
        }
    }
    int32_t width = visible.x2 - visible.x1 + 1;
    int32_t available = visible.y2 - visible.y1 + 1;
    if (width < 1 || available < 2) return false;
    /* Leave room for the edited field on small screens. Preserve the usual
     * authored 240-pixel height on both 800x480 and 480x800 displays. */
    int32_t limit = available * 3 / 5;
    if (limit < 2) limit = 2;
    int32_t height = authored_height < limit ? authored_height : limit;
    if (height < 2) height = 2;
    lv_obj_set_floating(keyboard, true);
    lv_obj_set_ignore_layout(keyboard, true);
    lv_obj_set_style_align(keyboard, LV_ALIGN_TOP_LEFT, 0);
    lv_obj_set_style_translate_x(keyboard, 0, 0);
    lv_obj_set_style_translate_y(keyboard, 0, 0);
    lv_obj_set_style_margin_all(keyboard, 0, 0);
    lv_obj_set_style_min_width(keyboard, 0, 0);
    lv_obj_set_style_min_height(keyboard, 0, 0);
    lv_obj_set_style_max_width(keyboard, width, 0);
    lv_obj_set_style_max_height(keyboard, height, 0);
    lv_obj_set_size(keyboard, width, height);
    lv_obj_set_pos(keyboard, visible.x1 - content.x1,
                   visible.y2 + 1 - height - content.y1);
    lv_obj_update_layout(keyboard);
    return true;
}

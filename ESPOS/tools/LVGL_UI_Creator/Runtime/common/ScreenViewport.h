#pragma once
#include <lvgl.h>
#include <stdbool.h>
#include <stdint.h>
#include <limits.h>

/* LVGL intentionally ignores public size setters on real screen roots. This
 * one scoped geometry bridge matches update_resolution() in the pinned 9.6
 * source; it does not change the display resolution or driver buffer size. */
#if LVGL_VERSION_MAJOR != 9 || LVGL_VERSION_MINOR != 6
#error ESPOS screen viewport geometry requires the audited LVGL 9.6 ABI
#endif
#if __has_include(<src/core/lv_obj_private.h>)
#include <src/core/lv_obj_private.h>
#else
#include <lv_obj_private.h>
#endif

static inline lv_obj_tree_walk_res_t lvgl_runtime_viewport_mark_layout(lv_obj_t *object, void *context)
{
    (void)context;
    lv_obj_mark_layout_as_dirty(object);
    return LV_OBJ_TREE_WALK_NEXT;
}

static inline bool lvgl_runtime_screen_logical_size(lv_obj_t *screen, int32_t width, int32_t height)
{
    lv_area_t previous;
    lv_obj_get_coords(screen, &previous);
    if(lv_area_get_width(&previous) == width && lv_area_get_height(&previous) == height) return true;
    lv_obj_invalidate(screen);
    lv_area_set_width(&screen->coords, width);
    lv_area_set_height(&screen->coords, height);
    if(lv_obj_send_event(screen, LV_EVENT_SIZE_CHANGED, &previous) == LV_RESULT_INVALID) return false;
    /* A user SIZE_CHANGED handler may delete the screen; never touch it again
     * in that case. The event result is LVGL's normal deletion guard. */
    lv_obj_tree_walk(screen, lvgl_runtime_viewport_mark_layout, NULL);
    lv_obj_update_layout(screen);
    lv_obj_invalidate(screen);
    return true;
}

/* Immutable per-instance authored baseline. Recompute every fit from these
 * values; never multiply an already fitted transform after rotation/resize. */
typedef struct {
    bool captured;
    int32_t width, height;
    int32_t origin_x, origin_y, pivot_x, pivot_y;
    int32_t scale_x, scale_y;
} lvgl_runtime_screen_viewport_t;

static inline int32_t lvgl_runtime_viewport_round(int64_t value)
{
    value = value < 0 ? -((-value + 128) / 256) : (value + 128) / 256;
    if(value > INT32_MAX) return INT32_MAX;
    if(value < INT32_MIN) return INT32_MIN;
    return (int32_t)value;
}

static inline bool lvgl_runtime_restore_screen_viewport(lv_obj_t *screen,
    const lvgl_runtime_screen_viewport_t *baseline)
{
    if(!screen || !baseline) return false;
    if(!baseline->captured) return true;
    lv_obj_set_size(screen, baseline->width, baseline->height);
    lv_obj_set_style_transform_scale_x(screen, baseline->scale_x, 0);
    lv_obj_set_style_transform_scale_y(screen, baseline->scale_y, 0);
    lv_obj_set_pos(screen, baseline->origin_x, baseline->origin_y);
    return lvgl_runtime_screen_logical_size(screen, baseline->width, baseline->height);
}

static inline bool lvgl_runtime_fit_screen_viewport(lv_obj_t *screen,
    lvgl_runtime_screen_viewport_t *baseline, int32_t authored_width, int32_t authored_height)
{
    if(!screen || !baseline || authored_width < 1 || authored_height < 1) return false;
    lv_display_t *display = lv_obj_get_display(screen);
    if(!display) return false;
#if LV_DRAW_TRANSFORM_USE_MATRIX
    /* A custom matrix takes precedence over style transforms in LVGL. Do not
     * silently replace an authored matrix with the viewport's style scaling. */
    if(lv_obj_get_transform(screen)) return false;
#endif
    lv_obj_set_size(screen, authored_width, authored_height);
    /* Resolution changes update screen coords directly even if their authored
     * width/height styles are unchanged. Force logical layout back to baseline. */
    if(!lvgl_runtime_screen_logical_size(screen, authored_width, authored_height)) return false;
    if(!baseline->captured) {
        lv_area_t area;
        lv_obj_get_coords(screen, &area);
        baseline->width = authored_width; baseline->height = authored_height;
        baseline->origin_x = area.x1; baseline->origin_y = area.y1;
        baseline->pivot_x = lv_obj_get_style_transform_pivot_x(screen, LV_PART_MAIN);
        baseline->pivot_y = lv_obj_get_style_transform_pivot_y(screen, LV_PART_MAIN);
        if(LV_COORD_IS_PCT(baseline->pivot_x)) baseline->pivot_x =
            (int32_t)((int64_t)LV_COORD_GET_PCT(baseline->pivot_x) * authored_width / 100);
        if(LV_COORD_IS_PCT(baseline->pivot_y)) baseline->pivot_y =
            (int32_t)((int64_t)LV_COORD_GET_PCT(baseline->pivot_y) * authored_height / 100);
        baseline->scale_x = lv_obj_get_style_transform_scale_x_safe(screen, LV_PART_MAIN);
        baseline->scale_y = lv_obj_get_style_transform_scale_y_safe(screen, LV_PART_MAIN);
        baseline->captured = true;
    }
    const int32_t physical_width = lv_display_get_horizontal_resolution(display);
    const int32_t physical_height = lv_display_get_vertical_resolution(display);
    int64_t q = (int64_t)physical_width * 256 / baseline->width;
    const int64_t qy = (int64_t)physical_height * 256 / baseline->height;
    if(q > qy) q = qy;
    if(q < 1) q = 1;
    if(q > 65535) q = 65535;
    const int32_t fitted_width = (int32_t)(((int64_t)baseline->width * q + 255) / 256);
    const int32_t fitted_height = (int32_t)(((int64_t)baseline->height * q + 255) / 256);
    const int32_t left = (physical_width - fitted_width) / 2;
    const int32_t top = (physical_height - fitted_height) / 2;
    /* Compose an outer uniform fit with the authored scale/rotation/pivot.
     * Keeping the pivot requires O'=offset+s*O+(s-1)*P. Other root styles,
     * including authored rotation, colors and opacity, remain untouched. */
    lv_obj_set_style_transform_scale_x(screen, lvgl_runtime_viewport_round((int64_t)baseline->scale_x * q), 0);
    lv_obj_set_style_transform_scale_y(screen, lvgl_runtime_viewport_round((int64_t)baseline->scale_y * q), 0);
    lv_obj_set_pos(screen,
        left + lvgl_runtime_viewport_round((int64_t)baseline->origin_x * q + (q - 256) * baseline->pivot_x),
        top + lvgl_runtime_viewport_round((int64_t)baseline->origin_y * q + (q - 256) * baseline->pivot_y));
    lv_obj_update_layout(screen);
    return true;
}

/* Own a child of the display's bottom layer instead of changing that layer's
 * styles. Removing the UI restores any previous application's layer contents. */
static inline lv_obj_t *lvgl_runtime_create_viewport_backdrop(lv_display_t *display)
{
    lv_obj_t *object = lv_obj_create(lv_display_get_layer_bottom(display));
    if(!object) return NULL;
    lv_obj_remove_style_all(object);
    lv_obj_set_floating(object, true);
    lv_obj_set_ignore_layout(object, true);
    lv_obj_set_clickable(object, false);
    lv_obj_set_scrollable(object, false);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
    lv_obj_set_hidden(object, true);
    return object;
}

static inline void lvgl_runtime_update_viewport_backdrop(lv_obj_t *backdrop, lv_obj_t *screen)
{
    if(!backdrop) return;
    if(!screen) { lv_obj_set_hidden(backdrop, true); return; }
    lv_display_t *display = lv_obj_get_display(screen);
    lv_obj_set_pos(backdrop, 0, 0);
    lv_obj_set_size(backdrop, lv_display_get_horizontal_resolution(display), lv_display_get_vertical_resolution(display));
    lv_obj_set_style_bg_color(backdrop, lv_obj_get_style_bg_color(screen, LV_PART_MAIN), 0);
    lv_obj_set_hidden(backdrop, false);
}

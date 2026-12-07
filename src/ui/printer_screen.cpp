#include "printer_screen.h"
#include "page_rotation.h"
#include "print_duration.h"
#include "print_result.h"
#include "heater_fill.h"
#include "assets/icons/telemetry_icons.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string_view>

#include "network/creality_client.h"

LV_IMG_DECLARE(gif_creality);
LV_IMG_DECLARE(gif_homing_green);
LV_IMG_DECLARE(gif_probing_green);
LV_IMG_DECLARE(gif_input_shaping_green);
LV_IMG_DECLARE(gif_qgling_green);
LV_IMG_DECLARE(ui_img_nozzle_gray_png);
LV_IMG_DECLARE(ui_img_nozzle_red_png);
LV_IMG_DECLARE(ui_img_bed_gray_png);
LV_IMG_DECLARE(ui_img_bed_red_png);
LV_FONT_DECLARE(ui_font_InterSemiBold18);
LV_FONT_DECLARE(ui_font_InterSemiBold24);
LV_FONT_DECLARE(ui_font_InterSemiBold48);

namespace {
using creality::State;
constexpr uint32_t green = 0x329A40, yellow = 0xFFD468, red = 0xE05252, grey = 0xB0B0B0;
constexpr uint32_t pause_orange = 0xFF8020, pause_track = 0x4A2913;
constexpr int print_title_top = 42, print_filename_top = 70, print_filename_width = 142;
constexpr int print_indicator_top = 90, print_readout_top = 155, print_lower_top = 183;
constexpr int print_sign_top = print_indicator_top + 12, print_sign_height = 37;
enum class View { none, logo, last_print, temperatures, progress, details, operation, nozzle_heat, bed_heat,
                  object_detection, completed_checkmark, result, paused, stopping, fault };

const lv_img_dsc_t *centered_art(View view)
{
    switch (view) {
    case View::logo: return &gif_creality;
    default: return nullptr;
    }
}
printer_ui::PrintResult last_print;
State shown_state = State::offline;
View shown_view = View::none;
printer_ui::PageRotation page_rotation;
lv_obj_t *eta = nullptr;
lv_obj_t *gif = nullptr, *arc = nullptr, *title = nullptr, *primary = nullptr;
lv_obj_t *secondary = nullptr, *detail = nullptr, *footer = nullptr;
lv_obj_t *heater = nullptr;
lv_obj_t *chamber_glyph = nullptr, *nozzle_value = nullptr, *bed_value = nullptr;
lv_obj_t *runout = nullptr;
int heater_percent = 0;
int32_t checkmark_phase = 0;
const lv_img_dsc_t *shown_operation_art = nullptr;

std::string_view operation_name(std::string_view sub)
{
    return sub.substr(0, sub.find(';'));
}

const lv_img_dsc_t *operation_art(State state, std::string_view sub)
{
    const auto name = operation_name(sub);
    if (state == State::self_testing) {
        if (name == "step 2") return &gif_homing_green;
        if (name == "step 4") return &gif_probing_green;
        if (name == "step 5") return &gif_qgling_green;
        return nullptr;
    }
    if (state == State::processing && name == "Homing") return &gif_homing_green;
    if (state == State::processing && name == "Input shaping") return &gif_input_shaping_green;
    if (state == State::processing && name == "Bed leveling") return &gif_qgling_green;
    return nullptr;
}

const char *self_test_name(std::string_view sub)
{
    const auto name = operation_name(sub);
    if (name == "step 1") return "1: Foreign object detection";
    if (name == "step 2") return "2: Homing";
    if (name == "step 3") return "3: Nozzle cleaning";
    if (name == "step 4") return "4: Probing";
    if (name == "step 5") return "5: Bed leveling";
    return nullptr;
}

void draw_magnifier(lv_event_t *event)
{
    auto *draw = lv_event_get_draw_ctx(event);
    lv_area_t bounds;
    lv_obj_get_coords(lv_event_get_target(event), &bounds);
    const auto size = lv_area_get_width(&bounds);
    const auto point = [&](int x, int y) {
        return lv_point_t{static_cast<lv_coord_t>(bounds.x1 + size * x / 100),
                          static_cast<lv_coord_t>(bounds.y1 + size * y / 100)};
    };

    lv_draw_line_dsc_t handle;
    lv_draw_line_dsc_init(&handle);
    handle.color = lv_color_hex(green);
    handle.width = size * 19 / 100;
    handle.round_start = handle.round_end = 1;
    const auto base = point(59, 59);
    const auto tip = point(90, 90);
    lv_draw_line(draw, &handle, &base, &tip);

    lv_draw_arc_dsc_t lens;
    lv_draw_arc_dsc_init(&lens);
    lens.color = handle.color;
    lens.width = size * 10 / 100;
    const auto center = point(36, 36);
    lv_draw_arc(draw, &lens, &center, size * 36 / 100, 0, 360);
    lens.width = size * 5 / 100;
    lens.rounded = 1;
    lv_draw_arc(draw, &lens, &center, size * 22 / 100, 143, 217);
}

void draw_checkmark(lv_event_t *event)
{
    auto *draw = lv_event_get_draw_ctx(event);
    lv_area_t bounds;
    lv_obj_get_coords(lv_event_get_target(event), &bounds);
    const lv_point_t center{static_cast<lv_coord_t>(bounds.x1 + 72), static_cast<lv_coord_t>(bounds.y1 + 72)};
    lv_draw_arc_dsc_t circle;
    lv_draw_arc_dsc_init(&circle);
    circle.color = lv_color_hex(green);
    circle.width = 9;
    circle.rounded = 1;
    const auto sweep = std::min<int32_t>(checkmark_phase * 360 / 550, 360);
    if (sweep == 360) lv_draw_arc(draw, &circle, &center, 67, 0, 360);
    else if (sweep > 0) lv_draw_arc(draw, &circle, &center, 67, 270, (270 + sweep) % 360);

    lv_draw_line_dsc_t tick;
    lv_draw_line_dsc_init(&tick);
    tick.color = circle.color;
    tick.width = 11;
    tick.round_start = tick.round_end = 1;
    const lv_point_t points[] = {{-32, 0}, {-10, 22}, {35, -25}};
    for (int segment = 0; segment < 2; ++segment) {
        const auto amount = std::clamp<int32_t>(checkmark_phase - 400 - segment * 220, 0, 220);
        if (amount == 0) break;
        const auto start = points[segment];
        const auto end = points[segment + 1];
        const lv_point_t from{static_cast<lv_coord_t>(center.x + start.x), static_cast<lv_coord_t>(center.y + start.y)};
        const lv_point_t to{static_cast<lv_coord_t>(from.x + (end.x - start.x) * amount / 220),
                           static_cast<lv_coord_t>(from.y + (end.y - start.y) * amount / 220)};
        lv_draw_line(draw, &tick, &from, &to);
    }
}

void draw_print_sign(lv_event_t *event)
{
    auto *draw = lv_event_get_draw_ctx(event);
    lv_area_t bounds;
    lv_obj_get_coords(lv_event_get_target(event), &bounds);
    const auto point = [&](int x, int y) {
        return lv_point_t{static_cast<lv_coord_t>(bounds.x1 + x), static_cast<lv_coord_t>(bounds.y1 + y)};
    };
    const bool warning = lv_event_get_user_data(event) != nullptr;
    if (warning) {
        lv_draw_rect_dsc_t fill;
        lv_draw_rect_dsc_init(&fill);
        fill.bg_color = lv_color_hex(yellow);
        const lv_point_t triangle[]{point(21, 0), point(0, 36), point(42, 36)};
        lv_draw_polygon(draw, &fill, triangle, 3);
        fill.bg_color = lv_color_black();
        for (const auto &mark : {lv_area_t{19, 12, 23, 24}, lv_area_t{19, 28, 23, 32}}) {
            const auto start = point(mark.x1, mark.y1);
            const auto end = point(mark.x2, mark.y2);
            const lv_area_t area{start.x, start.y, end.x, end.y};
            lv_draw_rect(draw, &fill, &area);
        }
    } else {
        lv_draw_line_dsc_t stroke;
        lv_draw_line_dsc_init(&stroke);
        stroke.color = lv_color_hex(grey);
        stroke.width = 7;
        stroke.round_start = stroke.round_end = 1;
        const auto top_left = point(6, 3), top_right = point(36, 3);
        const auto bottom_left = point(6, 33), bottom_right = point(36, 33);
        lv_draw_line(draw, &stroke, &top_left, &bottom_right);
        lv_draw_line(draw, &stroke, &top_right, &bottom_left);
    }
}

void print_sign(lv_obj_t *parent, bool warning)
{
    static bool warning_sign = true;
    auto *sign = lv_obj_create(parent);
    lv_obj_remove_style_all(sign);
    lv_obj_clear_flag(sign, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(sign, 43, print_sign_height);
    lv_obj_align(sign, LV_ALIGN_TOP_MID, 0, print_sign_top);
    lv_obj_add_event_cb(sign, draw_print_sign, LV_EVENT_DRAW_MAIN, warning ? &warning_sign : nullptr);
}

void draw_heater(lv_event_t *event)
{
    auto *draw = lv_event_get_draw_ctx(event);
    const auto *art = static_cast<const lv_img_dsc_t *const *>(lv_event_get_user_data(event));
    lv_area_t bounds;
    lv_obj_get_coords(lv_event_get_target(event), &bounds);
    const lv_coord_t split = bounds.y2 + 1 - lv_area_get_height(&bounds) * heater_percent / 100;
    lv_area_t image;
    image.x1 = bounds.x1 + (lv_area_get_width(&bounds) - art[0]->header.w) / 2;
    image.y1 = bounds.y1 + (lv_area_get_height(&bounds) - art[0]->header.h) / 2;
    image.x2 = image.x1 + art[0]->header.w - 1;
    image.y2 = image.y1 + art[0]->header.h - 1;

    const auto *original_clip = draw->clip_area;
    lv_draw_img_dsc_t descriptor;
    lv_draw_img_dsc_init(&descriptor);
    const lv_area_t bands[] = {{bounds.x1, bounds.y1, bounds.x2, static_cast<lv_coord_t>(split - 1)},
                               {bounds.x1, split, bounds.x2, bounds.y2}};
    for (unsigned band = 0; band < 2; ++band) {
        lv_area_t clip;
        if (bands[band].y1 > bands[band].y2 || !_lv_area_intersect(&clip, original_clip, &bands[band])) continue;
        draw->clip_area = &clip;
        lv_draw_img(draw, &descriptor, &image, art[band]);
    }
    draw->clip_area = original_clip;
}

lv_obj_t *label(lv_obj_t *parent, int top, int width, int height, const lv_font_t *font, uint32_t color)
{
    auto *object = lv_label_create(parent);
    lv_obj_set_size(object, width, height);
    lv_obj_set_style_text_font(object, font, 0);
    lv_obj_set_style_text_color(object, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(object, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(object, LV_LABEL_LONG_DOT);
    lv_obj_align(object, LV_ALIGN_TOP_MID, 0, top);
    return object;
}

void text(lv_obj_t *object, const char *value)
{
    if (std::strcmp(lv_label_get_text(object), value) != 0) lv_label_set_text(object, value);
}

using Number = std::optional<double>;

lv_obj_t *readout_icon(lv_obj_t *parent, lv_obj_t *value, const lv_img_dsc_t &art,
                       int left, int top, int width, const lv_font_t *font = &ui_font_InterSemiBold18)
{
    auto *icon = lv_img_create(parent);
    lv_img_set_src(icon, &art);
    lv_obj_set_style_img_recolor(icon, lv_color_white(), 0);
    lv_obj_set_style_img_recolor_opa(icon, LV_OPA_COVER, 0);
    lv_obj_align(icon, LV_ALIGN_TOP_LEFT, left, top);
    lv_obj_set_style_text_font(value, font, 0);
    lv_obj_set_size(value, width, lv_font_get_line_height(font));
    lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_align(value, LV_ALIGN_TOP_LEFT, left + art.header.w + 5,
                 top + (static_cast<int>(art.header.h) - lv_font_get_line_height(font)) / 2);
    return icon;
}

lv_obj_t *centered_readout(lv_obj_t *parent, lv_obj_t *value, const lv_img_dsc_t &art,
                          int top, int width, const lv_font_t *font = &ui_font_InterSemiBold18)
{
    auto *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(row, LV_SIZE_CONTENT, lv_font_get_line_height(font));
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 5, 0);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, top);
    lv_obj_set_parent(value, row);
    auto *icon = readout_icon(row, value, art, 0, 0, width, font);
    lv_obj_move_to_index(icon, 0);
    lv_obj_set_width(value, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(value, width, 0);
    lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_CENTER, 0);
    return icon;
}

lv_obj_t *runout_badge(lv_obj_t *parent)
{
    auto *icon = lv_img_create(parent);
    lv_img_set_src(icon, &printer_ui::runout_icon);
    lv_obj_set_style_img_recolor(icon, lv_color_hex(yellow), 0);
    lv_obj_set_style_img_recolor_opa(icon, LV_OPA_COVER, 0);
    lv_obj_align(icon, LV_ALIGN_TOP_MID, 0, 203);
    lv_obj_add_flag(icon, LV_OBJ_FLAG_HIDDEN);
    return icon;
}

void number(char *out, size_t capacity, Number value)
{
    if (!value || *value < -9999 || *value > 999999) std::snprintf(out, capacity, "--");
    else std::snprintf(out, capacity, "%.0f", *value);
}

void temperature(lv_obj_t *object, Number actual, Number target, bool heater_screen = false)
{
    char line[48], actual_text[12], target_text[12];
    number(actual_text, sizeof(actual_text), actual);
    number(target_text, sizeof(target_text), target);
    if (heater_screen) std::snprintf(line, sizeof(line), "#%06lX %s\xC2\xB0" "C# / %s\xC2\xB0" "C",
                                    static_cast<unsigned long>(yellow), actual_text, target_text);
    else if (target && *target > 0) std::snprintf(line, sizeof(line), "#%06lX %s# / %s\xC2\xB0" "C",
                                           static_cast<unsigned long>(yellow), actual_text, target_text);
    else std::snprintf(line, sizeof(line), "#%06lX %s\xC2\xB0" "C#", static_cast<unsigned long>(yellow), actual_text);
    lv_label_set_recolor(object, true);
    text(object, line);
}

void build(lv_obj_t *parent, View view, State state, const lv_img_dsc_t *art)
{
    lv_obj_clean(parent);
    gif = arc = title = primary = secondary = detail = footer = heater = eta = nullptr;
    chamber_glyph = nozzle_value = bed_value = runout = nullptr;
    if (view == View::completed_checkmark) {
        auto *checkmark = lv_obj_create(parent);
        lv_obj_remove_style_all(checkmark);
        lv_obj_clear_flag(checkmark, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(checkmark, 144, 144);
        lv_obj_center(checkmark);
        lv_obj_add_event_cb(checkmark, draw_checkmark, LV_EVENT_DRAW_MAIN, nullptr);
        lv_anim_t animation;
        lv_anim_init(&animation);
        lv_anim_set_var(&animation, checkmark);
        lv_anim_set_exec_cb(&animation, [](void *object, int32_t phase) {
            checkmark_phase = phase;
            lv_obj_invalidate(static_cast<lv_obj_t *>(object));
        });
        lv_anim_set_values(&animation, 0, printer_ui::checkmark_loop_ms);
        lv_anim_set_time(&animation, printer_ui::checkmark_loop_ms);
        lv_anim_set_repeat_count(&animation, LV_ANIM_REPEAT_INFINITE);
        lv_anim_start(&animation);
        return;
    }
    if (const auto *source = centered_art(view)) {
        gif = lv_gif_create(parent);
        lv_gif_set_src(gif, source);
        lv_obj_center(gif);
        return;
    }
    if (view == View::object_detection || view == View::operation) {
        if (art) {
            gif = lv_gif_create(parent);
            lv_gif_set_src(gif, art);
            const int offset = state != State::self_testing ? 5 : art == &gif_probing_green ? -7 : 1;
            lv_obj_align(gif, LV_ALIGN_CENTER, 0, offset);
        } else if (view == View::object_detection) {
            auto *magnifier = lv_obj_create(parent);
            lv_obj_remove_style_all(magnifier);
            lv_obj_clear_flag(magnifier, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_align(magnifier, LV_ALIGN_CENTER, 0, 1);
            lv_obj_add_event_cb(magnifier, draw_magnifier, LV_EVENT_DRAW_MAIN, nullptr);

            lv_anim_t pulse;
            lv_anim_init(&pulse);
            lv_anim_set_var(&pulse, magnifier);
            lv_anim_set_exec_cb(&pulse, [](void *object, int32_t size) {
                lv_obj_set_size(static_cast<lv_obj_t *>(object), size, size);
            });
            lv_anim_set_values(&pulse, 70, 104);
            lv_anim_set_time(&pulse, 550);
            lv_anim_set_playback_time(&pulse, 550);
            lv_anim_set_path_cb(&pulse, lv_anim_path_ease_in_out);
            lv_anim_set_repeat_count(&pulse, LV_ANIM_REPEAT_INFINITE);
            lv_anim_start(&pulse);
        }
        title = label(parent, 26, 144, 21, &ui_font_InterSemiBold18, green);
        secondary = label(parent, 47, 184, 17, LV_FONT_DEFAULT, grey);
        detail = label(parent, 187, 176, 17, LV_FONT_DEFAULT, grey);
        footer = label(parent, 204, 140, 17, LV_FONT_DEFAULT, grey);
        const bool bottom_readouts = art || view == View::object_detection;
        centered_readout(parent, detail, printer_ui::nozzle_icon, bottom_readouts ? 181 : 101, 118);
        centered_readout(parent, footer, printer_ui::bed_icon, bottom_readouts ? 204 : 129, 118);
        return;
    }
    if (view == View::nozzle_heat || view == View::bed_heat) {
        const bool nozzle = view == View::nozzle_heat;
        static const lv_img_dsc_t *nozzle_art[] = {&ui_img_nozzle_gray_png, &ui_img_nozzle_red_png};
        static const lv_img_dsc_t *bed_art[] = {&ui_img_bed_gray_png, &ui_img_bed_red_png};
        heater_percent = 0;
        heater = lv_obj_create(parent);
        lv_obj_remove_style_all(heater);
        lv_obj_clear_flag(heater, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_CLICK_FOCUSABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(heater, nozzle ? 122 : 120, nozzle ? 125 : 121);
        lv_obj_align(heater, LV_ALIGN_TOP_MID, 0, 67);
        lv_obj_add_event_cb(heater, draw_heater, LV_EVENT_DRAW_MAIN, nozzle ? nozzle_art : bed_art);
        if (state == State::self_testing || state == State::processing) {
            title = label(parent, 26, 144, 21, &ui_font_InterSemiBold18, green);
            secondary = label(parent, 47, 184, 17, LV_FONT_DEFAULT, grey);
        } else if (state == State::idle) {
            title = label(parent, 35, 148, 23, &ui_font_InterSemiBold18, green);
        } else {
            title = label(parent, 21, 138, 19, LV_FONT_DEFAULT, green);
        }
        detail = label(parent, 193, 152, 23, &ui_font_InterSemiBold18, grey);
        return;
    }
    const bool stop_status = view == View::stopping || (view == View::result && state == State::stopped);
    const bool fault = view == View::fault;
    const bool paused = view == View::paused;
    const bool status_ring = stop_status || fault;
    if (view == View::progress || view == View::details || paused || status_ring) {
        arc = lv_arc_create(parent);
        lv_obj_set_size(arc, 212, 212);
        lv_obj_center(arc);
        lv_arc_set_rotation(arc, 135);
        lv_arc_set_bg_angles(arc, 0, status_ring ? 360 : 270);
        lv_arc_set_range(arc, 0, 100);
        const auto track_color = fault ? red : stop_status ? 0x686868 : paused ? pause_track : 0x26362C;
        lv_obj_set_style_arc_color(arc, lv_color_hex(track_color), LV_PART_MAIN);
        if (status_ring) lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(arc, lv_color_hex(paused ? pause_orange : green), LV_PART_INDICATOR);
        lv_obj_set_style_arc_width(arc, 12, LV_PART_MAIN);
        lv_obj_set_style_arc_width(arc, 12, LV_PART_INDICATOR);
        lv_obj_remove_style(arc, nullptr, LV_PART_KNOB);
        lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    }
    if (view == View::result || view == View::last_print) {
        const bool stopped_result = view == View::result && state == State::stopped;
        title = label(parent, stopped_result ? print_title_top : 35, stopped_result ? 142 : 148, 23, &ui_font_InterSemiBold18,
                      stopped_result ? grey : green);
        secondary = label(parent, stopped_result ? print_filename_top : 72, stopped_result ? print_filename_width : 192,
                          17, LV_FONT_DEFAULT, grey);
        if (stopped_result) print_sign(parent, false);
        else primary = label(parent, 108, 174, 30, &ui_font_InterSemiBold24, yellow);
        detail = label(parent, stopped_result ? print_readout_top : 144, stopped_result ? 150 : 166,
                       20, LV_FONT_DEFAULT, green);
        footer = label(parent, stopped_result ? print_lower_top : 180, stopped_result ? 110 : 152,
                       18, LV_FONT_DEFAULT, grey);
        lv_label_set_long_mode(secondary, LV_LABEL_LONG_SCROLL_CIRCULAR);
        if (view == View::last_print) runout = runout_badge(parent);
        return;
    }
    if (paused || status_ring) {
        const auto color = fault ? red : paused ? pause_orange : grey;
        title = label(parent, print_title_top, 142, 23, &ui_font_InterSemiBold18, color);
        if (paused) {
            for (const int offset : {-10, 10}) {
                auto *bar = lv_obj_create(parent);
                lv_obj_remove_style_all(bar);
                lv_obj_clear_flag(bar, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_set_size(bar, 12, print_sign_height);
                lv_obj_set_style_radius(bar, 4, 0);
                lv_obj_set_style_bg_color(bar, lv_color_hex(color), 0);
                lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
                lv_obj_align(bar, LV_ALIGN_TOP_MID, offset, print_sign_top);
            }
        } else {
            print_sign(parent, fault);
        }
        if (paused || view == View::stopping) {
            constexpr int bed_readout_top = print_readout_top + 23;
            nozzle_value = label(parent, print_readout_top, 118, 23, &ui_font_InterSemiBold18, grey);
            bed_value = label(parent, bed_readout_top, 118, 23, &ui_font_InterSemiBold18, grey);
            centered_readout(parent, nozzle_value, printer_ui::nozzle_icon, print_readout_top, 118);
            centered_readout(parent, bed_value, printer_ui::bed_icon, bed_readout_top, 118);
        } else {
            primary = label(parent, print_filename_top, 158, 23, &ui_font_InterSemiBold18, yellow);
            secondary = label(parent, print_readout_top, 174, 23, &ui_font_InterSemiBold18, yellow);
            lv_label_set_long_mode(primary, LV_LABEL_LONG_SCROLL_CIRCULAR);
            lv_label_set_long_mode(secondary, LV_LABEL_LONG_SCROLL_CIRCULAR);
        }
        footer = label(parent, fault ? print_lower_top : print_filename_top, print_filename_width,
                   fault ? 22 : 17, LV_FONT_DEFAULT, grey);
        lv_label_set_long_mode(footer, LV_LABEL_LONG_SCROLL_CIRCULAR);
        if (paused) runout = runout_badge(parent);
        return;
    }
    const bool progress = view == View::progress;
    const bool standby_temperatures = view == View::temperatures;
    const bool temperatures = view == View::temperatures || view == View::details;
    const bool name_above_readouts = progress || temperatures;
    title = label(parent, standby_temperatures ? 35 : name_above_readouts ? print_title_top : 53,
                  142, 23, &ui_font_InterSemiBold18, green);
    primary = label(parent, print_indicator_top, temperatures ? 184 : 154, progress ? 57 : 30,
                    progress ? &ui_font_InterSemiBold48
                    : temperatures ? &ui_font_InterSemiBold18 : &ui_font_InterSemiBold24, yellow);
    secondary = label(parent, progress ? 141 : 120, 166, 22, LV_FONT_DEFAULT, grey);
    detail = label(parent, progress ? 164 : 145, 164, 23, LV_FONT_DEFAULT, green);
    footer = label(parent, standby_temperatures ? 72 : name_above_readouts ? print_filename_top : 170,
                   standby_temperatures ? 192 : print_filename_width, name_above_readouts ? 17 : 22, LV_FONT_DEFAULT, grey);
    if (view == View::details) eta = label(parent, 178, 132, 18, LV_FONT_DEFAULT, grey);
    if (temperatures) {
        if (standby_temperatures) {
            centered_readout(parent, primary, printer_ui::nozzle_icon, 106, 118);
            centered_readout(parent, secondary, printer_ui::bed_icon, 142, 118);
            chamber_glyph = centered_readout(parent, detail, printer_ui::chamber_icon, 178, 118);
        } else {
            centered_readout(parent, primary, printer_ui::nozzle_icon, 91, 118);
            centered_readout(parent, secondary, printer_ui::bed_icon, 119, 118);
            chamber_glyph = centered_readout(parent, detail, printer_ui::chamber_icon, 147, 118);
        }
        lv_obj_set_style_text_color(primary, lv_color_hex(grey), 0);
        lv_obj_set_style_text_color(detail, lv_color_hex(grey), 0);
    } else if (progress) {
        centered_readout(parent, secondary, printer_ui::hourglass_icon, print_readout_top, 100, LV_FONT_DEFAULT);
        centered_readout(parent, detail, printer_ui::stopwatch_icon, print_lower_top, 90, LV_FONT_DEFAULT);
    }
    if (progress || temperatures) {
        lv_label_set_long_mode(footer, LV_LABEL_LONG_SCROLL_CIRCULAR);
    }
    if (progress) runout = runout_badge(parent);
}
}

void printer_screen::reset()
{
    shown_state = State::offline;
    shown_view = View::none;
    shown_operation_art = nullptr;
    gif = nullptr;
}

void printer_screen::update(lv_obj_t *parent, State state, const creality_client::Status &printer,
                            uint8_t page_secs, uint16_t result_min, uint64_t now_ms, bool next_page)
{
    if (state != printer.logical_state) return;
    const auto &data = printer.telemetry;
    state = last_print.update(state, data.filename, data.start_time, data.elapsed, result_min, now_ms, data.progress);
    const bool state_changed = state != shown_state;
    if (state_changed) page_rotation.reset(now_ms);
    const bool active_targets = data.nozzle_target.value_or(0) > 0 || data.bed_target.value_or(0) > 0;
    const bool can_advance = state == State::printing || (state == State::idle && !active_targets);
    const auto slot = page_rotation.slot(now_ms, 1000u * std::max<unsigned>(page_secs, 1), next_page && can_advance);
    View view = View::operation;
    switch (state) {
    case State::idle:
        if (active_targets || slot % 3 == 2) view = View::temperatures;
        else view = slot % 3 == 0 ? View::logo : View::last_print;
        break;
    case State::printing: view = slot % 2 == 0 ? View::progress : View::details; break;
    case State::paused: view = View::paused; break;
    case State::completed:
        if (next_page && !state_changed && shown_view == View::result) last_print.replay_completion(now_ms);
        switch (last_print.completion_stage(now_ms)) {
        case printer_ui::CompletionStage::checkmark: view = View::completed_checkmark; break;
        case printer_ui::CompletionStage::summary: view = View::result; break;
        }
        break;
    case State::stopped: view = View::result; break;
    case State::error: view = View::fault; break;
    case State::self_testing:
        if (operation_name(printer.sub) == "step 1") view = View::object_detection;
        break;
    case State::processing:
        if (operation_name(printer.sub) == "Stopping") view = View::stopping;
        break;
    default: break;
    }
    const auto operation = operation_name(printer.sub);
    const bool preparing = state == State::processing
                           && (operation == "Preparing" || operation == "Nozzle heating" || operation == "Bed heating");
    const bool resuming = state == State::processing && operation == "Resuming";
    const auto selected = resuming ? printer_ui::Heater::none
                                   : printer_ui::display_heater(state, data.pending_heater, operation);
    if (selected == printer_ui::Heater::nozzle) view = View::nozzle_heat;
    if (selected == printer_ui::Heater::bed) view = View::bed_heat;
    const auto *art = view == View::operation || view == View::object_detection ? operation_art(state, printer.sub) : nullptr;
    if (view != shown_view || state_changed || art != shown_operation_art) build(parent, view, state, art);
    shown_view = view;
    shown_state = state;
    shown_operation_art = art;
    if (centered_art(view)) return;
    if (runout && lv_obj_has_flag(runout, LV_OBJ_FLAG_HIDDEN) == data.filament_out) {
        if (data.filament_out) lv_obj_clear_flag(runout, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(runout, LV_OBJ_FLAG_HIDDEN);
    }
    if (view == View::progress || view == View::details || view == View::paused) {
        lv_arc_set_value(arc, static_cast<int>(std::clamp(data.progress.value_or(0.0), 0.0, 100.0)));
    }

    char line[64], first[14], second[14];
    switch (view) {
    case View::progress:
        text(title, "Printing");
        if (data.progress) std::snprintf(line, sizeof(line), "%.0f%%", std::clamp(*data.progress, 0.0, 100.0));
        else std::snprintf(line, sizeof(line), "--%%");
        text(primary, line);
        printer_ui::format_duration(first, sizeof(first), data.remaining && *data.remaining > 0 ? data.remaining : std::nullopt);
        printer_ui::format_duration(second, sizeof(second), data.elapsed);
        text(secondary, first);
        text(detail, second);
        text(footer, *data.filename ? data.filename : data.model);
        break;
    case View::temperatures:
    case View::details:
        text(title, view == View::temperatures ? "Temperatures" : "Printing");
        temperature(primary, data.nozzle, data.nozzle_target);
        temperature(secondary, data.bed, data.bed_target);
        if (data.chamber) {
            lv_obj_clear_flag(chamber_glyph, LV_OBJ_FLAG_HIDDEN);
            temperature(detail, data.chamber, data.chamber_target);
        } else if (view == View::details) {
            lv_obj_add_flag(chamber_glyph, LV_OBJ_FLAG_HIDDEN);
            number(first, sizeof(first), data.layer);
            number(second, sizeof(second), data.total_layer);
            std::snprintf(line, sizeof(line), "Layer %s / %s", first, second);
            text(detail, line);
        } else {
            lv_obj_add_flag(chamber_glyph, LV_OBJ_FLAG_HIDDEN);
            text(detail, "");
        }
        if (view == View::details) {
            text(footer, *data.filename ? data.filename : data.model);
            printer_ui::format_eta(line, sizeof(line), std::time(nullptr), data.remaining);
            text(eta, line);
        } else {
            text(footer, last_print.outcome == State::completed && *last_print.name ? last_print.name
                                                                                   : (*printer.sub ? printer.sub : data.filename));
        }
        break;
    case View::paused:
    case View::stopping: {
        const bool paused = view == View::paused;
        text(title, paused ? (operation_name(printer.sub) == "Pausing" ? "Pausing" : "Paused") : "Stopping");
        temperature(nozzle_value, data.nozzle, data.nozzle_target);
        temperature(bed_value, data.bed, data.bed_target);
        text(footer, *data.filename ? data.filename : data.model);
        break;
    }
    case View::object_detection:
    case View::operation:
        text(title, state == State::self_testing ? "Self-test" : "Processing");
        if (const char *name = state == State::self_testing ? self_test_name(printer.sub) : nullptr) {
            text(secondary, name);
        } else if (preparing || resuming) {
            text(secondary, preparing ? "Preparing" : "Resuming");
        } else {
            text(secondary, printer.sub);
        }
        temperature(detail, data.nozzle, data.nozzle_target);
        temperature(footer, data.bed, data.bed_target);
        break;
    case View::nozzle_heat:
    case View::bed_heat: {
        const bool nozzle = view == View::nozzle_heat;
        const auto actual = nozzle ? data.nozzle : data.bed;
        const auto target = nozzle ? data.nozzle_target : data.bed_target;
        const int fill = printer_ui::heater_fill(actual, target);
        if (heater_percent != fill) {
            heater_percent = fill;
            lv_obj_invalidate(heater);
        }
        if (state == State::self_testing) {
            text(title, "Self-test");
            text(secondary, self_test_name(printer.sub));
            temperature(detail, actual, target, true);
            break;
        }
        if (state == State::processing) {
            text(title, "Processing");
            text(secondary, preparing ? "Preparing" : printer.sub);
            temperature(detail, actual, target, true);
            break;
        }
        if (const char *separator = std::strchr(printer.sub, ';')) {
            std::snprintf(line, sizeof(line), "%.*s", static_cast<int>(separator - printer.sub), printer.sub);
            text(title, line);
        } else text(title, *printer.sub ? printer.sub : nozzle ? "Nozzle heating" : "Bed heating");
        temperature(detail, actual, target, true);
        break;
    }
    case View::result:
    case View::last_print: {
        const bool stopped_result = view == View::result && state == State::stopped;
        text(title, view == View::last_print ? "Last print" : stopped_result ? "Print stopped" : "Print result");
        if (last_print.outcome == State::offline) {
            if (!stopped_result) text(primary, "");
            text(secondary, "No print recorded");
            text(detail, "");
        } else {
            if (!stopped_result) text(primary, last_print.outcome == State::completed ? "Completed" : "Stopped");
            text(secondary, last_print.name);
            printer_ui::format_duration(first, sizeof(first), last_print.duration);
            std::snprintf(line, sizeof(line), "Elapsed %s", first);
            text(detail, stopped_result ? first : line);
        }
        if (last_print.progress) {
            std::snprintf(line, sizeof(line), stopped_result ? "%.0f%%" : "Stopped at %.0f%%", *last_print.progress);
        } else line[0] = '\0';
        text(footer, line);
        break;
    }
    case View::fault:
        text(title, "Printer error");
        number(first, sizeof(first), data.error_code);
        number(second, sizeof(second), data.error_key);
        std::snprintf(line, sizeof(line), "Code %s", first);
        text(primary, line);
        std::snprintf(line, sizeof(line), "Key %s", second);
        text(secondary, line);
        text(footer, data.model);
        break;
    default: break;
    }
}
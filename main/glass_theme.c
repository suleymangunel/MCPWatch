#include "glass_theme.h"

#include <ctype.h>
#include <string.h>

extern const uint8_t adv_start[] asm("_binary_TeXGyreAdventor_Bold_otf_start");
extern const uint8_t adv_end[] asm("_binary_TeXGyreAdventor_Bold_otf_end");

// The watch's one typeface: TeX Gyre Adventor Bold (free clone of ITC Avant Garde
// Gothic, the Studio Ghibli logo font; Turkish letters included). LV_SYMBOL_* icons
// are not in it: they come from the built-in Montserrat of about the same size.
static const lv_font_t *symbol_font(int size)
{
    return size >= 40 ? &lv_font_montserrat_48 : size >= 26 ? &lv_font_montserrat_26
         : size >= 24 ? &lv_font_montserrat_24 : size >= 22 ? &lv_font_montserrat_22
         : size >= 20 ? &lv_font_montserrat_20 : size >= 18 ? &lv_font_montserrat_18
         : &lv_font_montserrat_16;
}

const lv_font_t *glass_font(int size)
{
    static struct { int size; lv_font_t *f; } cache[14];
    for (int i = 0; i < 14; i++) if (cache[i].f && cache[i].size == size) return cache[i].f;
    for (int i = 0; i < 14; i++) {
        if (cache[i].f) continue;
        lv_font_t *f = lv_tiny_ttf_create_data(adv_start, adv_end - adv_start, size);
        if (!f) return symbol_font(size);
        f->fallback = symbol_font(size);
        cache[i].size = size;
        cache[i].f = f;
        return f;
    }
    return symbol_font(size);
}

void glass_background(lv_obj_t *scr)
{
    // pre-rendered and dithered (glass_bg565.c): the 16-bit panel shows no banding
    extern const lv_image_dsc_t glass_bg;
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(scr, lv_color_hex(GL_BG), 0);
    lv_obj_t *bg = lv_image_create(scr);
    lv_image_set_src(bg, &glass_bg);
    lv_obj_set_pos(bg, 0, 0);
    lv_obj_remove_flag(bg, LV_OBJ_FLAG_CLICKABLE);
}

lv_obj_t *glass_shadow_label(lv_obj_t *label)
{
    lv_obj_t *p = lv_obj_get_parent(label);
    lv_obj_t *sh = lv_label_create(p);
    lv_label_set_text(sh, lv_label_get_text(label));
    lv_obj_set_style_text_font(sh, lv_obj_get_style_text_font(label, 0), 0);
    lv_obj_set_style_text_letter_space(sh, lv_obj_get_style_text_letter_space(label, 0), 0);
    lv_obj_set_style_text_color(sh, lv_color_hex(GL_SHADOW), 0);
    lv_obj_set_style_text_opa(sh, LV_OPA_COVER, 0);
    lv_obj_align_to(sh, label, LV_ALIGN_TOP_LEFT, 3, 4);
    lv_obj_remove_flag(sh, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_to_index(sh, lv_obj_get_index(label));  // just under the label
    return sh;
}

void glass_icon(lv_obj_t *box)
{
    // app_icon(): child 0 = circle (glyph label or image inside), last child = caption
    lv_obj_t *circle = lv_obj_get_child(box, 0);
    // faintly glowing glass: a light-blue tint, brighter at the top (light falling on
    // the glass) and nearly clear at the bottom, so the background picture (bottom
    // layer, fixed while the desktop slides) still shows through
    lv_obj_set_style_bg_color(circle, lv_color_hex(GL_TEXT), 0);
    lv_obj_set_style_bg_grad_color(circle, lv_color_hex(GL_MARK), 0);
    lv_obj_set_style_bg_grad_dir(circle, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_opa(circle, 64, 0);   // ~25 % at the top
    lv_obj_set_style_bg_grad_opa(circle, 18, 0);   // ~7 % at the bottom
    lv_obj_set_style_bg_opa(circle, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(circle, 2, 0);
    lv_obj_set_style_border_color(circle, lv_color_hex(0x5e9fcc), 0);
    lv_obj_set_style_shadow_width(circle, 0, 0);  // no glow: a blurred shadow per icon made slides tear
    // light reflection on the top-left of the glass: a soft wide arc with a
    // brighter thin one on top, just inside the rim (under the glyph)
    lv_obj_update_layout(circle);
    int d = lv_obj_get_width(circle);
    static const struct { int inset, width; lv_opa_t opa; } glare[2] = {{9, 8, 20}, {12, 2, 70}};  // faint, set in from the rim (domed)
    for (int k = 0; k < 2; k++) {
        lv_obj_t *a = lv_arc_create(circle);
        lv_obj_add_flag(a, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(a, d - 2 * glare[k].inset, d - 2 * glare[k].inset);
        lv_obj_center(a);
        lv_arc_set_bg_angles(a, k ? 205 : 198, k ? 248 : 255);  // 180 = left, 270 = top; thin one shorter
        lv_obj_set_style_arc_width(a, glare[k].width, LV_PART_MAIN);
        lv_obj_set_style_arc_color(a, lv_color_white(), LV_PART_MAIN);
        lv_obj_set_style_arc_opa(a, glare[k].opa, LV_PART_MAIN);
        lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
        lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(a, LV_OPA_TRANSP, LV_PART_KNOB);
        lv_obj_set_style_pad_all(a, 0, LV_PART_KNOB);
        lv_obj_set_style_pad_all(a, 0, 0);
        lv_obj_move_to_index(a, 0);
    }
    // the glyph (label or image) in glass blue, with a darker-green shadow under it
    uint32_t n = lv_obj_get_child_count(circle);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *c = lv_obj_get_child(circle, i);
        lv_obj_t *sh = NULL;
        if (lv_obj_check_type(c, &lv_label_class)) {
            if (!lv_label_get_text(c)[0]) continue;  // empty label of an image icon
            lv_obj_set_style_text_color(c, lv_color_hex(GL_TEXT), 0);
            sh = lv_label_create(circle);
            lv_label_set_text(sh, lv_label_get_text(c));
            lv_obj_set_style_text_font(sh, lv_obj_get_style_text_font(c, 0), 0);
            lv_obj_set_style_text_color(sh, lv_color_hex(GL_SHADOW), 0);
        } else if (lv_obj_check_type(c, &lv_image_class)) {
            lv_obj_set_style_image_recolor(c, lv_color_hex(GL_TEXT), 0);
            lv_obj_set_style_image_recolor_opa(c, LV_OPA_COVER, 0);
            sh = lv_image_create(circle);
            lv_image_set_src(sh, lv_image_get_src(c));
            lv_obj_set_style_image_recolor(sh, lv_color_hex(GL_SHADOW), 0);
            lv_obj_set_style_image_recolor_opa(sh, LV_OPA_COVER, 0);
        }
        if (sh) {
            lv_obj_remove_flag(sh, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_align(sh, LV_ALIGN_CENTER, 3, 4);
            lv_obj_move_to_index(sh, lv_obj_get_index(c));  // under the glyph
        }
    }
    lv_obj_t *cap = lv_obj_get_child(box, -1);
    char up[24];
    strncpy(up, lv_label_get_text(cap), sizeof(up) - 1);
    up[sizeof(up) - 1] = 0;
    for (char *c = up; *c; c++) *c = (char)toupper((unsigned char)*c);
    lv_label_set_text(cap, up);
    lv_obj_set_style_text_font(cap, glass_font(18), 0);
    lv_obj_set_style_text_letter_space(cap, 1, 0);
    lv_obj_set_style_text_color(cap, lv_color_hex(GL_TEXT), 0);
    lv_obj_align(cap, LV_ALIGN_BOTTOM_MID, 0, -8);  // a little closer to the circle
    lv_obj_update_layout(box);
    glass_shadow_label(cap);
}

/* ---------- LVGL theme layer: lists, keyboard, text areas, dropdowns, rollers ---------- */

#define C_PANEL 0x0f1a24
#define C_KEY   0x12202c
#define C_KEY2  0x173048   // control keys (shift, OK, backspace)

static lv_style_t st_panel, st_listbtn, st_listbtn_pr, st_listtxt, st_kb, st_key, st_key_ctrl, st_key_pr,
    st_ta, st_cursor, st_sel, st_roller, st_roller_sel, st_dim_text;

static void init_styles(void)
{
    lv_style_init(&st_panel);
    lv_style_set_bg_color(&st_panel, lv_color_hex(C_PANEL));
    lv_style_set_bg_opa(&st_panel, 225);
    lv_style_set_border_width(&st_panel, 1);
    lv_style_set_border_color(&st_panel, lv_color_hex(GL_MARK));
    lv_style_set_border_opa(&st_panel, 170);
    lv_style_set_radius(&st_panel, 16);
    lv_style_set_text_color(&st_panel, lv_color_hex(GL_TEXT));

    lv_style_init(&st_listbtn);
    lv_style_set_bg_opa(&st_listbtn, LV_OPA_TRANSP);
    lv_style_set_text_color(&st_listbtn, lv_color_hex(GL_TEXT));
    lv_style_set_border_side(&st_listbtn, LV_BORDER_SIDE_BOTTOM);
    lv_style_set_border_width(&st_listbtn, 1);
    lv_style_set_border_color(&st_listbtn, lv_color_hex(GL_MARK));
    lv_style_set_border_opa(&st_listbtn, 90);
    lv_style_init(&st_listbtn_pr);
    lv_style_set_bg_opa(&st_listbtn_pr, 120);
    lv_style_set_bg_color(&st_listbtn_pr, lv_color_hex(GL_MARK));

    lv_style_init(&st_listtxt);
    lv_style_set_bg_opa(&st_listtxt, LV_OPA_TRANSP);
    lv_style_set_text_color(&st_listtxt, lv_color_hex(0x6f9ab8));

    lv_style_init(&st_kb);
    lv_style_set_bg_color(&st_kb, lv_color_hex(0x0a121a));
    lv_style_set_bg_opa(&st_kb, LV_OPA_COVER);
    lv_style_set_border_width(&st_kb, 0);
    // keys inside the rounded bottom corners (radius ~100 px): side and bottom insets
    lv_style_set_pad_left(&st_kb, 30);
    lv_style_set_pad_right(&st_kb, 30);
    lv_style_set_pad_bottom(&st_kb, 46);
    lv_style_set_pad_top(&st_kb, 8);
    lv_style_init(&st_key);
    lv_style_set_bg_color(&st_key, lv_color_hex(C_KEY));
    lv_style_set_bg_opa(&st_key, LV_OPA_COVER);
    lv_style_set_border_width(&st_key, 1);
    lv_style_set_border_color(&st_key, lv_color_hex(GL_MARK));
    lv_style_set_border_opa(&st_key, 150);
    lv_style_set_radius(&st_key, 8);
    lv_style_set_text_color(&st_key, lv_color_hex(GL_TEXT));
    lv_style_set_shadow_width(&st_key, 0);
    lv_style_init(&st_key_ctrl);
    lv_style_set_bg_color(&st_key_ctrl, lv_color_hex(C_KEY2));
    lv_style_init(&st_key_pr);
    lv_style_set_bg_color(&st_key_pr, lv_color_hex(GL_MARK));
    lv_style_set_text_color(&st_key_pr, lv_color_hex(0xe0f4ff));

    lv_style_init(&st_ta);
    lv_style_set_bg_color(&st_ta, lv_color_hex(C_PANEL));
    lv_style_set_bg_opa(&st_ta, LV_OPA_COVER);
    lv_style_set_border_width(&st_ta, 2);
    lv_style_set_border_color(&st_ta, lv_color_hex(GL_MARK));
    lv_style_set_text_color(&st_ta, lv_color_hex(GL_TEXT));
    lv_style_set_radius(&st_ta, 12);
    lv_style_init(&st_cursor);
    lv_style_set_border_color(&st_cursor, lv_color_hex(GL_TEXT));
    lv_style_set_bg_color(&st_cursor, lv_color_hex(GL_TEXT));

    lv_style_init(&st_sel);  // selected row in dropdown lists
    lv_style_set_bg_color(&st_sel, lv_color_hex(GL_MARK));
    lv_style_set_bg_opa(&st_sel, LV_OPA_COVER);
    lv_style_set_text_color(&st_sel, lv_color_hex(0xe0f4ff));

    lv_style_init(&st_roller);
    lv_style_set_bg_color(&st_roller, lv_color_hex(C_PANEL));
    lv_style_set_bg_opa(&st_roller, 225);
    lv_style_set_border_width(&st_roller, 1);
    lv_style_set_border_color(&st_roller, lv_color_hex(GL_MARK));
    lv_style_set_text_color(&st_roller, lv_color_hex(0x6f9ab8));
    lv_style_init(&st_roller_sel);
    lv_style_set_bg_color(&st_roller_sel, lv_color_hex(GL_MARK));
    lv_style_set_bg_opa(&st_roller_sel, 150);
    lv_style_set_text_color(&st_roller_sel, lv_color_hex(GL_TEXT));

    lv_style_init(&st_dim_text);
    lv_style_set_text_color(&st_dim_text, lv_color_hex(0x6f9ab8));
}

static void apply(lv_theme_t *th, lv_obj_t *obj)
{
    (void)th;
    if (lv_obj_check_type(obj, &lv_list_class)) {
        lv_obj_add_style(obj, &st_panel, 0);
    } else if (lv_obj_check_type(obj, &lv_list_button_class)) {
        lv_obj_add_style(obj, &st_listbtn, 0);
        lv_obj_add_style(obj, &st_listbtn_pr, LV_STATE_PRESSED);
    } else if (lv_obj_check_type(obj, &lv_list_text_class)) {
        lv_obj_add_style(obj, &st_listtxt, 0);
    } else if (lv_obj_check_type(obj, &lv_keyboard_class)) {
        lv_obj_add_style(obj, &st_kb, 0);
        lv_obj_add_style(obj, &st_key, LV_PART_ITEMS);
        lv_obj_add_style(obj, &st_key_ctrl, LV_PART_ITEMS | LV_STATE_CHECKED);
        lv_obj_add_style(obj, &st_key_pr, LV_PART_ITEMS | LV_STATE_PRESSED);
    } else if (lv_obj_check_type(obj, &lv_textarea_class)) {
        lv_obj_add_style(obj, &st_ta, 0);
        lv_obj_add_style(obj, &st_cursor, LV_PART_CURSOR | LV_STATE_FOCUSED);
        lv_obj_add_style(obj, &st_dim_text, LV_PART_TEXTAREA_PLACEHOLDER);
    } else if (lv_obj_check_type(obj, &lv_dropdown_class)) {
        lv_obj_add_style(obj, &st_ta, 0);
    } else if (lv_obj_check_type(obj, &lv_dropdownlist_class)) {
        lv_obj_add_style(obj, &st_panel, 0);
        lv_obj_add_style(obj, &st_sel, LV_PART_SELECTED | LV_STATE_CHECKED);
        lv_obj_add_style(obj, &st_sel, LV_PART_SELECTED | LV_STATE_PRESSED);
    } else if (lv_obj_check_type(obj, &lv_roller_class)) {
        lv_obj_add_style(obj, &st_roller, 0);
        lv_obj_add_style(obj, &st_roller_sel, LV_PART_SELECTED);
    }
}

void glass_theme_install(lv_display_t *disp)
{
    static lv_theme_t *th;
    if (th) return;
    init_styles();
    th = lv_theme_create();
    lv_theme_set_parent(th, lv_display_get_theme(disp));  // default dark theme first, then ours
    lv_theme_set_apply_cb(th, apply);
    lv_display_set_theme(disp, th);
}

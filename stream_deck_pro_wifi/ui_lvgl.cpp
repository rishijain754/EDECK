#include "ui_lvgl.h"
#include "pins.h"
#include "icons.h"

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <lvgl.h>

namespace {

constexpr uint8_t MODE_LIST_COUNT = 3;
constexpr uint32_t PIXEL_SHIFT_MS = 30000;

uint16_t active_overlay_ms = 1500;
uint16_t active_dim_sec    = 45;
uint16_t active_off_sec    = 180;
bool active_pixel_shift    = true;
bool oled_is_dimmed        = false;
bool oled_is_off           = false;
uint32_t last_activity_ms  = 0;
uint32_t last_shift_ms     = 0;
uint8_t shift_phase        = 0;

struct ModeItem {
    const char* name;
    const lv_img_dsc_t* icon;
};

const ModeItem MODE_ITEMS[MODE_LIST_COUNT] = {
    { "Default", &icon_speaker },
    { "OBS",     &icon_obs },
    { "Custom",  &icon_app },
};

Adafruit_SSD1306 oled1(OLED_WIDTH, OLED_HEIGHT, &Wire, -1);
Adafruit_SSD1306 oled2(OLED_WIDTH, OLED_HEIGHT, &Wire1, -1);

lv_disp_draw_buf_t draw_buf1;
lv_disp_draw_buf_t draw_buf2;
lv_color_t buf1[OLED_WIDTH * OLED_HEIGHT];
lv_color_t buf2[OLED_WIDTH * OLED_HEIGHT];

lv_disp_drv_t disp_drv1;
lv_disp_drv_t disp_drv2;
lv_disp_t* disp1 = nullptr;
lv_disp_t* disp2 = nullptr;

bool mode_select_active = false;

struct ScreenWidgets {
    lv_obj_t* scr          = nullptr;

    // Idle slot view
    lv_obj_t* idle_cont    = nullptr;
    lv_obj_t* idle_mode    = nullptr;
    lv_obj_t* idle_badge   = nullptr;
    lv_obj_t* slot_icon    = nullptr;
    lv_obj_t* idle_bar     = nullptr;
    lv_obj_t* idle_mini_bar = nullptr;
    lv_obj_t* slot_lbl     = nullptr;

    // Transient volume overlay
    lv_obj_t* vol_cont     = nullptr;
    lv_obj_t* vol_title    = nullptr;
    lv_obj_t* vol_bar      = nullptr;
    lv_obj_t* vol_pct      = nullptr;
    int32_t vol_bar_base_y = 26;
    bool vol_overlay_active     = false;
    uint32_t vol_overlay_until  = 0;

    // ModeSelect view
    lv_obj_t* mode_cont    = nullptr;
    lv_obj_t* mode_sel_icon = nullptr;
    lv_obj_t* mode_sel_name = nullptr;
    lv_obj_t* mode_rows[MODE_LIST_COUNT] = {nullptr, nullptr, nullptr};

    // Status overlay
    lv_obj_t* status_cont  = nullptr;
    lv_obj_t* status_title = nullptr;
    lv_obj_t* status_sub   = nullptr;

    // Cached render state to avoid redundant LVGL invalidations & I2C flushes
    bool fb_dirty          = false;
    bool last_invert       = false;
    bool has_last_style    = false;
    OledTheme last_theme   = OledTheme::Minimal;
    OledLayout last_layout = OledLayout::IconLabel;
    bool last_has_bmp      = false;

    // Custom 32x32 1-bit icon buffer
    uint8_t custom_bmp[128] = {0};
    lv_img_dsc_t custom_dsc = {
        .header = {
            .cf = LV_IMG_CF_ALPHA_1BIT,
            .always_zero = 0,
            .reserved = 0,
            .w = 32,
            .h = 32,
        },
        .data_size = 128,
        .data = nullptr,
    };
};

ScreenWidgets scr1;
ScreenWidgets scr2;

struct FlushTarget {
    Adafruit_SSD1306* oled;
    ScreenWidgets* widgets;
};

FlushTarget flush_target1{&oled1, &scr1};
FlushTarget flush_target2{&oled2, &scr2};

inline void set_label_if_changed(lv_obj_t* lbl, const char* text) {
    if (!lbl || !text) return;
    const char* cur = lv_label_get_text(lbl);
    if (!cur || strcmp(cur, text) != 0) {
        lv_label_set_text(lbl, text);
    }
}

void oled_flush_cb(lv_disp_drv_t* drv, const lv_area_t* area, lv_color_t* color_p) {
    auto* target = static_cast<FlushTarget*>(drv->user_data);
    if (!target || !target->oled) {
        lv_disp_flush_ready(drv);
        return;
    }

    // Write directly into SSD1306 1-bit page buffer and track if any byte actually changed
    uint8_t* fb = target->oled->getBuffer();
    if (fb) {
        for (int16_t y = area->y1; y <= area->y2; y++) {
            const uint16_t row_offset = static_cast<uint16_t>(y >> 3) * OLED_WIDTH;
            const uint8_t bit_mask = static_cast<uint8_t>(1U << (y & 7));
            for (int16_t x = area->x1; x <= area->x2; x++) {
                uint8_t& cell = fb[row_offset + x];
                uint8_t next = (color_p->full != 0)
                    ? static_cast<uint8_t>(cell | bit_mask)
                    : static_cast<uint8_t>(cell & static_cast<uint8_t>(~bit_mask));
                if (next != cell) {
                    cell = next;
                    if (target->widgets) target->widgets->fb_dirty = true;
                }
                color_p++;
            }
        }
    }

    if (lv_disp_flush_is_last(drv) && target->widgets && target->widgets->fb_dirty) {
        target->widgets->fb_dirty = false;
        target->oled->display();
    }
    lv_disp_flush_ready(drv);
}

void init_display_driver(
    TwoWire& wire, uint8_t sda, uint8_t scl,
    Adafruit_SSD1306& oled, FlushTarget& target,
    lv_disp_draw_buf_t& draw_buf, lv_color_t* buf,
    lv_disp_drv_t& drv, lv_disp_t*& out_disp
) {
    wire.begin(sda, scl, 400000);
    wire.beginTransmission(OLED_I2C_ADDR);
    uint8_t i2c_err = wire.endTransmission();
    if (i2c_err != 0) {
        wire.setClock(OLED_I2C_FREQ);
        wire.beginTransmission(OLED_I2C_ADDR);
        i2c_err = wire.endTransmission();
    }
    if (i2c_err == 0) {
        Serial.printf("[UI] OLED ACK at 0x%02X (SDA=%u, SCL=%u)\n", OLED_I2C_ADDR, sda, scl);
    } else {
        Serial.printf("[UI] WARNING: No OLED ACK at 0x%02X (SDA=%u, SCL=%u, err=%u)\n", OLED_I2C_ADDR, sda, scl, i2c_err);
    }
    if (!oled.begin(SSD1306_SWITCHCAPVCC, OLED_I2C_ADDR, false, false)) {
        Serial.println("[UI] SSD1306 allocation/init failed");
    }
    oled.clearDisplay();
    oled.display();

    lv_disp_draw_buf_init(&draw_buf, buf, nullptr, OLED_WIDTH * OLED_HEIGHT);

    lv_disp_drv_init(&drv);
    drv.hor_res = OLED_WIDTH;
    drv.ver_res = OLED_HEIGHT;
    drv.flush_cb = oled_flush_cb;
    drv.draw_buf = &draw_buf;
    drv.user_data = &target;
    out_disp = lv_disp_drv_register(&drv);

    lv_theme_t* th = lv_theme_mono_init(out_disp, true, &lv_font_montserrat_12);
    lv_disp_set_theme(out_disp, th);
}

void build_screen_widgets(lv_disp_t* disp, ScreenWidgets& w, bool is_primary) {
    w.custom_dsc.data = w.custom_bmp;

    lv_disp_set_default(disp);
    w.scr = lv_scr_act();
    lv_obj_set_style_bg_color(w.scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(w.scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(w.scr, LV_OBJ_FLAG_SCROLLABLE);

    // 1. Idle Slot View
    w.idle_cont = lv_obj_create(w.scr);
    lv_obj_remove_style_all(w.idle_cont);
    lv_obj_set_size(w.idle_cont, OLED_WIDTH, OLED_HEIGHT);
    lv_obj_clear_flag(w.idle_cont, LV_OBJ_FLAG_SCROLLABLE);

    w.idle_mode = lv_label_create(w.idle_cont);
    lv_label_set_text(w.idle_mode, "DEF");
    lv_obj_set_style_text_font(w.idle_mode, &lv_font_unscii_8, 0);
    lv_obj_set_style_text_color(w.idle_mode, lv_color_white(), 0);
    lv_obj_set_pos(w.idle_mode, 2, 2);

    w.idle_badge = lv_label_create(w.idle_cont);
    lv_label_set_text(w.idle_badge, is_primary ? "S1" : "BT:--");
    lv_obj_set_style_text_font(w.idle_badge, &lv_font_unscii_8, 0);
    lv_obj_set_style_text_color(w.idle_badge, lv_color_white(), 0);
    lv_obj_align(w.idle_badge, LV_ALIGN_TOP_RIGHT, -2, 2);

    w.slot_icon = lv_img_create(w.idle_cont);
    lv_img_set_src(w.slot_icon, &icon_app);
    lv_img_set_zoom(w.slot_icon, 512);
    lv_obj_align(w.slot_icon, LV_ALIGN_TOP_MID, 0, 14);
    lv_obj_set_style_img_recolor(w.slot_icon, lv_color_white(), 0);
    lv_obj_set_style_img_recolor_opa(w.slot_icon, LV_OPA_COVER, 0);

    w.idle_bar = lv_bar_create(w.idle_cont);
    lv_obj_set_size(w.idle_bar, 108, 12);
    lv_bar_set_range(w.idle_bar, 0, 100);
    lv_bar_set_value(w.idle_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(w.idle_bar, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(w.idle_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(w.idle_bar, 1, LV_PART_MAIN);
    lv_obj_set_style_border_color(w.idle_bar, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_radius(w.idle_bar, 2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(w.idle_bar, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(w.idle_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(w.idle_bar, 1, LV_PART_INDICATOR);
    lv_obj_add_flag(w.idle_bar, LV_OBJ_FLAG_HIDDEN);

    w.slot_lbl = lv_label_create(w.idle_cont);
    lv_label_set_text(w.slot_lbl, is_primary ? "Slot 1" : "Slot 2");
    lv_obj_set_style_text_font(w.slot_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(w.slot_lbl, lv_color_white(), 0);
    lv_label_set_long_mode(w.slot_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(w.slot_lbl, 120);
    lv_obj_set_style_text_align(w.slot_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(w.slot_lbl, LV_ALIGN_BOTTOM_MID, 0, -4);

    // Subtle 2px live volume bar at the bottom of the idle IconLabel view
    w.idle_mini_bar = lv_bar_create(w.idle_cont);
    lv_obj_set_size(w.idle_mini_bar, 120, 2);
    lv_obj_align(w.idle_mini_bar, LV_ALIGN_BOTTOM_MID, 0, -1);
    lv_bar_set_range(w.idle_mini_bar, 0, 100);
    lv_bar_set_value(w.idle_mini_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(w.idle_mini_bar, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(w.idle_mini_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(w.idle_mini_bar, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(w.idle_mini_bar, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_color(w.idle_mini_bar, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(w.idle_mini_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(w.idle_mini_bar, 0, LV_PART_INDICATOR);

    // 2. Transient Volume Overlay (hidden by default)
    w.vol_cont = lv_obj_create(w.scr);
    lv_obj_remove_style_all(w.vol_cont);
    lv_obj_set_size(w.vol_cont, OLED_WIDTH, OLED_HEIGHT);
    lv_obj_set_style_bg_color(w.vol_cont, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(w.vol_cont, LV_OPA_COVER, 0);
    lv_obj_clear_flag(w.vol_cont, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(w.vol_cont, LV_OBJ_FLAG_HIDDEN);

    w.vol_title = lv_label_create(w.vol_cont);
    lv_label_set_text(w.vol_title, "Master");
    lv_obj_set_style_text_font(w.vol_title, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(w.vol_title, lv_color_white(), 0);
    lv_label_set_long_mode(w.vol_title, LV_LABEL_LONG_DOT);
    lv_obj_set_width(w.vol_title, 120);
    lv_obj_set_style_text_align(w.vol_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(w.vol_title, LV_ALIGN_TOP_MID, 0, 4);

    w.vol_bar = lv_bar_create(w.vol_cont);
    lv_obj_set_size(w.vol_bar, 108, 12);
    lv_obj_set_pos(w.vol_bar, 10, w.vol_bar_base_y);
    lv_bar_set_range(w.vol_bar, 0, 100);
    lv_bar_set_value(w.vol_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(w.vol_bar, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(w.vol_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(w.vol_bar, 1, LV_PART_MAIN);
    lv_obj_set_style_border_color(w.vol_bar, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_radius(w.vol_bar, 2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(w.vol_bar, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(w.vol_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(w.vol_bar, 1, LV_PART_INDICATOR);

    w.vol_pct = lv_label_create(w.vol_cont);
    lv_label_set_text(w.vol_pct, "--");
    lv_obj_set_style_text_font(w.vol_pct, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(w.vol_pct, lv_color_white(), 0);
    lv_obj_align(w.vol_pct, LV_ALIGN_BOTTOM_MID, 0, -4);

    // 3. Mode Select View (hidden by default)
    w.mode_cont = lv_obj_create(w.scr);
    lv_obj_remove_style_all(w.mode_cont);
    lv_obj_set_size(w.mode_cont, OLED_WIDTH, OLED_HEIGHT);
    lv_obj_set_style_bg_color(w.mode_cont, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(w.mode_cont, LV_OPA_COVER, 0);
    lv_obj_clear_flag(w.mode_cont, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(w.mode_cont, LV_OBJ_FLAG_HIDDEN);

    if (is_primary) {
        lv_obj_t* hdr = lv_label_create(w.mode_cont);
        lv_label_set_text(hdr, "MODE");
        lv_obj_set_style_text_font(hdr, &lv_font_unscii_8, 0);
        lv_obj_set_style_text_color(hdr, lv_color_white(), 0);
        lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 2);

        w.mode_sel_icon = lv_img_create(w.mode_cont);
        lv_img_set_src(w.mode_sel_icon, &icon_speaker);
        lv_img_set_zoom(w.mode_sel_icon, 512);
        lv_obj_align(w.mode_sel_icon, LV_ALIGN_TOP_MID, 0, 18);
        lv_obj_set_style_img_recolor(w.mode_sel_icon, lv_color_white(), 0);
        lv_obj_set_style_img_recolor_opa(w.mode_sel_icon, LV_OPA_COVER, 0);

        w.mode_sel_name = lv_label_create(w.mode_cont);
        lv_label_set_text(w.mode_sel_name, "Default");
        lv_obj_set_style_text_font(w.mode_sel_name, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(w.mode_sel_name, lv_color_white(), 0);
        lv_obj_align(w.mode_sel_name, LV_ALIGN_BOTTOM_MID, 0, -3);
    } else {
        for (uint8_t i = 0; i < MODE_LIST_COUNT; i++) {
            lv_obj_t* row = lv_label_create(w.mode_cont);
            lv_label_set_text(row, MODE_ITEMS[i].name);
            lv_obj_set_style_text_font(row, &lv_font_montserrat_12, 0);
            lv_obj_set_width(row, 120);
            lv_obj_set_style_pad_hor(row, 4, 0);
            lv_obj_set_style_pad_ver(row, 1, 0);
            lv_obj_set_pos(row, 4, 5 + i * 19);
            w.mode_rows[i] = row;
        }
    }

    // 4. Status overlay container (hidden by default)
    w.status_cont = lv_obj_create(w.scr);
    lv_obj_remove_style_all(w.status_cont);
    lv_obj_set_size(w.status_cont, OLED_WIDTH, OLED_HEIGHT);
    lv_obj_set_style_bg_color(w.status_cont, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(w.status_cont, LV_OPA_COVER, 0);
    lv_obj_add_flag(w.status_cont, LV_OBJ_FLAG_HIDDEN);

    w.status_title = lv_label_create(w.status_cont);
    lv_obj_set_style_text_font(w.status_title, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(w.status_title, lv_color_white(), 0);
    lv_obj_align(w.status_title, LV_ALIGN_CENTER, 0, -10);

    w.status_sub = lv_label_create(w.status_cont);
    lv_obj_set_style_text_font(w.status_sub, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(w.status_sub, lv_color_white(), 0);
    lv_obj_align(w.status_sub, LV_ALIGN_CENTER, 0, 10);
}

void anim_y_cb(void* var, int32_t v) {
    lv_obj_set_y(static_cast<lv_obj_t*>(var), v);
}

const char* mode_short_tag(DeckMode mode) {
    switch (mode) {
        case DeckMode::Mixer:   return "DEF";
        case DeckMode::Spotify: return "SPT";
        case DeckMode::Obs:     return "OBS";
        case DeckMode::System:  return "SYS";
        case DeckMode::Custom:  return "CUS";
        default:                return "DEF";
    }
}

const lv_img_dsc_t* default_slot_icon(DeckMode mode, uint8_t slot_idx) {
    switch (mode) {
        case DeckMode::Obs:     return &icon_obs;
        case DeckMode::Spotify: return &icon_spotify;
        case DeckMode::System:  return &icon_brightness;
        case DeckMode::Mixer:   return (slot_idx == 0) ? &icon_spotify : &icon_chrome;
        case DeckMode::Custom:
        default:                return &icon_app;
    }
}

const char* default_slot_label(DeckMode mode, uint8_t slot_idx) {
    if (mode == DeckMode::Obs) {
        return (slot_idx == 0) ? "Record" : "Stream";
    }
    if (mode == DeckMode::Custom) {
        return (slot_idx == 0) ? "Macro 1" : "Macro 2";
    }
    return (slot_idx == 0) ? "Slot 1" : "Slot 2";
}

void apply_vol_widgets(ScreenWidgets& w, const ChannelState& ch) {
    set_label_if_changed(w.vol_title, ch.label);
    if (!ch.synced) {
        if (lv_bar_get_value(w.vol_bar) != 0) lv_bar_set_value(w.vol_bar, 0, LV_ANIM_OFF);
        set_label_if_changed(w.vol_pct, "--");
    } else if (ch.muted) {
        if (lv_bar_get_value(w.vol_bar) != 0) lv_bar_set_value(w.vol_bar, 0, LV_ANIM_OFF);
        set_label_if_changed(w.vol_pct, "MUTED");
    } else {
        if (lv_bar_get_value(w.vol_bar) != ch.value) lv_bar_set_value(w.vol_bar, ch.value, LV_ANIM_OFF);
        char pct_buf[8];
        snprintf(pct_buf, sizeof(pct_buf), "%u%%", ch.value);
        set_label_if_changed(w.vol_pct, pct_buf);
    }
}

void oled_set_power(bool on, uint8_t contrast) {
    auto apply_cmd = [&](Adafruit_SSD1306& oled) {
        oled.ssd1306_command(on ? SSD1306_DISPLAYON : SSD1306_DISPLAYOFF);
        if (on) {
            oled.ssd1306_command(SSD1306_SETCONTRAST);
            oled.ssd1306_command(contrast);
        }
    };
    apply_cmd(oled1);
    apply_cmd(oled2);
}

void apply_theme_and_layout(ScreenWidgets& w, Adafruit_SSD1306& oled, OledTheme theme, OledLayout layout, bool invert, const ChannelState& ch, bool has_bmp) {
    if (!w.has_last_style || w.last_invert != invert) {
        oled.invertDisplay(invert);
        w.last_invert = invert;
    }

    const lv_font_t* lbl_font = &lv_font_montserrat_12;
    uint8_t border_w = 0;
    uint16_t icon_zoom = has_bmp ? 256 : 512;
    if (theme == OledTheme::Bold) {
        lbl_font = &lv_font_montserrat_14;
        border_w = 1;
    } else if (theme == OledTheme::Retro) {
        lbl_font = &lv_font_unscii_8;
        border_w = 1;
    } else if (theme == OledTheme::Compact) {
        lbl_font = &lv_font_montserrat_10;
        icon_zoom = has_bmp ? 192 : 256;
    }

    bool style_changed = !w.has_last_style || w.last_theme != theme || w.last_layout != layout || w.last_has_bmp != has_bmp;
    if (style_changed) {
        lv_obj_set_style_border_width(w.idle_cont, border_w, 0);
        lv_obj_set_style_border_color(w.idle_cont, lv_color_white(), 0);
        lv_obj_set_style_text_font(w.slot_lbl, lbl_font, 0);
        w.has_last_style = true;
        w.last_theme = theme;
        w.last_layout = layout;
        w.last_has_bmp = has_bmp;
    }

    // Layout mode: BigValue / HSlider / VBar show channel value/bar; IconLabel / Grid2 / List show slot icon + label + 2px bottom volume bar
    if (layout == OledLayout::BigValue || layout == OledLayout::HSlider || layout == OledLayout::VBar) {
        lv_obj_add_flag(w.slot_icon, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(w.idle_mini_bar, LV_OBJ_FLAG_HIDDEN);
        char val_str[16];
        if (!ch.synced) {
            snprintf(val_str, sizeof(val_str), "--");
        } else if (ch.muted) {
            snprintf(val_str, sizeof(val_str), "MUTED");
        } else {
            snprintf(val_str, sizeof(val_str), "%u%%", ch.value);
        }
        set_label_if_changed(w.slot_lbl, val_str);
        int32_t bar_val = (ch.synced && !ch.muted) ? ch.value : 0;
        if (layout == OledLayout::BigValue) {
            lv_obj_add_flag(w.idle_bar, LV_OBJ_FLAG_HIDDEN);
            if (style_changed) {
                lv_obj_set_width(w.slot_lbl, 120);
                lv_obj_set_style_text_font(w.slot_lbl, &lv_font_montserrat_16, 0);
                lv_obj_align(w.slot_lbl, LV_ALIGN_CENTER, 0, 2);
            }
        } else if (layout == OledLayout::HSlider) {
            lv_obj_clear_flag(w.idle_bar, LV_OBJ_FLAG_HIDDEN);
            if (style_changed) {
                lv_obj_set_size(w.idle_bar, 108, 12);
                lv_obj_align(w.idle_bar, LV_ALIGN_CENTER, 0, -4);
                lv_obj_set_width(w.slot_lbl, 120);
                lv_obj_set_style_text_font(w.slot_lbl, lbl_font, 0);
                lv_obj_align(w.slot_lbl, LV_ALIGN_BOTTOM_MID, 0, -4);
            }
            if (lv_bar_get_value(w.idle_bar) != bar_val) lv_bar_set_value(w.idle_bar, bar_val, LV_ANIM_OFF);
        } else {
            lv_obj_clear_flag(w.idle_bar, LV_OBJ_FLAG_HIDDEN);
            if (style_changed) {
                lv_obj_set_size(w.idle_bar, 16, 36);
                lv_obj_align(w.idle_bar, LV_ALIGN_CENTER, -26, 4);
                lv_obj_set_width(w.slot_lbl, 68);
                lv_obj_set_style_text_font(w.slot_lbl, &lv_font_montserrat_14, 0);
                lv_obj_align(w.slot_lbl, LV_ALIGN_CENTER, 22, 4);
            }
            if (lv_bar_get_value(w.idle_bar) != bar_val) lv_bar_set_value(w.idle_bar, bar_val, LV_ANIM_OFF);
        }
    } else {
        lv_obj_clear_flag(w.slot_icon, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(w.idle_bar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(w.idle_mini_bar, LV_OBJ_FLAG_HIDDEN);
        int32_t mini_val = (ch.synced && !ch.muted) ? ch.value : 0;
        if (lv_bar_get_value(w.idle_mini_bar) != mini_val) {
            lv_bar_set_value(w.idle_mini_bar, mini_val, LV_ANIM_OFF);
        }
        if (style_changed) {
            lv_obj_set_width(w.slot_lbl, 120);
            lv_img_set_zoom(w.slot_icon, icon_zoom);
            lv_obj_align(w.slot_icon, LV_ALIGN_TOP_MID, 0, has_bmp ? 5 : 13);
            lv_obj_align(w.slot_lbl, LV_ALIGN_BOTTOM_MID, 0, -4);
        }
    }
}

void update_idle_screen(ScreenWidgets& w, Adafruit_SSD1306& oled, const DeckState& state, uint8_t slot_idx) {
    const SlotConfig& sc = state.slots[static_cast<size_t>(state.mode)][slot_idx];

    set_label_if_changed(w.idle_mode, mode_short_tag(state.mode));
    if (slot_idx == 0) {
        set_label_if_changed(w.idle_badge, "S1");
    } else {
        const char* conn = state.ble_connected ? "BLE" : (state.usb_connected ? "USB" : "--");
        set_label_if_changed(w.idle_badge, conn);
    }

    if (sc.has_bitmap) {
        if (memcmp(w.custom_bmp, sc.bitmap, 128) != 0 || lv_img_get_src(w.slot_icon) != &w.custom_dsc) {
            memcpy(w.custom_bmp, sc.bitmap, 128);
            lv_img_set_src(w.slot_icon, &w.custom_dsc);
            lv_obj_invalidate(w.slot_icon);
        }
    } else {
        const lv_img_dsc_t* def_icon = default_slot_icon(state.mode, slot_idx);
        if (lv_img_get_src(w.slot_icon) != def_icon) {
            lv_img_set_src(w.slot_icon, def_icon);
        }
    }

    OledLayout layout = (slot_idx == 0) ? state.disp_cfg.layout1 : state.disp_cfg.layout2;
    if (layout != OledLayout::BigValue && layout != OledLayout::HSlider && layout != OledLayout::VBar) {
        const char* lbl = (sc.label[0] != '\0') ? sc.label : default_slot_label(state.mode, slot_idx);
        set_label_if_changed(w.slot_lbl, lbl);
    }

    bool invert = (slot_idx == 0) ? state.disp_cfg.invert1 : state.disp_cfg.invert2;
    const ChannelState& ch = (slot_idx == 0) ? state.enc1 : state.enc2;
    apply_theme_and_layout(w, oled, state.disp_cfg.theme, layout, invert, ch, sc.has_bitmap);
}

void show_active_layer(ScreenWidgets& w) {
    lv_obj_add_flag(w.status_cont, LV_OBJ_FLAG_HIDDEN);
    if (mode_select_active) {
        lv_obj_add_flag(w.idle_cont, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(w.vol_cont, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(w.mode_cont, LV_OBJ_FLAG_HIDDEN);
    } else if (w.vol_overlay_active) {
        lv_obj_add_flag(w.idle_cont, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(w.mode_cont, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(w.vol_cont, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(w.vol_cont, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(w.mode_cont, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(w.idle_cont, LV_OBJ_FLAG_HIDDEN);
    }
}

} // namespace

void ui_init() {
    lv_init();

    init_display_driver(Wire, PIN_OLED1_SDA, PIN_OLED1_SCL, oled1, flush_target1, draw_buf1, buf1, disp_drv1, disp1);
    init_display_driver(Wire1, PIN_OLED2_SDA, PIN_OLED2_SCL, oled2, flush_target2, draw_buf2, buf2, disp_drv2, disp2);

    build_screen_widgets(disp1, scr1, true);
    build_screen_widgets(disp2, scr2, false);
    last_activity_ms = millis();
    last_shift_ms = last_activity_ms;
}

void ui_wake() {
    last_activity_ms = millis();
    if (oled_is_off || oled_is_dimmed) {
        oled_is_off = false;
        oled_is_dimmed = false;
        oled_set_power(true, 0xCF);
    }
}

void ui_loop() {
    uint32_t now = millis();

    if (!mode_select_active) {
        if (scr1.vol_overlay_active && static_cast<int32_t>(now - scr1.vol_overlay_until) >= 0) {
            scr1.vol_overlay_active = false;
            show_active_layer(scr1);
        }
        if (scr2.vol_overlay_active && static_cast<int32_t>(now - scr2.vol_overlay_until) >= 0) {
            scr2.vol_overlay_active = false;
            show_active_layer(scr2);
        }
    }

    uint32_t idle_ms = now - last_activity_ms;
    if (active_off_sec > 0 && !oled_is_off && idle_ms >= static_cast<uint32_t>(active_off_sec) * 1000UL) {
        oled_is_off = true;
        oled_set_power(false, 0x00);
    } else if (active_dim_sec > 0 && !oled_is_off && !oled_is_dimmed && idle_ms >= static_cast<uint32_t>(active_dim_sec) * 1000UL) {
        oled_is_dimmed = true;
        oled_set_power(true, 0x10);
    }

    if (active_pixel_shift && !oled_is_off && (now - last_shift_ms) >= PIXEL_SHIFT_MS) {
        last_shift_ms = now;
        shift_phase = (shift_phase + 1) & 3;
        int16_t dx = (shift_phase == 1 || shift_phase == 2) ? 1 : 0;
        int16_t dy = (shift_phase == 2 || shift_phase == 3) ? 1 : 0;
        lv_obj_set_pos(scr1.idle_cont, dx, dy);
        lv_obj_set_pos(scr2.idle_cont, dx, dy);
    }

    lv_timer_handler();
}

void ui_update_state(const DeckState& state) {
    active_overlay_ms = state.disp_cfg.overlay_ms;
    active_dim_sec = state.disp_cfg.dim_sec;
    active_off_sec = state.disp_cfg.off_sec;
    active_pixel_shift = state.disp_cfg.pixel_shift;

    update_idle_screen(scr1, oled1, state, 0);
    update_idle_screen(scr2, oled2, state, 1);
    apply_vol_widgets(scr1, state.enc1);
    apply_vol_widgets(scr2, state.enc2);
    show_active_layer(scr1);
    show_active_layer(scr2);
}

void ui_show_volume_overlay(uint8_t channel, const DeckState& state) {
    if (mode_select_active) return;
    ScreenWidgets& w = (channel == 2) ? scr2 : scr1;
    const ChannelState& ch = (channel == 2) ? state.enc2 : state.enc1;

    apply_vol_widgets(w, ch);
    w.vol_overlay_active = true;
    w.vol_overlay_until = millis() + active_overlay_ms;
    show_active_layer(w);
}

void ui_show_mode_select(bool active, uint8_t highlighted_idx) {
    mode_select_active = active;
    if (active) {
        scr1.vol_overlay_active = false;
        scr2.vol_overlay_active = false;

        uint8_t idx = highlighted_idx % MODE_LIST_COUNT;
        lv_img_set_src(scr1.mode_sel_icon, MODE_ITEMS[idx].icon);
        lv_label_set_text(scr1.mode_sel_name, MODE_ITEMS[idx].name);

        for (uint8_t i = 0; i < MODE_LIST_COUNT; i++) {
            lv_obj_t* row = scr2.mode_rows[i];
            if (!row) continue;
            if (i == idx) {
                char buf[24];
                snprintf(buf, sizeof(buf), "> %s", MODE_ITEMS[i].name);
                lv_label_set_text(row, buf);
                lv_obj_set_style_bg_color(row, lv_color_white(), 0);
                lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
                lv_obj_set_style_text_color(row, lv_color_black(), 0);
            } else {
                char buf[24];
                snprintf(buf, sizeof(buf), "  %s", MODE_ITEMS[i].name);
                lv_label_set_text(row, buf);
                lv_obj_set_style_bg_color(row, lv_color_black(), 0);
                lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
                lv_obj_set_style_text_color(row, lv_color_white(), 0);
            }
        }
    }
    show_active_layer(scr1);
    show_active_layer(scr2);
}

void ui_trigger_bounce(uint8_t channel, bool at_max) {
    ScreenWidgets& w = (channel == 2) ? scr2 : scr1;
    if (!w.vol_bar) return;

    int32_t offset = at_max ? -3 : 3;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, w.vol_bar);
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_set_values(&a, w.vol_bar_base_y, w.vol_bar_base_y + offset);
    lv_anim_set_time(&a, 90);
    lv_anim_set_playback_time(&a, 90);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

void ui_show_status(const char* title, const char* subtitle) {
    auto apply = [&](ScreenWidgets& w) {
        lv_obj_add_flag(w.idle_cont, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(w.vol_cont, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(w.mode_cont, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(w.status_cont, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(w.status_title, title ? title : "");
        lv_label_set_text(w.status_sub, subtitle ? subtitle : "");
    };
    apply(scr1);
    apply(scr2);
    if (disp1) lv_refr_now(disp1);
    if (disp2) lv_refr_now(disp2);
}

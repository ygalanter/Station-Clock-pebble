#include <pebble.h>
#include <stdlib.h>
#include <string.h>

#define GLYPH_SPACING 1   // px between adjacent glyphs
#define TAP_DEBOUNCE_SECONDS 2
#define MAX_TRACKING_TIMEOUT_SECONDS 300

typedef enum {
    VIEW_MAIN = 0,
    VIEW_TRACKING = 1
} ViewMode;

// ----- Glyph sets (bitmaps loaded once) -----

typedef struct {
    char ch;
    GBitmap *bmp;
} GlyphEntry;

#define G_BIG_COUNT   11
#define G_MED_COUNT   40  // MR(14) + MG(11) + MW(15)
#define G_SMALL_COUNT 14

// BIG white — time
static GlyphEntry s_glyph_big[G_BIG_COUNT];
// MED with multiple colors — day(red), date(green), tracking(white)
static GlyphEntry s_glyph_red[14];
static GlyphEntry s_glyph_green[11];
static GlyphEntry s_glyph_white_med[15];
// SMALL yellow — temperature
static GlyphEntry s_glyph_yellow[G_SMALL_COUNT];

typedef enum {
    GS_TIME,         // BIG white
    GS_DAY,          // MED red letters
    GS_DATE,         // MED green digits + /
    GS_TRACKING,     // MED white digits + . : M I
    GS_TEMP          // SMALL yellow digits + - * F
} GlyphSet;

static GBitmap* glyph_lookup(GlyphSet gs, char ch) {
    GlyphEntry *t = NULL; int n = 0;
    switch (gs) {
        case GS_TIME:     t = s_glyph_big;       n = G_BIG_COUNT; break;
        case GS_DAY:      t = s_glyph_red;       n = 14; break;
        case GS_DATE:     t = s_glyph_green;     n = 11; break;
        case GS_TRACKING: t = s_glyph_white_med; n = 15; break;
        case GS_TEMP:     t = s_glyph_yellow;    n = G_SMALL_COUNT; break;
    }
    for (int i = 0; i < n; i++) if (t[i].ch == ch) return t[i].bmp;
    return NULL;
}

typedef enum { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT } Align;

static void draw_text_glyphs(GContext *ctx, GRect frame, GlyphSet gs, const char *s, Align align) {
    // Sum glyph widths and find the tallest glyph in one pass.
    int glyphs_w = 0, n = 0, max_h = 0;
    for (const char *p = s; *p; p++) {
        GBitmap *b = glyph_lookup(gs, *p);
        if (!b) continue;
        GRect gb = gbitmap_get_bounds(b);
        glyphs_w += gb.size.w;
        if (gb.size.h > max_h) max_h = gb.size.h;
        n++;
    }
    if (n == 0) return;

    // Use the normal spacing, but compress it (down to 0) if the string would
    // otherwise overflow its cell -- e.g. a two-digit month AND day ("12/28").
    int spacing = GLYPH_SPACING;
    if (n > 1) {
        int max_spacing = (frame.size.w - glyphs_w) / (n - 1);
        if (max_spacing < spacing) spacing = max_spacing < 0 ? 0 : max_spacing;
    }

    int total = glyphs_w + (n - 1) * spacing;
    int x;
    if (align == ALIGN_CENTER) x = frame.origin.x + (frame.size.w - total) / 2;
    else if (align == ALIGN_RIGHT) x = frame.origin.x + frame.size.w - total;
    else x = frame.origin.x;

    int y_base = frame.origin.y + (frame.size.h - max_h) / 2;

    graphics_context_set_compositing_mode(ctx, GCompOpSet);
    for (const char *p = s; *p; p++) {
        GBitmap *b = glyph_lookup(gs, *p);
        if (!b) continue;
        GRect gb = gbitmap_get_bounds(b);
        // bottom-align each glyph with max_h baseline
        int y = y_base + (max_h - gb.size.h);
        graphics_draw_bitmap_in_rect(ctx, b, GRect(x, y, gb.size.w, gb.size.h));
        x += gb.size.w + spacing;
    }
}

// ----- State -----

static Window *s_window;
static Layer *s_bg_layer;

// Layout geometry, derived from the root layer bounds in window_load. The
// rectangular grid scales between emery (200x228) and the 144x168 platforms;
// round has its own layout, designed for gabbro (260x260).
static int s_half_w;  // half the screen width (left/right cell)
static GRect s_time_band;  // full-width band behind the time
#if defined(PBL_ROUND)
// Round: the narrow caps hold one centered tile each (weather on top, weekday at
// the bottom); temperature and date share the wide row under the time.
static int s_split_y;      // top of the temperature | date row
static int s_bottom_y;     // top of the weekday cap
static int s_track_y[5];   // boundaries of the four tracking rows
#else
static int s_row_h;   // one of three vertical bands
#endif

static char s_time_buf[8];
static char s_day_buf[8];
static char s_date_buf[16];
static char s_temp_buf[16];
#if defined(PBL_HEALTH)
static char s_steps_buf[12];
static char s_dist_buf[16];
static char s_am_buf[12];
static char s_cals_buf[12];
#endif

static int s_temperature = -999;
static int s_weather_code = -1;
static int s_is_day = 1;

static ViewMode s_view = VIEW_MAIN;
#if defined(PBL_HEALTH)
static uint16_t s_tracking_display_timeout = 0;
static AppTimer *s_tracking_view_timer = NULL;
static time_t s_last_tap_time = 0;
#endif
static bool s_use_fahrenheit = true;
static bool s_use_miles = true;
static bool s_show_battery = false;
static uint8_t s_battery_level = 0;

// Text-rendering layers
static Layer *s_time_layer;
static Layer *s_temp_layer;
static Layer *s_day_layer;
static Layer *s_date_layer;
#if defined(PBL_HEALTH)
static Layer *s_steps_layer;
static Layer *s_dist_layer;
static Layer *s_am_layer;
static Layer *s_cals_layer;
#endif

// Battery indicator
static Layer *s_battery_layer;

// Weather icon
static BitmapLayer *s_weather_icon_layer;
static GBitmap *s_weather_bitmap;

// Tracking icons (health platforms only)
#if defined(PBL_HEALTH)
static Layer *s_tracking_layer;
static BitmapLayer *s_steps_icon, *s_dist_icon, *s_am_icon, *s_cals_icon;
static GBitmap *s_steps_bitmap, *s_dist_bitmap, *s_am_bitmap, *s_cals_bitmap;
#endif

// ----- Background bands -----

static void fill_dithered_time_band(GContext *ctx) {
    GRect r = s_time_band;
    graphics_context_set_fill_color(ctx, GColorBlack);
    graphics_fill_rect(ctx, r, 0, GCornerNone);

#if defined(PBL_COLOR)
    // Pebble's neutral palette has no color between black and dark gray.
    // Use sparse dark-gray pixels over black to approximate an in-between tone.
    graphics_context_set_fill_color(ctx, GColorDarkGray);
    for (int y = r.origin.y; y < r.origin.y + r.size.h; y += 2) {
        for (int x = 0; x < r.size.w; x += 2) {
            graphics_fill_rect(ctx, GRect(x, y, 1, 1), 0, GCornerNone);
        }
    }
#endif
}

static void bg_update_proc(Layer *layer, GContext *ctx) {
    fill_dithered_time_band(ctx);
#if defined(PBL_ROUND)
    GRect b = layer_get_bounds(layer);
    graphics_context_set_fill_color(ctx, GColorDarkGray);
    graphics_fill_rect(ctx, GRect(0, 0, b.size.w, s_time_band.origin.y), 0, GCornerNone);
    graphics_context_set_fill_color(ctx, GColorArmyGreen);
    graphics_fill_rect(ctx, GRect(0, s_split_y, s_half_w, s_bottom_y - s_split_y), 0, GCornerNone);
    graphics_context_set_fill_color(ctx, GColorDarkGreen);
    graphics_fill_rect(ctx, GRect(s_half_w, s_split_y, b.size.w - s_half_w, s_bottom_y - s_split_y), 0, GCornerNone);
    graphics_context_set_fill_color(ctx, GColorBulgarianRose);
    graphics_fill_rect(ctx, GRect(0, s_bottom_y, b.size.w, b.size.h - s_bottom_y), 0, GCornerNone);
#elif defined(PBL_COLOR)
    graphics_context_set_fill_color(ctx, GColorDarkGray);
    graphics_fill_rect(ctx, GRect(0, s_row_h, s_half_w, s_row_h), 0, GCornerNone);
    graphics_context_set_fill_color(ctx, GColorArmyGreen);
    graphics_fill_rect(ctx, GRect(s_half_w, s_row_h, s_half_w, s_row_h), 0, GCornerNone);
    graphics_context_set_fill_color(ctx, GColorBulgarianRose);
    graphics_fill_rect(ctx, GRect(0, s_row_h * 2, s_half_w, s_row_h), 0, GCornerNone);
    graphics_context_set_fill_color(ctx, GColorDarkGreen);
    graphics_fill_rect(ctx, GRect(s_half_w, s_row_h * 2, s_half_w, s_row_h), 0, GCornerNone);
#else
    // B&W: solid black tiles separated by clean white lines.
    GRect b = layer_get_bounds(layer);
    graphics_context_set_fill_color(ctx, GColorBlack);
    graphics_fill_rect(ctx, GRect(0, s_row_h, b.size.w, b.size.h - s_row_h), 0, GCornerNone);
    graphics_context_set_stroke_color(ctx, GColorWhite);
    graphics_draw_line(ctx, GPoint(0, s_row_h),     GPoint(b.size.w, s_row_h));
    graphics_draw_line(ctx, GPoint(0, s_row_h * 2), GPoint(b.size.w, s_row_h * 2));
    graphics_draw_line(ctx, GPoint(s_half_w, s_row_h), GPoint(s_half_w, b.size.h));
#endif
}

#if defined(PBL_HEALTH)
static void tracking_update_proc(Layer *layer, GContext *ctx) {
    GRect b = layer_get_bounds(layer);
#if defined(PBL_ROUND)
    graphics_context_set_fill_color(ctx, GColorDarkGray);
    for (int i = 0; i < 4; i += 2) {
        graphics_fill_rect(ctx, GRect(0, s_track_y[i], b.size.w, s_track_y[i + 1] - s_track_y[i]),
                           0, GCornerNone);
    }
#else
    int rh = b.size.h / 4;
#if defined(PBL_COLOR)
    graphics_context_set_fill_color(ctx, GColorDarkGray);
    graphics_fill_rect(ctx, GRect(0, 0,       b.size.w, rh), 0, GCornerNone);
    graphics_fill_rect(ctx, GRect(0, rh * 2,  b.size.w, rh), 0, GCornerNone);
#else
    // B&W: solid black rows separated by clean white lines.
    graphics_context_set_fill_color(ctx, GColorBlack);
    graphics_fill_rect(ctx, GRect(0, 0, b.size.w, b.size.h), 0, GCornerNone);
    graphics_context_set_stroke_color(ctx, GColorWhite);
    for (int i = 1; i < 4; i++) {
        graphics_draw_line(ctx, GPoint(0, i * rh), GPoint(b.size.w, i * rh));
    }
#endif
#endif  // PBL_ROUND
}
#endif

// ----- Text layer update_procs -----

static void time_update(Layer *l, GContext *ctx)  { draw_text_glyphs(ctx, layer_get_bounds(l), GS_TIME, s_time_buf,  ALIGN_CENTER); }
static void temp_update(Layer *l, GContext *ctx)  { draw_text_glyphs(ctx, layer_get_bounds(l), GS_TEMP, s_temp_buf,  ALIGN_CENTER); }
static void day_update(Layer *l, GContext *ctx)   { draw_text_glyphs(ctx, layer_get_bounds(l), GS_DAY,  s_day_buf,   ALIGN_CENTER); }
static void date_update(Layer *l, GContext *ctx)  { draw_text_glyphs(ctx, layer_get_bounds(l), GS_DATE, s_date_buf,  ALIGN_CENTER); }
#if defined(PBL_HEALTH)
static void steps_update(Layer *l, GContext *ctx) { draw_text_glyphs(ctx, layer_get_bounds(l), GS_TRACKING, s_steps_buf, ALIGN_RIGHT); }
static void dist_update(Layer *l, GContext *ctx)  { draw_text_glyphs(ctx, layer_get_bounds(l), GS_TRACKING, s_dist_buf,  ALIGN_RIGHT); }
static void am_update(Layer *l, GContext *ctx)    { draw_text_glyphs(ctx, layer_get_bounds(l), GS_TRACKING, s_am_buf,    ALIGN_RIGHT); }
static void cals_update(Layer *l, GContext *ctx)  { draw_text_glyphs(ctx, layer_get_bounds(l), GS_TRACKING, s_cals_buf,  ALIGN_RIGHT); }
#endif

// ----- Weather mapping -----

static uint32_t resolve_weather_resource(int code, int is_day) {
    if (code < 0) return RESOURCE_ID_IMG_W_WAIT;
    if (code == 0) return is_day ? RESOURCE_ID_IMG_W_CLEAR : RESOURCE_ID_IMG_W_CLEAR_NIGHT;
    if (code == 1 || code == 2) return is_day ? RESOURCE_ID_IMG_W_PARTLY_CLOUDY
                                              : RESOURCE_ID_IMG_W_PARTLY_CLOUDY_NIGHT;
    if (code == 3) return is_day ? RESOURCE_ID_IMG_W_SCATTERED : RESOURCE_ID_IMG_W_CLOUDY_NIGHT;
    if (code == 45 || code == 48) return RESOURCE_ID_IMG_W_FOG;
    if (code >= 51 && code <= 55) return RESOURCE_ID_IMG_W_RAIN;
    if (code == 56 || code == 57) return RESOURCE_ID_IMG_W_ICE;
    if (code == 61 || code == 63) return RESOURCE_ID_IMG_W_RAIN;
    if (code == 65) return RESOURCE_ID_IMG_W_RAIN_HEAVY;
    if (code == 66 || code == 67) return RESOURCE_ID_IMG_W_ICE;
    if (code >= 71 && code <= 77) return RESOURCE_ID_IMG_W_SNOW;
    if (code == 80 || code == 81) return RESOURCE_ID_IMG_W_RAIN;
    if (code == 82) return RESOURCE_ID_IMG_W_RAIN_HEAVY;
    if (code == 85 || code == 86) return RESOURCE_ID_IMG_W_SNOW;
    if (code >= 95 && code <= 99) return RESOURCE_ID_IMG_W_STORM;
    return RESOURCE_ID_IMG_W_UNKNOWN;
}

static void update_weather_icon(void) {
    if (s_weather_bitmap) gbitmap_destroy(s_weather_bitmap);
    s_weather_bitmap = gbitmap_create_with_resource(resolve_weather_resource(s_weather_code, s_is_day));
    bitmap_layer_set_bitmap(s_weather_icon_layer, s_weather_bitmap);
}

// ----- Battery indicator -----

#define BATTERY_LINE_HEIGHT PBL_IF_ROUND_ELSE(5, 3)

static void battery_update_proc(Layer *layer, GContext *ctx) {
    GRect b = layer_get_bounds(layer);

#if defined(PBL_COLOR)
    GColor color;
    if (s_battery_level > 75) color = GColorGreen;
    else if (s_battery_level > 50) color = GColorYellow;
    else if (s_battery_level > 25) color = GColorOrange;
    else color = GColorRed;
    graphics_context_set_fill_color(ctx, color);
#else
    // B&W: the color-coded levels all reduce to black (invisible on the black
    // background), so use white -- level is still conveyed by the bar width.
    graphics_context_set_fill_color(ctx, GColorWhite);
#endif
#if defined(PBL_ROUND)
    // A line along the top edge would be cut off by the bezel, so follow the
    // rim instead: a ring that empties back toward 12 o'clock.
    graphics_fill_radial(ctx, b, GOvalScaleModeFitCircle, BATTERY_LINE_HEIGHT,
                         0, (TRIG_MAX_ANGLE * s_battery_level) / 100);
#else
    int bar_w = (s_battery_level * b.size.w) / 100;
    graphics_fill_rect(ctx, GRect(0, 0, bar_w, b.size.h), 0, GCornerNone);
#endif
}

static void battery_handler(BatteryChargeState charge) {
    s_battery_level = charge.charge_percent;
    if (s_battery_layer) layer_mark_dirty(s_battery_layer);
}

// ----- Time / date update -----

static void update_time(void) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    if (!t) return;

    if (clock_is_24h_style()) {
        strftime(s_time_buf, sizeof(s_time_buf), "%H:%M", t);
    } else {
        strftime(s_time_buf, sizeof(s_time_buf), "%I:%M", t);
        if (s_time_buf[0] == '0') {
            // shift left to drop leading zero
            memmove(s_time_buf, s_time_buf + 1, strlen(s_time_buf));
        }
    }
    layer_mark_dirty(s_time_layer);

    strftime(s_day_buf, sizeof(s_day_buf), "%a", t);
    for (char *p = s_day_buf; *p; p++) {
        if (*p >= 'a' && *p <= 'z') *p -= 32;
    }
    layer_mark_dirty(s_day_layer);

    snprintf(s_date_buf, sizeof(s_date_buf), "%d/%d", t->tm_mon + 1, t->tm_mday);
    layer_mark_dirty(s_date_layer);
}

// ----- Health / tracking -----

#if defined(PBL_HEALTH)
static void refresh_health(void) {
    time_t start = time_start_of_today();
    time_t end = time(NULL);

    HealthServiceAccessibilityMask mask = health_service_metric_accessible(HealthMetricStepCount, start, end);
    int steps = (mask & HealthServiceAccessibilityMaskAvailable)
                ? (int)health_service_sum_today(HealthMetricStepCount) : 0;
    snprintf(s_steps_buf, sizeof(s_steps_buf), "%d", steps);

    mask = health_service_metric_accessible(HealthMetricWalkedDistanceMeters, start, end);
    int meters = (mask & HealthServiceAccessibilityMaskAvailable)
                 ? (int)health_service_sum_today(HealthMetricWalkedDistanceMeters) : 0;
    if (s_use_miles) {
        int tenth_mi = (meters * 10) / 1609;
        snprintf(s_dist_buf, sizeof(s_dist_buf), "%d.%dMI", tenth_mi / 10, tenth_mi % 10);
    } else {
        int tenth_km = meters / 100;
        snprintf(s_dist_buf, sizeof(s_dist_buf), "%d.%dKM", tenth_km / 10, tenth_km % 10);
    }

    mask = health_service_metric_accessible(HealthMetricActiveSeconds, start, end);
    int active_sec = (mask & HealthServiceAccessibilityMaskAvailable)
                     ? (int)health_service_sum_today(HealthMetricActiveSeconds) : 0;
    int am_total = active_sec / 60;
    snprintf(s_am_buf, sizeof(s_am_buf), "%02d:%02d", am_total / 60, am_total % 60);

    int cals = 0;
    mask = health_service_metric_accessible(HealthMetricActiveKCalories, start, end);
    if (mask & HealthServiceAccessibilityMaskAvailable)
        cals += (int)health_service_sum_today(HealthMetricActiveKCalories);
    mask = health_service_metric_accessible(HealthMetricRestingKCalories, start, end);
    if (mask & HealthServiceAccessibilityMaskAvailable)
        cals += (int)health_service_sum_today(HealthMetricRestingKCalories);
    snprintf(s_cals_buf, sizeof(s_cals_buf), "%d", cals);

    layer_mark_dirty(s_steps_layer);
    layer_mark_dirty(s_dist_layer);
    layer_mark_dirty(s_am_layer);
    layer_mark_dirty(s_cals_layer);
}
#endif

// ----- View switching -----

#if defined(PBL_HEALTH)
static uint16_t clamp_timeout_seconds(int value) {
    if (value < 0) return 0;
    if (value > MAX_TRACKING_TIMEOUT_SECONDS) return MAX_TRACKING_TIMEOUT_SECONDS;
    return (uint16_t)value;
}

static uint16_t parse_timeout_tuple(Tuple *t) {
    if (!t) return 0;
    if (t->type == TUPLE_CSTRING) {
        return clamp_timeout_seconds(atoi(t->value->cstring));
    }
    return clamp_timeout_seconds((int)t->value->int32);
}
#endif

static bool parse_bool_tuple(Tuple *t, bool fallback) {
    if (!t) return fallback;
    if (t->type == TUPLE_CSTRING) {
        const char *v = t->value->cstring;
        if (!v) return fallback;
        if (strcmp(v, "true") == 0 || strcmp(v, "TRUE") == 0) return true;
        if (strcmp(v, "false") == 0 || strcmp(v, "FALSE") == 0) return false;
        return atoi(v) != 0;
    }
    return t->value->uint8 != 0;
}

#if defined(PBL_HEALTH)
static void cancel_tracking_timer(void) {
    if (s_tracking_view_timer) {
        app_timer_cancel(s_tracking_view_timer);
        s_tracking_view_timer = NULL;
    }
}

static void return_to_main_display(void *ctx);

static void schedule_tracking_timer(void) {
    cancel_tracking_timer();
    if (s_tracking_display_timeout > 0) {
        s_tracking_view_timer = app_timer_register(
            s_tracking_display_timeout * 1000, return_to_main_display, NULL
        );
    }
}
#endif

static void show_view(ViewMode v) {
    s_view = v;
    bool main_hidden = (v != VIEW_MAIN);
    layer_set_hidden(s_bg_layer, main_hidden);
    layer_set_hidden(s_time_layer, main_hidden);
    layer_set_hidden(s_day_layer, main_hidden);
    layer_set_hidden(s_date_layer, main_hidden);
    layer_set_hidden(s_temp_layer, main_hidden);
    layer_set_hidden(bitmap_layer_get_layer(s_weather_icon_layer), main_hidden);

#if defined(PBL_HEALTH)
    bool track_hidden = (v != VIEW_TRACKING);
    layer_set_hidden(s_tracking_layer, track_hidden);
    layer_set_hidden(s_steps_layer, track_hidden);
    layer_set_hidden(s_dist_layer,  track_hidden);
    layer_set_hidden(s_am_layer,    track_hidden);
    layer_set_hidden(s_cals_layer,  track_hidden);
    layer_set_hidden(bitmap_layer_get_layer(s_steps_icon), track_hidden);
    layer_set_hidden(bitmap_layer_get_layer(s_dist_icon),  track_hidden);
    layer_set_hidden(bitmap_layer_get_layer(s_am_icon),    track_hidden);
    layer_set_hidden(bitmap_layer_get_layer(s_cals_icon),  track_hidden);

    if (v == VIEW_TRACKING) {
        refresh_health();
        schedule_tracking_timer();
    } else {
        cancel_tracking_timer();
    }
#endif
}

#if defined(PBL_HEALTH)
static void return_to_main_display(void *ctx) {
    (void)ctx;
    s_tracking_view_timer = NULL;
    if (s_view == VIEW_TRACKING) {
        show_view(VIEW_MAIN);
    }
}
#endif

static void refresh_temperature_display(void) {
    if (s_temperature > -900) {
        int shown = s_temperature;
        if (s_use_fahrenheit) {
            // Signed rounding to nearest integer for C->F conversion.
            shown = ((s_temperature * 9) + (s_temperature >= 0 ? 2 : -2)) / 5 + 32;
        }
        snprintf(s_temp_buf, sizeof(s_temp_buf), "%d*%c", shown, s_use_fahrenheit ? 'F' : 'C');
    } else {
        snprintf(s_temp_buf, sizeof(s_temp_buf), "--*%c", s_use_fahrenheit ? 'F' : 'C');
    }
    layer_mark_dirty(s_temp_layer);
}

#if defined(PBL_HEALTH)
static void tap_handler(AccelAxisType axis, int32_t direction) {
    (void)axis;
    (void)direction;
    time_t now = time(NULL);
    if (now - s_last_tap_time < TAP_DEBOUNCE_SECONDS) {
        return;
    }
    s_last_tap_time = now;
    show_view(s_view == VIEW_MAIN ? VIEW_TRACKING : VIEW_MAIN);
}
#endif

// ----- AppMessage -----

static void request_weather(void) {
    DictionaryIterator *iter;
    if (app_message_outbox_begin(&iter) == APP_MSG_OK) {
        dict_write_uint8(iter, MESSAGE_KEY_REQUEST_WEATHER, 1);
        app_message_outbox_send();
    }
}

static void tick_handler(struct tm *tick_time, TimeUnits units_changed) {
    update_time();
#if defined(PBL_HEALTH)
    if (s_view == VIEW_TRACKING) refresh_health();
#endif
    if (tick_time->tm_min % 30 == 0) request_weather();
}

static void inbox_received(DictionaryIterator *iter, void *ctx) {
    Tuple *t_temp = dict_find(iter, MESSAGE_KEY_TEMPERATURE);
    Tuple *t_code = dict_find(iter, MESSAGE_KEY_WEATHER_CODE);
    Tuple *t_day  = dict_find(iter, MESSAGE_KEY_IS_DAY);
#if defined(PBL_HEALTH)
    Tuple *t_timeout = dict_find(iter, MESSAGE_KEY_HEALTH_DISPLAY_TIMEOUT);
#endif
    Tuple *t_temp_unit = dict_find(iter, MESSAGE_KEY_TEMP_UNIT_IS_F);
    Tuple *t_dist_unit = dict_find(iter, MESSAGE_KEY_DIST_UNIT_IS_MI);
    Tuple *t_show_batt = dict_find(iter, MESSAGE_KEY_SHOW_BATTERY);

    bool weather_changed = false;
    if (t_temp) s_temperature = (int)t_temp->value->int32;
    if (t_code) {
        s_weather_code = (int)t_code->value->int32;
        weather_changed = true;
    }
    if (t_day) {
        s_is_day = (int)t_day->value->int32;
        weather_changed = true;
    }
    if (t_temp_unit) {
        s_use_fahrenheit = parse_bool_tuple(t_temp_unit, true);
        persist_write_int(MESSAGE_KEY_TEMP_UNIT_IS_F, s_use_fahrenheit ? 1 : 0);
        refresh_temperature_display();
    }
    if (t_dist_unit) {
        s_use_miles = parse_bool_tuple(t_dist_unit, true);
        persist_write_int(MESSAGE_KEY_DIST_UNIT_IS_MI, s_use_miles ? 1 : 0);
#if defined(PBL_HEALTH)
        if (s_view == VIEW_TRACKING) refresh_health();
#endif
    }
#if defined(PBL_HEALTH)
    if (t_timeout) {
        s_tracking_display_timeout = parse_timeout_tuple(t_timeout);
        persist_write_int(MESSAGE_KEY_HEALTH_DISPLAY_TIMEOUT, s_tracking_display_timeout);
        if (s_view == VIEW_TRACKING) {
            schedule_tracking_timer();
        } else {
            cancel_tracking_timer();
        }
    }
#endif

    if (t_show_batt) {
        s_show_battery = parse_bool_tuple(t_show_batt, false);
        persist_write_int(MESSAGE_KEY_SHOW_BATTERY, s_show_battery ? 1 : 0);
        if (s_battery_layer) {
            layer_set_hidden(s_battery_layer, !s_show_battery);
            if (s_show_battery) layer_mark_dirty(s_battery_layer);
        }
    }

    if (t_temp) refresh_temperature_display();
    if (weather_changed) update_weather_icon();
}

static void inbox_dropped(AppMessageResult reason, void *ctx) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "Inbox dropped: %d", (int)reason);
}

// ----- Glyph loading -----

static void load_big(void) {
    static const char chs[] = "0123456789:";
    static const uint32_t ids[] = {
        RESOURCE_ID_IMG_GLYPH_BW_D0, RESOURCE_ID_IMG_GLYPH_BW_D1, RESOURCE_ID_IMG_GLYPH_BW_D2,
        RESOURCE_ID_IMG_GLYPH_BW_D3, RESOURCE_ID_IMG_GLYPH_BW_D4, RESOURCE_ID_IMG_GLYPH_BW_D5,
        RESOURCE_ID_IMG_GLYPH_BW_D6, RESOURCE_ID_IMG_GLYPH_BW_D7, RESOURCE_ID_IMG_GLYPH_BW_D8,
        RESOURCE_ID_IMG_GLYPH_BW_D9, RESOURCE_ID_IMG_GLYPH_BW_COLON
    };
    for (int i = 0; i < G_BIG_COUNT; i++) {
        s_glyph_big[i].ch = chs[i];
        s_glyph_big[i].bmp = gbitmap_create_with_resource(ids[i]);
    }
}

static void load_red(void) {
    static const char chs[] = "AEDFHIMNORSTUW";
    static const uint32_t ids[] = {
        RESOURCE_ID_IMG_GLYPH_MR_A, RESOURCE_ID_IMG_GLYPH_MR_E, RESOURCE_ID_IMG_GLYPH_MR_D,
        RESOURCE_ID_IMG_GLYPH_MR_F, RESOURCE_ID_IMG_GLYPH_MR_H, RESOURCE_ID_IMG_GLYPH_MR_I,
        RESOURCE_ID_IMG_GLYPH_MR_M, RESOURCE_ID_IMG_GLYPH_MR_N, RESOURCE_ID_IMG_GLYPH_MR_O,
        RESOURCE_ID_IMG_GLYPH_MR_R, RESOURCE_ID_IMG_GLYPH_MR_S, RESOURCE_ID_IMG_GLYPH_MR_T,
        RESOURCE_ID_IMG_GLYPH_MR_U, RESOURCE_ID_IMG_GLYPH_MR_W
    };
    for (int i = 0; i < 14; i++) {
        s_glyph_red[i].ch = chs[i];
        s_glyph_red[i].bmp = gbitmap_create_with_resource(ids[i]);
    }
}

static void load_green(void) {
    static const char chs[] = "0123456789/";
    static const uint32_t ids[] = {
        RESOURCE_ID_IMG_GLYPH_MG_D0, RESOURCE_ID_IMG_GLYPH_MG_D1, RESOURCE_ID_IMG_GLYPH_MG_D2,
        RESOURCE_ID_IMG_GLYPH_MG_D3, RESOURCE_ID_IMG_GLYPH_MG_D4, RESOURCE_ID_IMG_GLYPH_MG_D5,
        RESOURCE_ID_IMG_GLYPH_MG_D6, RESOURCE_ID_IMG_GLYPH_MG_D7, RESOURCE_ID_IMG_GLYPH_MG_D8,
        RESOURCE_ID_IMG_GLYPH_MG_D9, RESOURCE_ID_IMG_GLYPH_MG_SLASH
    };
    for (int i = 0; i < 11; i++) {
        s_glyph_green[i].ch = chs[i];
        s_glyph_green[i].bmp = gbitmap_create_with_resource(ids[i]);
    }
}

static void load_white_med(void) {
    static const char chs[] = "0123456789:.MIK";
    static const uint32_t ids[] = {
        RESOURCE_ID_IMG_GLYPH_MW_D0, RESOURCE_ID_IMG_GLYPH_MW_D1, RESOURCE_ID_IMG_GLYPH_MW_D2,
        RESOURCE_ID_IMG_GLYPH_MW_D3, RESOURCE_ID_IMG_GLYPH_MW_D4, RESOURCE_ID_IMG_GLYPH_MW_D5,
        RESOURCE_ID_IMG_GLYPH_MW_D6, RESOURCE_ID_IMG_GLYPH_MW_D7, RESOURCE_ID_IMG_GLYPH_MW_D8,
        RESOURCE_ID_IMG_GLYPH_MW_D9, RESOURCE_ID_IMG_GLYPH_MW_COLON,
        RESOURCE_ID_IMG_GLYPH_MW_DOT, RESOURCE_ID_IMG_GLYPH_MW_M, RESOURCE_ID_IMG_GLYPH_MW_I,
        RESOURCE_ID_IMG_GLYPH_MW_K
    };
    for (int i = 0; i < 15; i++) {
        s_glyph_white_med[i].ch = chs[i];
        s_glyph_white_med[i].bmp = gbitmap_create_with_resource(ids[i]);
    }
}

static void load_yellow(void) {
    static const char chs[] = "0123456789-*FC";
    static const uint32_t ids[] = {
        RESOURCE_ID_IMG_GLYPH_SY_D0, RESOURCE_ID_IMG_GLYPH_SY_D1, RESOURCE_ID_IMG_GLYPH_SY_D2,
        RESOURCE_ID_IMG_GLYPH_SY_D3, RESOURCE_ID_IMG_GLYPH_SY_D4, RESOURCE_ID_IMG_GLYPH_SY_D5,
        RESOURCE_ID_IMG_GLYPH_SY_D6, RESOURCE_ID_IMG_GLYPH_SY_D7, RESOURCE_ID_IMG_GLYPH_SY_D8,
        RESOURCE_ID_IMG_GLYPH_SY_D9, RESOURCE_ID_IMG_GLYPH_SY_DASH,
        RESOURCE_ID_IMG_GLYPH_SY_DEG, RESOURCE_ID_IMG_GLYPH_SY_F, RESOURCE_ID_IMG_GLYPH_SY_C
    };
    for (int i = 0; i < G_SMALL_COUNT; i++) {
        s_glyph_yellow[i].ch = chs[i];
        s_glyph_yellow[i].bmp = gbitmap_create_with_resource(ids[i]);
    }
}

static void unload_glyphs(void) {
    for (int i = 0; i < G_BIG_COUNT; i++) if (s_glyph_big[i].bmp) gbitmap_destroy(s_glyph_big[i].bmp);
    for (int i = 0; i < 14; i++) if (s_glyph_red[i].bmp) gbitmap_destroy(s_glyph_red[i].bmp);
    for (int i = 0; i < 11; i++) if (s_glyph_green[i].bmp) gbitmap_destroy(s_glyph_green[i].bmp);
    for (int i = 0; i < 15; i++) if (s_glyph_white_med[i].bmp) gbitmap_destroy(s_glyph_white_med[i].bmp);
    for (int i = 0; i < G_SMALL_COUNT; i++) if (s_glyph_yellow[i].bmp) gbitmap_destroy(s_glyph_yellow[i].bmp);
}

// ----- Window -----

#if defined(PBL_ROUND)
// Scale a gabbro (260x260) coordinate to the disc with bounds b.
#define RS(n) ((n) * b.size.w / 260)
#endif

static void window_load(Window *win) {
    Layer *root = window_get_root_layer(win);
    GRect b = layer_get_bounds(root);

    s_half_w = b.size.w / 2;
#if defined(PBL_ROUND)
    int time_y = RS(76);
    s_split_y  = RS(156);
    s_bottom_y = RS(200);
    s_time_band = GRect(0, time_y, b.size.w, s_split_y - time_y);
    GRect weather_frame = GRect(0, RS(10), b.size.w, RS(64));
    // Keep the row's text clear of the bezel, which curves in toward its bottom.
    int inset = RS(25), cell_w = s_half_w - inset - RS(2);
    GRect temp_frame = GRect(inset, s_split_y, cell_w, s_bottom_y - s_split_y);
    GRect date_frame = GRect(b.size.w - inset - cell_w, s_split_y, cell_w, s_bottom_y - s_split_y);
    // Stops short of the bottom so the corners of "MON" clear the battery ring.
    GRect day_frame  = GRect(0, s_bottom_y, b.size.w, RS(55));
#else
    // Derive layout geometry so the 2x3 grid scales across platforms.
    s_row_h = b.size.h / 3;
    s_time_band = GRect(0, 0, b.size.w, s_row_h);
    GRect weather_frame = GRect(0, s_row_h, s_half_w, s_row_h);
    GRect temp_frame    = GRect(s_half_w, s_row_h, s_half_w, s_row_h);
    GRect day_frame     = GRect(0, s_row_h * 2, s_half_w, s_row_h);
    GRect date_frame    = GRect(s_half_w, s_row_h * 2, s_half_w, s_row_h);
#endif

    load_big();
    load_red();
    load_green();
    load_white_med();
    load_yellow();

    s_bg_layer = layer_create(b);
    layer_set_update_proc(s_bg_layer, bg_update_proc);
    layer_add_child(root, s_bg_layer);

    // MAIN VIEW
    s_time_layer = layer_create(s_time_band);
    layer_set_update_proc(s_time_layer, time_update);
    layer_add_child(root, s_time_layer);

    // The BitmapLayer centers the (platform-specific sized) icon in its cell.
    s_weather_icon_layer = bitmap_layer_create(weather_frame);
    bitmap_layer_set_compositing_mode(s_weather_icon_layer, GCompOpSet);
    layer_add_child(root, bitmap_layer_get_layer(s_weather_icon_layer));

    s_temp_layer = layer_create(temp_frame);
    layer_set_update_proc(s_temp_layer, temp_update);
    layer_add_child(root, s_temp_layer);

    s_day_layer = layer_create(day_frame);
    layer_set_update_proc(s_day_layer, day_update);
    layer_add_child(root, s_day_layer);

    s_date_layer = layer_create(date_frame);
    layer_set_update_proc(s_date_layer, date_update);
    layer_add_child(root, s_date_layer);

#if defined(PBL_HEALTH)
    // TRACKING VIEW (health platforms only)
    s_tracking_layer = layer_create(b);
    layer_set_update_proc(s_tracking_layer, tracking_update_proc);
    layer_add_child(root, s_tracking_layer);

    GRect rows[4];  // content box of each row: icon on the left, value on the right
#if defined(PBL_ROUND)
    // The outer rows are taller because their content has to sit toward the
    // middle of the disc. All rows share one pair of columns, set by the width
    // available to the outer ones.
    static const int16_t bounds_y[5]  = { 0, 74, 130, 186, 260 };
    static const int16_t content_y[4] = { 32, 83, 139, 190 };
    for (int i = 0; i < 5; i++) s_track_y[i] = RS(bounds_y[i]);
    for (int i = 0; i < 4; i++) rows[i] = GRect(RS(50), RS(content_y[i]), RS(160), RS(38));
    int icon_x = 0;
    int val_x = RS(38);
    int val_margin = 0;
#else
    int rh = b.size.h / 4;
    for (int i = 0; i < 4; i++) rows[i] = GRect(0, i * rh, b.size.w, rh);
    // Layout ratios chosen so emery (w=200) reproduces the original pixel
    // positions exactly (icon at x=15, values at x=65, 8px right margin) while
    // scaling proportionally on the 144px platforms.
    int icon_x = (b.size.w * 15) / 200;
    int val_x = (b.size.w * 65) / 200;
    int val_margin = (b.size.w * 8) / 200;
#endif

    s_steps_bitmap = gbitmap_create_with_resource(RESOURCE_ID_IMG_STEPS);
    s_dist_bitmap  = gbitmap_create_with_resource(RESOURCE_ID_IMG_DIST);
    s_am_bitmap    = gbitmap_create_with_resource(RESOURCE_ID_IMG_AM);
    s_cals_bitmap  = gbitmap_create_with_resource(RESOURCE_ID_IMG_CALS);

    // Each icon sits at a fixed left margin, vertically centered in its row,
    // sized to the (platform-specific) bitmap.
    GBitmap *icon_bmps[4] = { s_steps_bitmap, s_dist_bitmap, s_am_bitmap, s_cals_bitmap };
    BitmapLayer **icon_layers[4] = { &s_steps_icon, &s_dist_icon, &s_am_icon, &s_cals_icon };
    for (int i = 0; i < 4; i++) {
        GRect ib = gbitmap_get_bounds(icon_bmps[i]);
        GRect frame = GRect(rows[i].origin.x + icon_x,
                            rows[i].origin.y + (rows[i].size.h - ib.size.h) / 2,
                            ib.size.w, ib.size.h);
        *icon_layers[i] = bitmap_layer_create(frame);
        bitmap_layer_set_compositing_mode(*icon_layers[i], GCompOpSet);
        bitmap_layer_set_bitmap(*icon_layers[i], icon_bmps[i]);
        layer_add_child(root, bitmap_layer_get_layer(*icon_layers[i]));
    }

    Layer **val_layers[4] = { &s_steps_layer, &s_dist_layer, &s_am_layer, &s_cals_layer };
    for (int i = 0; i < 4; i++) {
        *val_layers[i] = layer_create(GRect(rows[i].origin.x + val_x, rows[i].origin.y,
                                            rows[i].size.w - val_x - val_margin, rows[i].size.h));
    }
    layer_set_update_proc(s_steps_layer, steps_update);
    layer_set_update_proc(s_dist_layer,  dist_update);
    layer_set_update_proc(s_am_layer,    am_update);
    layer_set_update_proc(s_cals_layer,  cals_update);
    layer_add_child(root, s_steps_layer);
    layer_add_child(root, s_dist_layer);
    layer_add_child(root, s_am_layer);
    layer_add_child(root, s_cals_layer);
#endif

    // Battery indicator (added last so it draws on top of all views)
    s_battery_layer = layer_create(PBL_IF_ROUND_ELSE(b, GRect(0, 0, b.size.w, BATTERY_LINE_HEIGHT)));
    layer_set_update_proc(s_battery_layer, battery_update_proc);
    layer_set_hidden(s_battery_layer, !s_show_battery);
    layer_add_child(root, s_battery_layer);

    // Initial
    refresh_temperature_display();
    update_time();
    update_weather_icon();
    show_view(VIEW_MAIN);
}

static void window_unload(Window *win) {
    layer_destroy(s_time_layer);
    layer_destroy(s_temp_layer);
    layer_destroy(s_day_layer);
    layer_destroy(s_date_layer);

    bitmap_layer_destroy(s_weather_icon_layer);
    if (s_weather_bitmap) gbitmap_destroy(s_weather_bitmap);

#if defined(PBL_HEALTH)
    layer_destroy(s_steps_layer);
    layer_destroy(s_dist_layer);
    layer_destroy(s_am_layer);
    layer_destroy(s_cals_layer);

    bitmap_layer_destroy(s_steps_icon);
    bitmap_layer_destroy(s_dist_icon);
    bitmap_layer_destroy(s_am_icon);
    bitmap_layer_destroy(s_cals_icon);
    gbitmap_destroy(s_steps_bitmap);
    gbitmap_destroy(s_dist_bitmap);
    gbitmap_destroy(s_am_bitmap);
    gbitmap_destroy(s_cals_bitmap);

    layer_destroy(s_tracking_layer);
#endif
    layer_destroy(s_bg_layer);
    layer_destroy(s_battery_layer);

    unload_glyphs();
}

static void init(void) {
#if defined(PBL_HEALTH)
    s_tracking_display_timeout = persist_exists(MESSAGE_KEY_HEALTH_DISPLAY_TIMEOUT)
        ? clamp_timeout_seconds(persist_read_int(MESSAGE_KEY_HEALTH_DISPLAY_TIMEOUT))
        : 0;
#endif
    s_use_fahrenheit = persist_exists(MESSAGE_KEY_TEMP_UNIT_IS_F)
        ? persist_read_int(MESSAGE_KEY_TEMP_UNIT_IS_F) != 0
        : true;
    s_use_miles = persist_exists(MESSAGE_KEY_DIST_UNIT_IS_MI)
        ? persist_read_int(MESSAGE_KEY_DIST_UNIT_IS_MI) != 0
        : true;
    s_show_battery = persist_exists(MESSAGE_KEY_SHOW_BATTERY)
        ? persist_read_int(MESSAGE_KEY_SHOW_BATTERY) != 0
        : false;

    s_window = window_create();
    window_set_background_color(s_window, GColorBlack);
    window_set_window_handlers(s_window, (WindowHandlers){
        .load = window_load,
        .unload = window_unload,
    });
    window_stack_push(s_window, true);

    tick_timer_service_subscribe(MINUTE_UNIT, tick_handler);
#if defined(PBL_HEALTH)
    accel_tap_service_subscribe(tap_handler);  // tap toggles the tracking view
#endif
    battery_state_service_subscribe(battery_handler);
    s_battery_level = battery_state_service_peek().charge_percent;

    app_message_register_inbox_received(inbox_received);
    app_message_register_inbox_dropped(inbox_dropped);
    app_message_open(256, 64);
}

static void deinit(void) {
#if defined(PBL_HEALTH)
    cancel_tracking_timer();
    accel_tap_service_unsubscribe();
#endif
    battery_state_service_unsubscribe();
    tick_timer_service_unsubscribe();
    window_destroy(s_window);
}

int main(void) {
    init();
    app_event_loop();
    deinit();
    return 0;
}

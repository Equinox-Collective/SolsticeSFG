#include "sol_test.h"

static void build_ui_bmp_font(uint8_t table[64 * 8], sol_font_t *out_font) {
    size_t i;
    TEST_MEMZERO(table, 64u * 8u);
    for (i = 33u; i < 96u; ++i) {
        size_t off = (i - 32u) * 8u;
        table[off + 1u] = 0x3Cu;
        table[off + 2u] = 0x66u;
        table[off + 3u] = 0x7Eu;
        table[off + 4u] = 0x66u;
        table[off + 5u] = 0x66u;
        table[off + 6u] = 0x3Cu;
    }
    TEST_ASSERT(sol_font_init_bitmap(out_font, table, 8, 8, 32u, 64u, true) == SOL_OK);
}

static void test_buttons_toggles_and_sliders(void) {
    uint8_t bmp[64 * 8];
    sol_font_t font;
    sol_theme_t th = sol_theme_equinox();
    sol_ui_ctx_t ctx;
    sol_widget_t root;
    sol_widget_t btn;
    sol_widget_t tog;
    sol_widget_t sld;
    sol_input_t in;
    uint32_t fb[320 * 240];
    sol_surface_t surf;

    build_ui_bmp_font(bmp, &font);
    sol_ui_init(&ctx, &font, &th);
    TEST_ASSERT(sol_surface_init(&surf, fb, 320, 240, 320) == SOL_OK);

    sol_ui_box(&ctx, &root, NULL);
    sol_ui_button(&ctx, &btn, &root, "APPLY");
    sol_ui_toggle(&ctx, &tog, &root, "BLUR", false);
    sol_ui_slider(&ctx, &sld, &root, 0, 100, 20);
    sld.node.style.width = SOL_PX(200);

    /* Frame 1: Initial layout + press inside button */
    TEST_MEMZERO(&in, sizeof(in));
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 320, 240), &in);

    in.mouse_x = btn.node.rect.x + 10;
    in.mouse_y = btn.node.rect.y + 10;
    in.mouse_down = SOL_BTN_LEFT;
    in.mouse_pressed = SOL_BTN_LEFT;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 320, 240), &in);
    TEST_ASSERT(btn.pressed && !btn.clicked);

    /* Frame 2: Release inside button -> clicked == true */
    in.mouse_down = 0u;
    in.mouse_pressed = 0u;
    in.mouse_released = SOL_BTN_LEFT;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 320, 240), &in);
    TEST_ASSERT(btn.clicked);

    /* Click toggle -> flips checked */
    in.mouse_x = tog.node.rect.x + 12;
    in.mouse_y = tog.node.rect.y + 10;
    in.mouse_down = SOL_BTN_LEFT;
    in.mouse_pressed = SOL_BTN_LEFT;
    in.mouse_released = 0u;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 320, 240), &in);
    in.mouse_down = 0u;
    in.mouse_pressed = 0u;
    in.mouse_released = SOL_BTN_LEFT;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 320, 240), &in);
    TEST_ASSERT(tog.checked && tog.changed);

    /* Drag slider to right edge -> value near 100 */
    in.mouse_x = sld.node.rect.x + sld.node.rect.w - 8;
    in.mouse_y = sld.node.rect.y + 10;
    in.mouse_down = SOL_BTN_LEFT;
    in.mouse_pressed = SOL_BTN_LEFT;
    in.mouse_released = 0u;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 320, 240), &in);
    TEST_ASSERT(sld.value == 100 && sld.changed);

    sol_clear(&surf, th.bg);
    sol_ui_render(&ctx, &root, &surf);
    TEST_ASSERT(sol_get_pixel(&surf, btn.node.rect.x + 1, btn.node.rect.y + 1) != th.bg);
}

static void test_text_input_scroll_and_window_drag(void) {
    uint8_t bmp[64 * 8];
    sol_font_t font;
    sol_ui_ctx_t ctx;
    sol_widget_t root;
    sol_widget_t scroll;
    sol_widget_t inp;
    sol_widget_t spacer;
    sol_widget_t win;
    char buf[32] = "HI";
    sol_input_t in;

    build_ui_bmp_font(bmp, &font);
    sol_ui_init(&ctx, &font, NULL);

    sol_ui_box(&ctx, &root, NULL);
    sol_ui_scroll(&ctx, &scroll, &root);
    scroll.node.style.width = SOL_PX(260);
    scroll.node.style.height = SOL_PX(100);

    sol_ui_input(&ctx, &inp, &scroll, buf, sizeof(buf), "TYPE");
    inp.node.style.width = SOL_PX(220);

    sol_ui_box(&ctx, &spacer, &scroll);
    spacer.node.style.height = SOL_PX(200);

    sol_ui_window(&ctx, &win, &root, "WIN", SOL_RECT(40, 40, 160, 120));

    TEST_MEMZERO(&in, sizeof(in));
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 400, 300), &in);

    /* Focus input & type 2-byte UTF-8 Cyrillic 'Ж' (0xD0 0x96) then Backspace */
    in.mouse_x = inp.node.rect.x + 100;
    in.mouse_y = inp.node.rect.y + 12;
    in.mouse_down = SOL_BTN_LEFT;
    in.mouse_pressed = SOL_BTN_LEFT;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 400, 300), &in);
    in.mouse_down = 0u;
    in.mouse_pressed = 0u;
    in.mouse_released = SOL_BTN_LEFT;
    in.text_utf8[0] = (char)0xD0u;
    in.text_utf8[1] = (char)0x96u;
    in.text_len = 2u;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 400, 300), &in);
    TEST_ASSERT(inp.input_len == 4u && inp.cursor_byte == 4u);

    in.text_len = 0u;
    in.key_pressed = SOL_KEY_BACKSPACE;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 400, 300), &in);
    TEST_ASSERT(inp.input_len == 2u && sol__memcmp(buf, "HI", 3u) == 0);

    /* Wheel scroll down inside scroll container */
    in.key_pressed = SOL_KEY_NONE;
    in.mouse_x = scroll.node.rect.x + 20;
    in.mouse_y = scroll.node.rect.y + 20;
    in.wheel_y = -2;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 400, 300), &in);
    TEST_ASSERT(scroll.scroll_y > 0);

    /* Drag window titlebar by (+30, +20) */
    in.wheel_y = 0;
    in.mouse_released = 0u;
    in.mouse_x = 60;
    in.mouse_y = 50;
    in.mouse_down = SOL_BTN_LEFT;
    in.mouse_pressed = SOL_BTN_LEFT;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 400, 300), &in);
    in.mouse_pressed = 0u;
    in.mouse_x = 90;
    in.mouse_y = 70;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 400, 300), &in);
    TEST_ASSERT(win.node.rect.x == 70 && win.node.rect.y == 60);
}

static void test_de_widgets_resize_and_snap(void) {
    uint8_t bmp[64 * 8];
    sol_font_t font;
    sol_ui_ctx_t ctx;
    sol_widget_t root;
    sol_widget_t dock;
    sol_widget_t ws;
    sol_widget_t tray;
    sol_widget_t menu;
    sol_widget_t win;
    sol_input_t in;

    build_ui_bmp_font(bmp, &font);
    sol_ui_init(&ctx, &font, NULL);

    sol_ui_box(&ctx, &root, NULL);
    sol_ui_dock(&ctx, &dock, &root, SOL_DIR_ROW);
    sol_ui_workspaces(&ctx, &ws, &dock, 4, 0);
    sol_ui_tray_icon(&ctx, &tray, &dock, NULL, "NET");
    tray.badge_color = SOL_COLOR_GREEN;
    sol_ui_menu(&ctx, &menu, &root, 300, 20, 120);
    sol_ui_window(&ctx, &win, &root, "DEWIN", SOL_RECT(100, 100, 180, 120));

    TEST_MEMZERO(&in, sizeof(in));
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 800, 600), &in);

    /* Click workspace #3 pill */
    in.mouse_x = ws.node.rect.x + 4 + 2 * 24 + 8;
    in.mouse_y = ws.node.rect.y + 12;
    in.mouse_down = SOL_BTN_LEFT;
    in.mouse_pressed = SOL_BTN_LEFT;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 800, 600), &in);
    TEST_ASSERT(ws.active_ws == 2 && ws.changed);
    /* Clicking outside menu must auto-dismiss it */
    TEST_ASSERT(menu.node.style.hidden);

    /* Resize window via bottom-right corner by (+40, +30) */
    in.mouse_x = win.node.rect.x + win.node.rect.w - 3;
    in.mouse_y = win.node.rect.y + win.node.rect.h - 3;
    in.mouse_down = SOL_BTN_LEFT;
    in.mouse_pressed = SOL_BTN_LEFT;
    in.mouse_released = 0u;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 800, 600), &in);
    in.mouse_pressed = 0u;
    in.mouse_x += 40;
    in.mouse_y += 30;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 800, 600), &in);
    in.mouse_down = 0u;
    in.mouse_released = SOL_BTN_LEFT;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 800, 600), &in);
    TEST_ASSERT(win.node.rect.w == 220 && win.node.rect.h == 150);

    /* Drag window titlebar to left edge (x=5) -> snap preview & commit to left half */
    in.mouse_x = win.node.rect.x + 20;
    in.mouse_y = win.node.rect.y + 12;
    in.mouse_down = SOL_BTN_LEFT;
    in.mouse_pressed = SOL_BTN_LEFT;
    in.mouse_released = 0u;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 800, 600), &in);
    in.mouse_pressed = 0u;
    in.mouse_x = 5;
    in.mouse_y = 200;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 800, 600), &in);
    TEST_ASSERT(ctx.snap_zone == 1);
    in.mouse_down = 0u;
    in.mouse_released = SOL_BTN_LEFT;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 800, 600), &in);
    TEST_ASSERT(ctx.snap_zone == 0 && win.node.rect.w == 394 && win.node.rect.x == 4);
}

static char g_mock_clip[64];
static size_t g_mock_clip_len = 0u;

static size_t mock_clip_get(void *user_data, char *dst, size_t dst_cap) {
    size_t n = (g_mock_clip_len < dst_cap) ? g_mock_clip_len : (dst_cap - 1u);
    (void)user_data;
    if (dst == NULL || dst_cap == 0u) {
        return 0u;
    }
    if (n > 0u) {
        SOL_MEMCPY(dst, g_mock_clip, n);
    }
    dst[n] = '\0';
    return n;
}

static void mock_clip_set(void *user_data, const char *utf8, size_t byte_len) {
    size_t n = (byte_len < sizeof(g_mock_clip)) ? byte_len : (sizeof(g_mock_clip) - 1u);
    (void)user_data;
    if (n > 0u) {
        SOL_MEMCPY(g_mock_clip, utf8, n);
    }
    g_mock_clip[n] = '\0';
    g_mock_clip_len = n;
}

static void test_radio_tabs_modal_clipboard_and_tab_nav(void) {
    static const char *const k_tabs[3] = {"ONE", "TWO", "THREE"};
    uint8_t bmp[64 * 8];
    sol_font_t font;
    sol_ui_ctx_t ctx;
    sol_widget_t root;
    sol_widget_t r1;
    sol_widget_t r2;
    sol_widget_t tabs;
    sol_widget_t inp;
    sol_widget_t modal;
    sol_widget_t modal_btn;
    char buf[32] = "HELLO WORLD";
    sol_input_t in;

    build_ui_bmp_font(bmp, &font);
    sol_ui_init(&ctx, &font, NULL);
    sol_ui_set_clipboard(&ctx, mock_clip_get, mock_clip_set, NULL);
    g_mock_clip_len = 0u;

    sol_ui_box(&ctx, &root, NULL);
    sol_ui_radio(&ctx, &r1, &root, "OPT1", 1, true);
    sol_ui_radio(&ctx, &r2, &root, "OPT2", 1, false);
    sol_ui_tabs(&ctx, &tabs, &root, k_tabs, 3, 0);
    sol_ui_input(&ctx, &inp, &root, buf, sizeof(buf), "IN");
    inp.node.style.width = SOL_PX(220);

    sol_ui_modal(&ctx, &modal, &root, "CONFIRM", 200, 120);
    sol_ui_button(&ctx, &modal_btn, &modal, "OK");

    TEST_MEMZERO(&in, sizeof(in));
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 500, 400), &in);

    /* Modal must stay centered and block clicks to background radio button */
    TEST_ASSERT(modal.node.rect.x == 150 && modal.node.rect.y == 140);
    in.mouse_x = r2.node.rect.x + 8;
    in.mouse_y = r2.node.rect.y + 8;
    in.mouse_down = SOL_BTN_LEFT;
    in.mouse_pressed = SOL_BTN_LEFT;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 500, 400), &in);
    /* Background click dismissed modal on backdrop without toggling r2 */
    TEST_ASSERT(modal.closed && !r2.checked && r1.checked);

    /* Now click Radio 2 -> unchecks Radio 1 */
    in.mouse_down = 0u;
    in.mouse_pressed = 0u;
    in.mouse_released = SOL_BTN_LEFT;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 500, 400), &in);

    in.mouse_released = 0u;
    in.mouse_down = SOL_BTN_LEFT;
    in.mouse_pressed = SOL_BTN_LEFT;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 500, 400), &in);
    in.mouse_down = 0u;
    in.mouse_pressed = 0u;
    in.mouse_released = SOL_BTN_LEFT;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 500, 400), &in);
    TEST_ASSERT(r2.checked && !r1.checked);

    /* Click Tab #2 */
    in.mouse_x = tabs.node.rect.x + tabs.node.rect.w / 2;
    in.mouse_y = tabs.node.rect.y + 12;
    in.mouse_down = SOL_BTN_LEFT;
    in.mouse_pressed = SOL_BTN_LEFT;
    in.mouse_released = 0u;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 500, 400), &in);
    TEST_ASSERT(tabs.active_tab == 1 && tabs.changed);

    /* Tab key navigation: tabs -> inp */
    in.mouse_down = 0u;
    in.mouse_pressed = 0u;
    in.key_pressed = SOL_KEY_TAB;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 500, 400), &in);
    TEST_ASSERT(ctx.focused == &inp);

    /* Ctrl+A -> Ctrl+C -> Ctrl+V duplicates text */
    in.key_mods = SOL_MOD_CTRL;
    in.key_pressed = SOL_KEY_A;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 500, 400), &in);
    in.key_pressed = SOL_KEY_C;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 500, 400), &in);
    TEST_ASSERT(g_mock_clip_len == 11u);
    in.key_pressed = SOL_KEY_V;
    sol_ui_step(&ctx, &root, SOL_RECT(0, 0, 500, 400), &in);
    TEST_ASSERT(sol__memcmp(buf, "HELLO WORLD", 12u) == 0);
}

int main(void) {
    test_buttons_toggles_and_sliders();
    test_text_input_scroll_and_window_drag();
    test_de_widgets_resize_and_snap();
    test_radio_tabs_modal_clipboard_and_tab_nav();

    TEST_REPORT("test_ui");
    return 0;
}

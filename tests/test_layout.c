#include "sol_test.h"

static void wrap_measure_cb(sol_node_t *node, int32_t avail_w, int32_t avail_h, int32_t *out_w,
                            int32_t *out_h) {
    (void)node;
    (void)avail_h;
    if (avail_w <= 0) {
        *out_w = 200;
        *out_h = 20;
    } else {
        /* Simulated 200px wide paragraph wrapping cleanly into taller block when narrow */
        *out_w = avail_w;
        *out_h = (avail_w < 120) ? 40 : 20;
    }
}

static void test_row_grow_gap_and_padding(void) {
    sol_node_t root;
    sol_node_t left;
    sol_node_t center;
    sol_node_t right;

    sol_node_init(&root);
    root.style.dir = SOL_DIR_ROW;
    root.style.pad = SOL_PAD_ALL(10);
    root.style.gap = 10;
    root.style.cross_align = SOL_CROSS_STRETCH;

    sol_node_init(&left);
    left.style.width = SOL_PX(80);

    sol_node_init(&center);
    center.style.width = SOL_GROW(2);

    sol_node_init(&right);
    right.style.width = SOL_GROW(1);

    sol_node_add_child(&root, &left);
    sol_node_add_child(&root, &center);
    sol_node_add_child(&root, &right);

    /* Root 400x100 -> inner_w = 380, gaps = 20, fixed = 80 -> grow rem = 280 */
    sol_layout_compute(&root, SOL_RECT(0, 0, 400, 100));

    TEST_ASSERT(sol_rect_equals(left.rect, SOL_RECT(10, 10, 80, 80)));
    TEST_ASSERT(center.rect.x == 100 && center.rect.w == 186 && center.rect.h == 80);
    TEST_ASSERT(right.rect.x == 296 && right.rect.w == 94 && right.rect.h == 80);
    /* Right edge of last child must meet inner right edge (10 + 380 = 390) with zero gap */
    TEST_ASSERT(right.rect.x + right.rect.w == 390);
}

static void test_alignment_percentage_and_height_for_width(void) {
    sol_node_t root;
    sol_node_t bar;
    sol_node_t text_node;
    sol_node_t a;
    sol_node_t b;

    sol_node_init(&root);
    root.style.dir = SOL_DIR_COL;
    root.style.cross_align = SOL_CROSS_CENTER;

    /* 50% width bar with SPACE_BETWEEN */
    sol_node_init(&bar);
    bar.style.dir = SOL_DIR_ROW;
    bar.style.width = SOL_PCT(50);
    bar.style.height = SOL_PX(40);
    bar.style.main_align = SOL_MAIN_SPACE_BETWEEN;
    bar.style.cross_align = SOL_CROSS_CENTER;

    sol_node_init(&a);
    a.style.width = SOL_PX(30);
    a.style.height = SOL_PX(20);

    sol_node_init(&b);
    b.style.width = SOL_PX(30);
    b.style.height = SOL_PX(20);

    sol_node_add_child(&bar, &a);
    sol_node_add_child(&bar, &b);

    /* Height-for-width callback node constrained to 100px -> height grows from 20 to 40 */
    sol_node_init(&text_node);
    text_node.style.width = SOL_PX(100);
    text_node.measure = wrap_measure_cb;

    sol_node_add_child(&root, &bar);
    sol_node_add_child(&root, &text_node);

    sol_layout_compute(&root, SOL_RECT(0, 0, 200, 200));

    TEST_ASSERT(sol_rect_equals(bar.rect, SOL_RECT(50, 0, 100, 40)));
    TEST_ASSERT(sol_rect_equals(a.rect, SOL_RECT(50, 10, 30, 20)));
    TEST_ASSERT(sol_rect_equals(b.rect, SOL_RECT(120, 10, 30, 20)));
    TEST_ASSERT(sol_rect_equals(text_node.rect, SOL_RECT(50, 40, 100, 40)));
}

static void test_floating_remove_and_hit_test(void) {
    sol_node_t root;
    sol_node_t bg_btn;
    sol_node_t popup;
    sol_node_t temp_child;

    sol_node_init(&root);
    sol_node_init(&bg_btn);
    bg_btn.style.width = SOL_GROW(1);
    bg_btn.style.height = SOL_GROW(1);

    sol_node_init(&popup);
    popup.style.floating = true;
    popup.style.float_x = 50;
    popup.style.float_y = 50;
    popup.style.width = SOL_PX(100);
    popup.style.height = SOL_PX(60);

    sol_node_init(&temp_child);
    sol_node_add_child(&root, &bg_btn);
    sol_node_add_child(&root, &temp_child);
    sol_node_add_child(&root, &popup);
    sol_node_remove(&temp_child);
    TEST_ASSERT(temp_child.parent == NULL);

    sol_layout_compute(&root, SOL_RECT(0, 0, 300, 300));

    /* Floating popup must win hit-testing over underlying full-screen child */
    TEST_ASSERT(sol_node_hit_test(&root, 75, 75) == &popup);
    TEST_ASSERT(sol_node_hit_test(&root, 10, 10) == &bg_btn);
    TEST_ASSERT(sol_node_hit_test(&root, 500, 500) == NULL);

    /* Hidden popup must be ignored */
    popup.style.hidden = true;
    sol_layout_compute(&root, SOL_RECT(0, 0, 300, 300));
    TEST_ASSERT(sol_node_hit_test(&root, 75, 75) == &bg_btn);
}

int main(void) {
    test_row_grow_gap_and_padding();
    test_alignment_percentage_and_height_for_width();
    test_floating_remove_and_hit_test();

    TEST_REPORT("test_layout");
    return 0;
}

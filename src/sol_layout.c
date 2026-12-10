#include "sol_internal.h"

#define SOL__LAYOUT_MAX_DEPTH 64

sol_layout_style_t sol_layout_style_default(void) {
    sol_layout_style_t st;
    SOL_MEMSET(&st, 0, sizeof(st));
    st.dir = SOL_DIR_COL;
    st.width = SOL_AUTO();
    st.height = SOL_AUTO();
    st.main_align = SOL_MAIN_START;
    st.cross_align = SOL_CROSS_START;
    return st;
}

void sol_node_init(sol_node_t *node) {
    if (node == NULL) {
        return;
    }
    SOL_MEMSET(node, 0, sizeof(*node));
    node->style = sol_layout_style_default();
}

void sol_node_add_child(sol_node_t *parent, sol_node_t *child) {
    if (parent == NULL || child == NULL || parent == child) {
        return;
    }
    if (child->parent != NULL) {
        sol_node_remove(child);
    }

    child->parent = parent;
    child->prev_sibling = parent->last_child;
    child->next_sibling = NULL;

    if (parent->last_child != NULL) {
        parent->last_child->next_sibling = child;
    } else {
        parent->first_child = child;
    }
    parent->last_child = child;
}

void sol_node_remove(sol_node_t *node) {
    sol_node_t *p;
    if (node == NULL || node->parent == NULL) {
        return;
    }
    p = node->parent;

    if (node->prev_sibling != NULL) {
        node->prev_sibling->next_sibling = node->next_sibling;
    } else {
        p->first_child = node->next_sibling;
    }

    if (node->next_sibling != NULL) {
        node->next_sibling->prev_sibling = node->prev_sibling;
    } else {
        p->last_child = node->prev_sibling;
    }

    node->parent = NULL;
    node->prev_sibling = NULL;
    node->next_sibling = NULL;
}

SOL_PRIVATE int32_t sol__clamp_dim(int32_t val, int32_t min_v, int32_t max_v) {
    if (val < 0) {
        val = 0;
    }
    if (min_v > 0 && val < min_v) {
        val = min_v;
    }
    if (max_v > 0 && val > max_v) {
        val = max_v;
    }
    return val;
}

SOL_PRIVATE void sol__layout_measure_pass(sol_node_t *node, int depth) {
    sol_node_t *ch;
    int32_t sum_main = 0;
    int32_t max_cross = 0;
    int32_t flow_count = 0;
    int32_t pad_h;
    int32_t pad_v;
    int32_t cw;
    int32_t ch_val;

    if (node == NULL || node->style.hidden || depth >= SOL__LAYOUT_MAX_DEPTH) {
        return;
    }

    pad_h = node->style.pad.left + node->style.pad.right;
    pad_v = node->style.pad.top + node->style.pad.bottom;
    cw = node->intrinsic_w;
    ch_val = node->intrinsic_h;

    for (ch = node->first_child; ch != NULL; ch = ch->next_sibling) {
        int32_t child_w;
        int32_t child_h;
        if (ch->style.hidden) {
            continue;
        }
        sol__layout_measure_pass(ch, depth + 1);
        if (ch->style.floating) {
            continue;
        }

        child_w = ch->resolved_w;
        child_h = ch->resolved_h;

        if (node->style.dir == SOL_DIR_ROW) {
            sum_main += child_w;
            if (child_h > max_cross) {
                max_cross = child_h;
            }
        } else {
            sum_main += child_h;
            if (child_w > max_cross) {
                max_cross = child_w;
            }
        }
        flow_count++;
    }

    if (flow_count > 1 && node->style.gap > 0) {
        sum_main += (flow_count - 1) * node->style.gap;
    }

    if (node->measure != NULL) {
        int32_t mw = cw;
        int32_t mh = ch_val;
        node->measure(node, 0, 0, &mw, &mh);
        cw = mw;
        ch_val = mh;
    }

    if (node->style.width.kind == SOL_DIM_PX) {
        node->resolved_w = node->style.width.val;
    } else if (flow_count > 0) {
        int32_t inner = (node->style.dir == SOL_DIR_ROW) ? sum_main : max_cross;
        node->resolved_w = SOL_MAX(cw, inner) + pad_h;
    } else {
        node->resolved_w = cw + pad_h;
    }

    if (node->style.height.kind == SOL_DIM_PX) {
        node->resolved_h = node->style.height.val;
    } else if (flow_count > 0) {
        int32_t inner = (node->style.dir == SOL_DIR_COL) ? sum_main : max_cross;
        node->resolved_h = SOL_MAX(ch_val, inner) + pad_v;
    } else {
        node->resolved_h = ch_val + pad_v;
    }

    node->resolved_w = sol__clamp_dim(node->resolved_w, node->style.min_w, node->style.max_w);
    node->resolved_h = sol__clamp_dim(node->resolved_h, node->style.min_h, node->style.max_h);
}

SOL_PRIVATE int32_t sol__resolve_static_dim(sol_dim_t dim, int32_t auto_val, int32_t avail,
                                            int32_t min_v, int32_t max_v) {
    int32_t res = auto_val;
    if (dim.kind == SOL_DIM_PX) {
        res = dim.val;
    } else if (dim.kind == SOL_DIM_PCT) {
        int32_t pct = (dim.val < 0) ? 0 : ((dim.val > 100) ? 100 : dim.val);
        res = (int32_t)(((int64_t)avail * (int64_t)pct) / 100);
    } else if (dim.kind == SOL_DIM_GROW) {
        res = 0;
    }
    return sol__clamp_dim(res, min_v, max_v);
}

SOL_PRIVATE void sol__layout_solve_pass(sol_node_t *node, sol_rect_t assigned_rect, int depth) {
    sol_node_t *ch;
    int32_t pad_l;
    int32_t pad_r;
    int32_t pad_t;
    int32_t pad_b;
    int32_t inner_x;
    int32_t inner_y;
    int32_t inner_w;
    int32_t inner_h;
    bool is_row;
    int32_t main_avail;
    int32_t cross_avail;
    int32_t flow_count = 0;
    int32_t fixed_main = 0;
    int64_t total_grow = 0;
    int32_t gap_total = 0;
    int32_t rem_main = 0;
    const sol_node_t *last_grow_child = NULL;
    int32_t grow_distributed = 0;
    int32_t cursor_main;
    int32_t extra_gap = 0;

    if (node == NULL || node->style.hidden || depth >= SOL__LAYOUT_MAX_DEPTH) {
        return;
    }

    node->rect = assigned_rect;
    node->resolved_w = assigned_rect.w;
    node->resolved_h = assigned_rect.h;

    pad_l = node->style.pad.left;
    pad_r = node->style.pad.right;
    pad_t = node->style.pad.top;
    pad_b = node->style.pad.bottom;

    inner_x = assigned_rect.x + pad_l;
    inner_y = assigned_rect.y + pad_t;
    inner_w = assigned_rect.w - pad_l - pad_r;
    inner_h = assigned_rect.h - pad_t - pad_b;
    if (inner_w < 0) {
        inner_w = 0;
    }
    if (inner_h < 0) {
        inner_h = 0;
    }
    node->content_rect = SOL_RECT(inner_x, inner_y, inner_w, inner_h);

    is_row = (node->style.dir == SOL_DIR_ROW);
    main_avail = is_row ? inner_w : inner_h;
    cross_avail = is_row ? inner_h : inner_w;

    /* Step 1: Resolve non-grow sizes & collect grow weights */
    for (ch = node->first_child; ch != NULL; ch = ch->next_sibling) {
        if (ch->style.hidden) {
            continue;
        }
        if (ch->style.floating) {
            int32_t fw = sol__resolve_static_dim(ch->style.width, ch->resolved_w, inner_w,
                                                 ch->style.min_w, ch->style.max_w);
            int32_t fh = sol__resolve_static_dim(ch->style.height, ch->resolved_h, inner_h,
                                                 ch->style.min_h, ch->style.max_h);
            if (ch->style.width.kind == SOL_DIM_GROW) {
                fw = inner_w;
            }
            if (ch->style.height.kind == SOL_DIM_GROW) {
                fh = inner_h;
            }
            if (ch->measure != NULL && ch->style.height.kind == SOL_DIM_AUTO) {
                int32_t mw = fw;
                int32_t mh = fh;
                ch->measure(ch, fw, fh, &mw, &mh);
                fh = sol__clamp_dim(mh + ch->style.pad.top + ch->style.pad.bottom, ch->style.min_h,
                                    ch->style.max_h);
            }
            sol__layout_solve_pass(ch,
                                   SOL_RECT(assigned_rect.x + ch->style.float_x,
                                            assigned_rect.y + ch->style.float_y, fw, fh),
                                   depth + 1);
            continue;
        }

        {
            sol_dim_t main_dim = is_row ? ch->style.width : ch->style.height;
            sol_dim_t cross_dim = is_row ? ch->style.height : ch->style.width;
            int32_t auto_main = is_row ? ch->resolved_w : ch->resolved_h;
            int32_t auto_cross = is_row ? ch->resolved_h : ch->resolved_w;
            int32_t min_m = is_row ? ch->style.min_w : ch->style.min_h;
            int32_t max_m = is_row ? ch->style.max_w : ch->style.max_h;
            int32_t min_c = is_row ? ch->style.min_h : ch->style.min_w;
            int32_t max_c = is_row ? ch->style.max_h : ch->style.max_w;
            int32_t m_sz;
            int32_t c_sz;

            if (cross_dim.kind == SOL_DIM_GROW ||
                (cross_dim.kind == SOL_DIM_AUTO && node->style.cross_align == SOL_CROSS_STRETCH)) {
                c_sz = sol__clamp_dim(cross_avail, min_c, max_c);
            } else {
                c_sz = sol__resolve_static_dim(cross_dim, auto_cross, cross_avail, min_c, max_c);
            }

            if (main_dim.kind == SOL_DIM_GROW) {
                int32_t w_weight = (main_dim.val > 0) ? main_dim.val : 1;
                m_sz = sol__clamp_dim(0, min_m, max_m);
                total_grow += (int64_t)w_weight;
                last_grow_child = ch;
            } else {
                m_sz = sol__resolve_static_dim(main_dim, auto_main, main_avail, min_m, max_m);
            }

            /* Re-measure height-for-width (e.g., word-wrapped text inside constrained column) */
            if (!is_row && main_dim.kind == SOL_DIM_AUTO && ch->measure != NULL) {
                int32_t mw = c_sz;
                int32_t mh = m_sz;
                ch->measure(ch, c_sz, main_avail, &mw, &mh);
                m_sz = sol__clamp_dim(mh + ch->style.pad.top + ch->style.pad.bottom, min_m, max_m);
            }

            if (is_row) {
                ch->resolved_w = m_sz;
                ch->resolved_h = c_sz;
            } else {
                ch->resolved_w = c_sz;
                ch->resolved_h = m_sz;
            }
            fixed_main += m_sz;
            flow_count++;
        }
    }

    if (flow_count == 0) {
        return;
    }

    if (flow_count > 1 && node->style.gap > 0) {
        gap_total = (flow_count - 1) * node->style.gap;
    }
    rem_main = main_avail - fixed_main - gap_total;

    /* Step 2: Distribute remaining space among SOL_DIM_GROW children */
    if (total_grow > 0 && rem_main > 0) {
        for (ch = node->first_child; ch != NULL; ch = ch->next_sibling) {
            sol_dim_t main_dim;
            if (ch->style.hidden || ch->style.floating) {
                continue;
            }
            main_dim = is_row ? ch->style.width : ch->style.height;
            if (main_dim.kind == SOL_DIM_GROW) {
                int32_t weight = (main_dim.val > 0) ? main_dim.val : 1;
                int32_t min_m = is_row ? ch->style.min_w : ch->style.min_h;
                int32_t max_m = is_row ? ch->style.max_w : ch->style.max_h;
                int32_t share;

                if (ch == last_grow_child) {
                    share = rem_main - grow_distributed;
                } else {
                    share = (int32_t)(((int64_t)rem_main * (int64_t)weight) / total_grow);
                }
                if (share < 0) {
                    share = 0;
                }
                grow_distributed += share;

                if (is_row) {
                    ch->resolved_w = sol__clamp_dim(ch->resolved_w + share, min_m, max_m);
                    if (ch->measure != NULL && ch->style.height.kind == SOL_DIM_AUTO) {
                        int32_t mw = ch->resolved_w;
                        int32_t mh = ch->resolved_h;
                        ch->measure(ch, ch->resolved_w, cross_avail, &mw, &mh);
                        ch->resolved_h =
                            sol__clamp_dim(mh + ch->style.pad.top + ch->style.pad.bottom,
                                           ch->style.min_h, ch->style.max_h);
                    }
                } else {
                    ch->resolved_h = sol__clamp_dim(ch->resolved_h + share, min_m, max_m);
                }
            }
        }
        rem_main = 0;
    }

    /* Step 3: Compute main-axis alignment start & extra spacing */
    cursor_main = is_row ? inner_x : inner_y;
    if (rem_main > 0) {
        switch (node->style.main_align) {
        case SOL_MAIN_CENTER:
            cursor_main += rem_main / 2;
            break;
        case SOL_MAIN_END:
            cursor_main += rem_main;
            break;
        case SOL_MAIN_SPACE_BETWEEN:
            if (flow_count > 1) {
                extra_gap = rem_main / (flow_count - 1);
            }
            break;
        case SOL_MAIN_SPACE_AROUND:
            extra_gap = rem_main / flow_count;
            cursor_main += extra_gap / 2;
            break;
        default:
            break;
        }
    }

    /* Step 4: Final child rects & recursive descent */
    for (ch = node->first_child; ch != NULL; ch = ch->next_sibling) {
        int32_t cw;
        int32_t ch_val;
        int32_t cx;
        int32_t cy;
        int32_t cross_pos;
        int32_t cross_sz;

        if (ch->style.hidden || ch->style.floating) {
            continue;
        }

        cw = ch->resolved_w;
        ch_val = ch->resolved_h;
        cross_sz = is_row ? ch_val : cw;
        cross_pos = is_row ? inner_y : inner_x;

        if (node->style.cross_align == SOL_CROSS_CENTER) {
            cross_pos += (cross_avail - cross_sz) / 2;
        } else if (node->style.cross_align == SOL_CROSS_END) {
            cross_pos += cross_avail - cross_sz;
        }

        if (is_row) {
            cx = cursor_main;
            cy = cross_pos;
            cursor_main += cw + node->style.gap + extra_gap;
        } else {
            cx = cross_pos;
            cy = cursor_main;
            cursor_main += ch_val + node->style.gap + extra_gap;
        }

        sol__layout_solve_pass(ch, SOL_RECT(cx, cy, cw, ch_val), depth + 1);
    }
}

void sol_layout_compute(sol_node_t *root, sol_rect_t bounds) {
    if (root == NULL || root->style.hidden) {
        return;
    }
    sol__layout_measure_pass(root, 0);
    sol__layout_solve_pass(root, bounds, 0);
}

SOL_PRIVATE sol_node_t *sol__hit_test_rec(sol_node_t *node, int32_t x, int32_t y, int depth) {
    sol_node_t *ch;

    if (node == NULL || node->style.hidden || depth >= SOL__LAYOUT_MAX_DEPTH) {
        return NULL;
    }

    /* Check floating children first (drawn on top, reverse sibling order) */
    for (ch = node->last_child; ch != NULL; ch = ch->prev_sibling) {
        if (ch->style.floating && !ch->style.hidden) {
            sol_node_t *hit = sol__hit_test_rec(ch, x, y, depth + 1);
            if (hit != NULL) {
                return hit;
            }
        }
    }

    /* Check regular flow children in reverse sibling order */
    for (ch = node->last_child; ch != NULL; ch = ch->prev_sibling) {
        if (!ch->style.floating && !ch->style.hidden) {
            sol_node_t *hit = sol__hit_test_rec(ch, x, y, depth + 1);
            if (hit != NULL) {
                return hit;
            }
        }
    }

    if (sol_rect_contains_point(node->rect, x, y)) {
        return node;
    }
    return NULL;
}

sol_node_t *sol_node_hit_test(sol_node_t *root, int32_t x, int32_t y) {
    return sol__hit_test_rec(root, x, y, 0);
}

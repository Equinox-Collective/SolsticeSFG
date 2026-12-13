/*
 * SolsticeSFG - Shared Linux & FreeBSD evdev Input Helper
 * Supports keyboards, relative mice, scroll wheels, and absolute tablets (QEMU/VM).
 * SPDX-License-Identifier: Zlib OR MIT
 */

#ifndef SOL_LINUX_EVDEV_H
#define SOL_LINUX_EVDEV_H

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#if defined(__FreeBSD__)
    #include <dev/evdev/input.h>
#else
    #include <linux/input.h>
#endif

#include "../sol_backend.h"

#define SOL__EVDEV_MAX_FDS 16
#define SOL__EVDEV_Q_CAP 256
#define SOL__EVDEV_NLONGS(x) ((((x) - 1) / (8u * sizeof(unsigned long))) + 1u)
#define SOL__EVDEV_TEST_BIT(b, arr)                                                                \
    (((arr)[(b) / (8u * sizeof(unsigned long))] >> ((b) % (8u * sizeof(unsigned long)))) & 1UL)

typedef struct sol_evdev_dev {
    int fd;
    bool has_abs_x;
    bool has_abs_y;
    int32_t abs_min_x;
    int32_t abs_max_x;
    int32_t abs_min_y;
    int32_t abs_max_y;
} sol_evdev_dev_t;

typedef struct sol_evdev_ctx {
    sol_evdev_dev_t devs[SOL__EVDEV_MAX_FDS];
    int32_t dev_count;
    int32_t screen_w;
    int32_t screen_h;
    int32_t mouse_x;
    int32_t mouse_y;
    uint32_t mods;
    bool caps_lock;

    sol_event_t queue[SOL__EVDEV_Q_CAP];
    uint32_t q_head;
    uint32_t q_tail;
} sol_evdev_ctx_t;

static void sol__evdev_push(sol_evdev_ctx_t *ctx, const sol_event_t *ev) {
    uint32_t nxt = (ctx->q_tail + 1u) % SOL__EVDEV_Q_CAP;
    if (nxt == ctx->q_head) {
        return;
    }
    ctx->queue[ctx->q_tail] = *ev;
    ctx->q_tail = nxt;
}

static sol_key_t sol__evdev_map_key(uint16_t code, char *out_ch, bool shift, bool caps) {
    static const char k_num_norm[10] = {'1', '2', '3', '4', '5', '6', '7', '8', '9', '0'};
    static const char k_num_sh[10] = {'!', '@', '#', '$', '%', '^', '&', '*', '(', ')'};
    static const sol_key_t k_num_keys[10] = {SOL_KEY_1, SOL_KEY_2, SOL_KEY_3, SOL_KEY_4, SOL_KEY_5,
                                             SOL_KEY_6, SOL_KEY_7, SOL_KEY_8, SOL_KEY_9, SOL_KEY_0};
    static const char k_row1[] = "qwertyuiop";
    static const sol_key_t k_row1_k[] = {SOL_KEY_Q, SOL_KEY_W, SOL_KEY_E, SOL_KEY_R, SOL_KEY_T,
                                         SOL_KEY_Y, SOL_KEY_U, SOL_KEY_I, SOL_KEY_O, SOL_KEY_P};
    static const char k_row2[] = "asdfghjkl";
    static const sol_key_t k_row2_k[] = {SOL_KEY_A, SOL_KEY_S, SOL_KEY_D, SOL_KEY_F, SOL_KEY_G,
                                         SOL_KEY_H, SOL_KEY_J, SOL_KEY_K, SOL_KEY_L};
    static const char k_row3[] = "zxcvbnm";
    static const sol_key_t k_row3_k[] = {SOL_KEY_Z, SOL_KEY_X, SOL_KEY_C, SOL_KEY_V,
                                         SOL_KEY_B, SOL_KEY_N, SOL_KEY_M};
    bool upper = shift ^ caps;
    *out_ch = '\0';

    if (code >= KEY_1 && code <= KEY_0) {
        int idx = (int)(code - KEY_1);
        *out_ch = shift ? k_num_sh[idx] : k_num_norm[idx];
        return k_num_keys[idx];
    }
    if (code >= KEY_Q && code <= KEY_P) {
        int idx = (int)(code - KEY_Q);
        char c = k_row1[idx];
        *out_ch = upper ? (char)(c - 'a' + 'A') : c;
        return k_row1_k[idx];
    }
    if (code >= KEY_A && code <= KEY_L) {
        int idx = (int)(code - KEY_A);
        char c = k_row2[idx];
        *out_ch = upper ? (char)(c - 'a' + 'A') : c;
        return k_row2_k[idx];
    }
    if (code >= KEY_Z && code <= KEY_M) {
        int idx = (int)(code - KEY_Z);
        char c = k_row3[idx];
        *out_ch = upper ? (char)(c - 'a' + 'A') : c;
        return k_row3_k[idx];
    }
    if (code >= KEY_F1 && code <= KEY_F10) {
        return (sol_key_t)(SOL_KEY_F1 + (code - KEY_F1));
    }

    switch (code) {
    case KEY_F11:
        return SOL_KEY_F11;
    case KEY_F12:
        return SOL_KEY_F12;
    case KEY_SPACE:
        *out_ch = ' ';
        return SOL_KEY_SPACE;
    case KEY_BACKSPACE:
        return SOL_KEY_BACKSPACE;
    case KEY_DELETE:
        return SOL_KEY_DELETE;
    case KEY_ENTER:
    case KEY_KPENTER:
        return SOL_KEY_ENTER;
    case KEY_TAB:
        return SOL_KEY_TAB;
    case KEY_ESC:
        return SOL_KEY_ESCAPE;
    case KEY_LEFT:
        return SOL_KEY_LEFT;
    case KEY_RIGHT:
        return SOL_KEY_RIGHT;
    case KEY_UP:
        return SOL_KEY_UP;
    case KEY_DOWN:
        return SOL_KEY_DOWN;
    case KEY_HOME:
        return SOL_KEY_HOME;
    case KEY_END:
        return SOL_KEY_END;
    case KEY_PAGEUP:
        return SOL_KEY_PAGE_UP;
    case KEY_PAGEDOWN:
        return SOL_KEY_PAGE_DOWN;
    case KEY_MINUS:
        *out_ch = shift ? '_' : '-';
        return SOL_KEY_MINUS;
    case KEY_EQUAL:
        *out_ch = shift ? '+' : '=';
        return SOL_KEY_EQUAL;
    case KEY_LEFTBRACE:
        *out_ch = shift ? '{' : '[';
        return SOL_KEY_LBRACKET;
    case KEY_RIGHTBRACE:
        *out_ch = shift ? '}' : ']';
        return SOL_KEY_RBRACKET;
    case KEY_SEMICOLON:
        *out_ch = shift ? ':' : ';';
        return SOL_KEY_NONE;
    case KEY_APOSTROPHE:
        *out_ch = shift ? '"' : '\'';
        return SOL_KEY_NONE;
    case KEY_GRAVE:
        *out_ch = shift ? '~' : '`';
        return SOL_KEY_NONE;
    case KEY_BACKSLASH:
        *out_ch = shift ? '|' : '\\';
        return SOL_KEY_NONE;
    case KEY_COMMA:
        *out_ch = shift ? '<' : ',';
        return SOL_KEY_COMMA;
    case KEY_DOT:
        *out_ch = shift ? '>' : '.';
        return SOL_KEY_PERIOD;
    case KEY_SLASH:
        *out_ch = shift ? '?' : '/';
        return SOL_KEY_SLASH;
    default:
        return SOL_KEY_NONE;
    }
}

static void sol_evdev_init(sol_evdev_ctx_t *ctx, int32_t screen_w, int32_t screen_h) {
    DIR *dp;
    struct dirent *ent;

    memset(ctx, 0, sizeof(*ctx));
    ctx->screen_w = (screen_w > 0) ? screen_w : 800;
    ctx->screen_h = (screen_h > 0) ? screen_h : 600;
    ctx->mouse_x = ctx->screen_w / 2;
    ctx->mouse_y = ctx->screen_h / 2;

    dp = opendir("/dev/input");
    if (dp == NULL) {
        return;
    }

    while ((ent = readdir(dp)) != NULL && ctx->dev_count < SOL__EVDEV_MAX_FDS) {
        char path[300];
        int fd;
        unsigned long ev_bits[SOL__EVDEV_NLONGS(EV_MAX)];
        sol_evdev_dev_t *d;

        if (strncmp(ent->d_name, "event", 5) != 0) {
            continue;
        }
        snprintf(path, sizeof(path), "/dev/input/%.255s", ent->d_name);
        fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            continue;
        }

        memset(ev_bits, 0, sizeof(ev_bits));
        if (ioctl(fd, EVIOCGBIT(0, sizeof(ev_bits)), ev_bits) < 0) {
            close(fd);
            continue;
        }
        if (!SOL__EVDEV_TEST_BIT(EV_KEY, ev_bits) && !SOL__EVDEV_TEST_BIT(EV_REL, ev_bits) &&
            !SOL__EVDEV_TEST_BIT(EV_ABS, ev_bits)) {
            close(fd);
            continue;
        }

        d = &ctx->devs[ctx->dev_count++];
        memset(d, 0, sizeof(*d));
        d->fd = fd;

        if (SOL__EVDEV_TEST_BIT(EV_ABS, ev_bits)) {
            struct input_absinfo ai;
            if (ioctl(fd, EVIOCGABS(ABS_X), &ai) >= 0 && ai.maximum > ai.minimum) {
                d->has_abs_x = true;
                d->abs_min_x = ai.minimum;
                d->abs_max_x = ai.maximum;
            }
            if (ioctl(fd, EVIOCGABS(ABS_Y), &ai) >= 0 && ai.maximum > ai.minimum) {
                d->has_abs_y = true;
                d->abs_min_y = ai.minimum;
                d->abs_max_y = ai.maximum;
            }
        }
    }
    closedir(dp);
}

static void sol_evdev_shutdown(sol_evdev_ctx_t *ctx) {
    int32_t i;
    if (ctx == NULL) {
        return;
    }
    for (i = 0; i < ctx->dev_count; ++i) {
        if (ctx->devs[i].fd >= 0) {
            close(ctx->devs[i].fd);
            ctx->devs[i].fd = -1;
        }
    }
    ctx->dev_count = 0;
}

static void sol_evdev_drain(sol_evdev_ctx_t *ctx) {
    int32_t i;
    for (i = 0; i < ctx->dev_count; ++i) {
        sol_evdev_dev_t *d = &ctx->devs[i];
        struct input_event ie[32];
        ssize_t rd;
        bool moved = false;

        if (d->fd < 0) {
            continue;
        }

        while ((rd = read(d->fd, ie, sizeof(ie))) > 0) {
            size_t count = (size_t)rd / sizeof(struct input_event);
            size_t k;

            for (k = 0u; k < count; ++k) {
                struct input_event *e = &ie[k];
                if (e->type == EV_REL) {
                    if (e->code == REL_X) {
                        ctx->mouse_x += (int32_t)e->value;
                        moved = true;
                    } else if (e->code == REL_Y) {
                        ctx->mouse_y += (int32_t)e->value;
                        moved = true;
                    } else if (e->code == REL_WHEEL && e->value != 0) {
                        sol_event_t ev;
                        memset(&ev, 0, sizeof(ev));
                        ev.type = SOL_EVENT_MOUSE_WHEEL;
                        ev.x = ctx->mouse_x;
                        ev.y = ctx->mouse_y;
                        ev.wheel_delta = (e->value > 0) ? 1 : -1;
                        sol__evdev_push(ctx, &ev);
                    }
                } else if (e->type == EV_ABS) {
                    if (e->code == ABS_X && d->has_abs_x) {
                        int64_t span = (int64_t)d->abs_max_x - (int64_t)d->abs_min_x;
                        ctx->mouse_x = (int32_t)((((int64_t)e->value - d->abs_min_x) *
                                                  (int64_t)(ctx->screen_w - 1)) /
                                                 span);
                        moved = true;
                    } else if (e->code == ABS_Y && d->has_abs_y) {
                        int64_t span = (int64_t)d->abs_max_y - (int64_t)d->abs_min_y;
                        ctx->mouse_y = (int32_t)((((int64_t)e->value - d->abs_min_y) *
                                                  (int64_t)(ctx->screen_h - 1)) /
                                                 span);
                        moved = true;
                    }
                } else if (e->type == EV_SYN && moved) {
                    sol_event_t ev;
                    if (ctx->mouse_x < 0) {
                        ctx->mouse_x = 0;
                    } else if (ctx->mouse_x >= ctx->screen_w) {
                        ctx->mouse_x = ctx->screen_w - 1;
                    }
                    if (ctx->mouse_y < 0) {
                        ctx->mouse_y = 0;
                    } else if (ctx->mouse_y >= ctx->screen_h) {
                        ctx->mouse_y = ctx->screen_h - 1;
                    }
                    memset(&ev, 0, sizeof(ev));
                    ev.type = SOL_EVENT_MOUSE_MOVE;
                    ev.x = ctx->mouse_x;
                    ev.y = ctx->mouse_y;
                    sol__evdev_push(ctx, &ev);
                    moved = false;
                } else if (e->type == EV_KEY) {
                    if (e->code == BTN_LEFT || e->code == BTN_RIGHT || e->code == BTN_MIDDLE) {
                        if (e->value == 0 || e->value == 1) {
                            sol_event_t ev;
                            memset(&ev, 0, sizeof(ev));
                            ev.type = (e->value == 1) ? SOL_EVENT_MOUSE_DOWN : SOL_EVENT_MOUSE_UP;
                            ev.x = ctx->mouse_x;
                            ev.y = ctx->mouse_y;
                            ev.button =
                                (e->code == BTN_LEFT)
                                    ? SOL_MOUSE_LEFT
                                    : ((e->code == BTN_RIGHT) ? SOL_MOUSE_RIGHT : SOL_MOUSE_MIDDLE);
                            sol__evdev_push(ctx, &ev);
                        }
                    } else {
                        if (e->code == KEY_LEFTSHIFT || e->code == KEY_RIGHTSHIFT) {
                            if (e->value != 0) {
                                ctx->mods |= SOL_MOD_SHIFT;
                            } else {
                                ctx->mods &= ~SOL_MOD_SHIFT;
                            }
                        } else if (e->code == KEY_LEFTCTRL || e->code == KEY_RIGHTCTRL) {
                            if (e->value != 0) {
                                ctx->mods |= SOL_MOD_CTRL;
                            } else {
                                ctx->mods &= ~SOL_MOD_CTRL;
                            }
                        } else if (e->code == KEY_LEFTALT || e->code == KEY_RIGHTALT) {
                            if (e->value != 0) {
                                ctx->mods |= SOL_MOD_ALT;
                            } else {
                                ctx->mods &= ~SOL_MOD_ALT;
                            }
                        } else if (e->code == KEY_CAPSLOCK && e->value == 1) {
                            ctx->caps_lock = !ctx->caps_lock;
                        } else {
                            char ch = '\0';
                            sol_key_t sk = sol__evdev_map_key(
                                e->code, &ch, (ctx->mods & SOL_MOD_SHIFT) != 0u, ctx->caps_lock);
                            sol_event_t ev;
                            memset(&ev, 0, sizeof(ev));
                            ev.type = (e->value == 0) ? SOL_EVENT_KEY_UP : SOL_EVENT_KEY_DOWN;
                            ev.keycode = (uint32_t)e->code;
                            ev.key = sk;
                            ev.mods = ctx->mods;
                            sol__evdev_push(ctx, &ev);

                            if (e->value != 0 && ch != '\0' && (ctx->mods & SOL_MOD_CTRL) == 0u) {
                                sol_event_t tev;
                                memset(&tev, 0, sizeof(tev));
                                tev.type = SOL_EVENT_TEXT_INPUT;
                                tev.text_utf8[0] = ch;
                                tev.text_len = 1u;
                                sol__evdev_push(ctx, &tev);
                            }
                        }
                    }
                }
            }
        }
    }
}

static bool sol_evdev_pop(sol_evdev_ctx_t *ctx, sol_event_t *out_ev) {
    if (ctx->q_head == ctx->q_tail) {
        sol_evdev_drain(ctx);
    }
    if (ctx->q_head == ctx->q_tail) {
        return false;
    }
    *out_ev = ctx->queue[ctx->q_head];
    ctx->q_head = (ctx->q_head + 1u) % SOL__EVDEV_Q_CAP;
    return true;
}

static uint64_t sol_posix_time_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0u;
    }
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void sol_posix_sleep_ms(uint32_t ms) {
    struct timespec req;
    req.tv_sec = (time_t)(ms / 1000u);
    req.tv_nsec = (long)((ms % 1000u) * 1000000u);
    while (nanosleep(&req, &req) == -1 && errno == EINTR) {
    }
}

#endif /* SOL_LINUX_EVDEV_H */

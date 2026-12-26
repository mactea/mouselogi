// 单击、长按、双击、组合键、按住移动和滚轮累计。不接触任何设备，便于测试。
#pragma once
#include "config.h"

#define HOLD_TIME 0.5
#define DOUBLE_TIME 0.3
enum { DISTANCE = 80 };  // 鼠标原始位移单位，常见 1000 DPI 鼠标约 2 毫米。

typedef struct { long x, y; } Point;
typedef struct {
    bool used, second, handled;
    int source, button, native;  // native 是鼠标原来的按键代码，没有时为 0。
    double start, due;
    Point origin;
    Shortcut bindings[ACTIONS];
} Press;

typedef struct {
    Press pending[32];
    struct { int source; uint8_t down; bool paired; } sides[16];
    void (*send)(const Shortcut *);
    void (*native)(int source, int code);
} Gestures;

static int direction(Point a, Point b)
{
    long x = b.x - a.x, y = b.y - a.y;
    if (labs(x) < DISTANCE && labs(y) < DISTANCE) return TAP;
    return labs(x) > labs(y) ? (x < 0 ? LEFT : RIGHT) : (y < 0 ? UP : DOWN);
}

static int wheel_steps(int *partial, int delta)
{
    if ((delta > 0 && *partial < 0) || (delta < 0 && *partial > 0)) *partial = 0;
    *partial += delta;
    int count = abs(*partial / 120);
    *partial %= 120;
    return count;
}

// source 为 0 时清除全部。
static void gestures_clear(Gestures *g, int source)
{
    for (int i = 0; i < COUNT(g->pending); ++i)
        if (!source || g->pending[i].source == source) g->pending[i].used = false;
    for (int i = 0; i < COUNT(g->sides); ++i)
        if (!source || g->sides[i].source == source) memset(&g->sides[i], 0, sizeof g->sides[i]);
}

static Press *find_press(Gestures *g, int source, int button)
{
    for (int i = 0; i < COUNT(g->pending); ++i)
        if (g->pending[i].used && g->pending[i].source == source && g->pending[i].button == button)
            return &g->pending[i];
    return NULL;
}

static int find_side(Gestures *g, int source)
{
    int empty = -1;
    for (int i = 0; i < COUNT(g->sides); ++i) {
        if (g->sides[i].source == source) return i;
        if (!g->sides[i].source && empty < 0) empty = i;
    }
    return empty;
}

static void tap(Gestures *g, const Press *press)
{
    if (press->bindings[TAP].kind) g->send(&press->bindings[TAP]);
    else if (press->native) g->native(press->source, press->native);
}

// 返回 true 表示按键已接管，不再把原始按键交给系统。pair 为空表示没有设置组合键。
static bool gesture_down(Gestures *g, int source, int button, bool bound, const Shortcut bindings[ACTIONS],
                         const Shortcut *pair, double now, Point at, int native)
{
    int side = pair ? find_side(g, source) : -1;
    if (side >= 0) {
        g->sides[side].source = source;
        g->sides[side].down |= (uint8_t)(1 << button);
        if (g->sides[side].down == 3) {
            Press *other = find_press(g, source, X1 + X2 - button);
            if (other) other->used = false;
            g->sides[side].paired = true;
            g->send(pair);
            return true;
        }
    }
    if (!bound && !pair) return false;
    bool delayed = pair != NULL;
    for (int i = HOLD; i < ACTIONS; ++i) delayed |= bindings[i].kind != OFF;
    if (!delayed) {
        g->send(&bindings[TAP]);
        return true;
    }
    Press *press = find_press(g, source, button);
    bool second = press && press->due > 0 && now <= press->due;
    if (press && press->due > 0 && !second) tap(g, press);
    for (int i = 0; !press && i < COUNT(g->pending); ++i) if (!g->pending[i].used) press = &g->pending[i];
    if (!press) return false;
    *press = (Press){.used = true, .second = second, .source = source, .button = button, .native = native,
                     .start = now, .origin = at};
    memcpy(press->bindings, bindings, sizeof press->bindings);
    return true;
}

static void gesture_up(Gestures *g, int source, int button, double now, Point at)
{
    for (int i = 0; button <= X2 && i < COUNT(g->sides); ++i)
        if (g->sides[i].source == source) {
            bool paired = g->sides[i].paired;
            g->sides[i].down &= (uint8_t)~(1 << button);
            if (!g->sides[i].down) memset(&g->sides[i], 0, sizeof g->sides[i]);
            if (paired) return;
        }
    Press *press = find_press(g, source, button);
    if (!press || press->due > 0) return;
    // 先释放记录再发送，发送过程不会看到半途状态。
    Press done = *press;
    press->used = false;
    if (done.handled) return;
    int move = direction(done.origin, at);
    if (move != TAP && done.bindings[move].kind) g->send(&done.bindings[move]);
    else if (now - done.start >= HOLD_TIME && done.bindings[HOLD].kind) g->send(&done.bindings[HOLD]);
    else if (done.second && done.bindings[DOUBLE].kind) g->send(&done.bindings[DOUBLE]);
    else if (done.bindings[DOUBLE].kind) {
        press->used = true;
        press->due = now + DOUBLE_TIME;
    } else tap(g, &done);
}

// 处理到期的长按和双击等待，返回下一次需要检查的时间，没有时返回 0。
static double gestures_tick(Gestures *g, double now, Point at)
{
    double next = 0;
    for (int i = 0; i < COUNT(g->pending); ++i) {
        Press *press = &g->pending[i];
        if (!press->used) continue;
        double due = press->due;
        if (due > 0 && now >= due) {
            press->used = false;
            tap(g, press);
            continue;
        }
        if (due <= 0 && press->bindings[HOLD].kind && !press->handled) {
            due = press->start + HOLD_TIME;
            if (now >= due) {
                int move = direction(press->origin, at);
                if (move == TAP || !press->bindings[move].kind) {
                    press->handled = true;
                    g->send(&press->bindings[HOLD]);
                }
                continue;
            }
        }
        if (due > 0 && (next <= 0 || due < next)) next = due;
    }
    return next;
}

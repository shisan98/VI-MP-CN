#include <cstdio>

#include "keyheld.h"

static int g_fail = 0;

static void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_fail;
    }
}

int main() {
    using keyheld::down;
    using keyheld::steady;
    bool stale = false;
    check(!down(false, true, stale) && !stale, "nothing held: nothing");
    check(down(true, true, stale), "pressed in the game: down");
    check(!down(false, true, stale), "released: up");

    check(!down(true, false, stale) && stale, "pressed while the chat has the keyboard: not down");
    check(!down(true, true, stale), "still held after the chat closed: not a new press");
    check(!down(false, true, stale) && !stale, "released: forgotten");
    check(down(true, true, stale), "pressed again in the game: down");

    check(!down(true, false, stale), "held when the console opens: up");
    check(!down(true, true, stale), "still held when it closes: stays up");
    check(!down(false, false, stale) && stale, "released while away: not known, the host shows every key up then");
    check(!down(false, true, stale) && down(true, true, stale), "back in the game, released, pressed: down");

    check(!down(false, false, stale), "a page has the keyboard: every key reads up");
    check(!down(true, true, stale), "the Escape that closed it still held: not a new press");
    check(!down(false, true, stale) && !stale, "released: forgotten");
    check(down(true, true, stale), "pressed again: down");

    bool was = false;
    check(!steady(true, was), "keyboard back: not yet, the game's block lasts one more frame");
    check(steady(true, was), "the frame after: back");
    check(!steady(false, was) && !steady(true, was), "taken for one frame: away one more");
    check(steady(true, was), "then back");

    keyheld::Movement input;
    const int w = keyheld::movementIndex('W'), a = keyheld::movementIndex('A');
    const unsigned mask = 1u << w;
    check(w >= 0 && a >= 0 && keyheld::movementIndex('T') < 0 && keyheld::movementIndex(-1) < 0,
          "only supported movement keys");
    input.sample(mask, 100);
    input.event('W', true, false, 110);
    input.event('W', true, true, 116);
    input.event('W', false, false, 134);
    input.event('A', true, false, 140);
    input.event('A', false, false, 150);
    auto frame = input.sample(mask | (1u << a), 200);
    check(!frame[w].held && frame[w].tapMs == 24, "a whole tap between polls, ignoring repeats");
    check(!frame[a].held && frame[a].tapMs == 0, "an unbound movement key is not buffered");
    check(input.sample(mask, 300)[w].tapMs == 0, "a tap is not carried into the next frame");

    input.event('W', true, false, 315);
    auto pressed = keyheld::motion(input.sample(mask, 320)[w], false, false, false);
    check(pressed.held && !pressed.tapMs, "new press after the page closed, while keyboard polling is still blocked");
    input.event('W', true, true, 332);
    pressed = keyheld::motion(input.sample(mask, 350)[w], pressed.held, false, true);
    check(pressed.held && !pressed.tapMs, "the same key stays down across stale polls");
    input.event('W', false, false, 370);
    pressed = keyheld::motion(input.sample(mask, 400)[w], pressed.held, false, false);
    check(!pressed.held && !pressed.tapMs, "release after a sampled press does not move again");
    check(!keyheld::motion({}, false, false, true).held, "stale key from a menu cannot start a movement");
    check(keyheld::motion({}, false, true, true).held, "raw mapping works even without window messages");

    input.event('W', true, false, 430);
    input.event('W', false, false, 440);
    input.clear(450);
    input.event('W', true, false, 442);
    input.event('W', true, true, 455);
    input.event('W', false, false, 460);
    frame = input.sample(mask, 470);
    check(!frame[w].held && !frame[w].tapMs, "focus change drops taps, late down messages and auto-repeat");
    input.event('W', true, false, 480);
    check(!input.sample(0, 500)[w].held, "loss of focus clears pending presses");
    input.event('W', true, false, 530);
    input.event('W', false, false, 540);
    check(input.sample(mask, 560)[w].tapMs == 0, "no taps from chat or console");
    input.event('W', true, false, 570);
    input.event('W', false, false, 570);
    input.event('W', true, false, 591);
    input.event('W', false, false, 604);
    check(input.sample(mask, 610)[w].tapMs == 14, "multiple taps and a sub-millisecond press");
    input.event('W', true, false, 621);
    input.event('W', false, false, 800);
    check(input.sample(mask, 831)[w].tapMs == 100, "cap after a stall");
    input.clear(0xfffffff0u);
    input.event('W', true, false, 0xfffffff8u);
    input.event('W', false, false, 8);
    check(input.sample(mask, 15)[w].tapMs == 16, "window message clock wraps");

    std::printf(g_fail ? "%d FAILED\n" : "all ok\n", g_fail);
    return g_fail ? 1 : 0;
}

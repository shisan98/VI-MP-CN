#pragma once
// DevTools' "Select an element to inspect it" for the pages in the game. A page gets the mouse from the game, and only
// while it has the cursor: with DevTools in front, or over a HUD that never takes the cursor, nothing would be picked.
// So while DevTools is open the helper follows Windows' cursor over the game's window itself, as long as the game is
// not the program in use; playing with DevTools open gives the pages nothing. This is the part with no Windows in it.

struct InspectPointer {
    struct In {
        bool over = false;   // the cursor is on the game's window, with nothing in front of it there
        bool front = false;  // the game is the program in use
        bool left = false;   // the left button is down
    };
    struct Out {
        bool move = false, down = false, up = false, leave = false;
    };

    Out step(const In& in) {
        Out out;
        const bool pressed = in.left && !left_;
        left_ = in.left;
        if (held_) {
            out.move = in.over;
            out.up = !in.left;
            held_ = in.left;
        } else if (in.over && (!in.front || (following_ && pressed))) {
            // The click on the game also brings it to the front: it is still the one that picks.
            following_ = out.move = true;
            held_ = out.down = pressed;
        } else if (following_) {
            following_ = false;
            out.leave = true;
        }
        return out;
    }

private:
    bool following_ = false, held_ = false, left_ = false;
};

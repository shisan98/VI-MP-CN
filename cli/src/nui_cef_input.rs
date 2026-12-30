//! Convert the game window's VNIN v1 events to CEF's Windows OSR input API.
//! v1 carries committed UTF-16 WM_CHAR, not full IME composition or keyboard layout state.
//! The bridge's legacy CEF click API has no fourth/fifth mouse buttons; do not alias them.

use super::cef;
use crate::nui_surface::{
    InputEvent, EV_BUTTON_DOWN, EV_BUTTON_UP, EV_CHAR, EV_KEY_DOWN, EV_KEY_UP, EV_MOVE, EV_WHEEL,
    MOD_ALT, MOD_CTRL, MOD_META, MOD_SHIFT,
};

// From experiments/nui-cef/cef_host.h and pinned CEF's include/internal/cef_types_input.h.
const MOUSE_MOVE: i32 = 0;
const MOUSE_DOWN: i32 = 2;
const MOUSE_UP: i32 = 3;
const MOUSE_WHEEL: i32 = 4;
const KEY_DOWN: i32 = 5;
const KEY_UP: i32 = 6;
const KEY_CHAR: i32 = 7;

const SHIFT: u32 = 1 << 1;
const CTRL: u32 = 1 << 2;
const ALT: u32 = 1 << 3;
const LEFT_MOUSE: u32 = 1 << 4;
const MIDDLE_MOUSE: u32 = 1 << 5;
const RIGHT_MOUSE: u32 = 1 << 6;
const META: u32 = 1 << 7;
const KEYPAD: u32 = 1 << 9;
const IS_LEFT: u32 = 1 << 10;
const IS_RIGHT: u32 = 1 << 11;
const IS_REPEAT: u32 = 1 << 13;

const DOUBLE_CLICK_SLOP_PX: u32 = 4;

#[derive(Debug, Clone, Copy)]
struct Press {
    button: u32,
    x: i32,
    y: i32,
    ms: u64,
    count: i32,
}

#[derive(Debug, Default)]
pub(super) struct CefInput {
    last: Option<Press>,
    releases: [Option<i32>; 3],
}

fn modifiers(bits: u16) -> u32 {
    let mut result = 0;
    for (source, target) in [
        (MOD_SHIFT, SHIFT), (MOD_CTRL, CTRL), (MOD_ALT, ALT), (MOD_META, META),
        (1 << 8, LEFT_MOUSE), (1 << 9, RIGHT_MOUSE), (1 << 10, MIDDLE_MOUSE),
    ] {
        if bits & source != 0 {
            result |= target;
        }
    }
    result
}

fn key_location(vk: u32, scan: u32, extended: bool) -> u32 {
    match vk {
        0x10 => if scan == 0x36 { IS_RIGHT } else { IS_LEFT }, // VK_SHIFT
        0x11 | 0x12 => if extended { IS_RIGHT } else { IS_LEFT }, // VK_CONTROL / VK_MENU
        0x5b | 0xa0 | 0xa2 | 0xa4 => IS_LEFT,
        0x5c | 0xa1 | 0xa3 | 0xa5 => IS_RIGHT,
        0x60..=0x6f | 0x90 => KEYPAD, // VK_NUMPAD0..DIVIDE, VK_NUMLOCK
        0x0d if extended => KEYPAD, // Numpad Enter
        0x0c | 0x21..=0x28 | 0x2d | 0x2e if !extended => KEYPAD, // Num Lock off
        _ => 0,
    }
}

impl CefInput {
    pub(super) fn translate(
        &mut self, event: InputEvent, scale: f64, now_ms: u64, double_click_ms: u64,
    ) -> Option<cef::Input> {
        let mut out = cef::Input {
            kind: 0, x: 0, y: 0, a: 0, b: 0, modifiers: modifiers(event.mods), system_key: 0,
        };
        match event.kind {
            EV_KEY_DOWN | EV_KEY_UP => {
                let vk = event.a & 0xff;
                let scan = (event.a >> 8) & 0xff;
                let extended = (event.a >> 16) & 1;
                let down = event.kind == EV_KEY_DOWN;
                let previously_down = !down || (event.a >> 17) & 1 != 0;
                // The ring predates this backend and lacks the exact WM_SYSKEY variant/Alt context.
                // Alt and F10 are system keys in a focused Win32 game. The game itself keeps Alt+F4.
                let alt_key = matches!(vk, 0x12 | 0xa4 | 0xa5);
                let alt_context = event.mods & MOD_ALT != 0 || (alt_key && !down);
                let native = 1 | (scan << 16) | (extended << 24) | (u32::from(alt_context) << 29)
                    | (u32::from(previously_down) << 30) | (u32::from(!down) << 31);
                out.kind = if down { KEY_DOWN } else { KEY_UP };
                out.a = vk as i32;
                out.b = native as i32;
                out.system_key = i32::from(alt_context || alt_key || vk == 0x79 /* VK_F10 */);
                out.modifiers |= key_location(vk, scan, extended != 0);
                if down && previously_down {
                    out.modifiers |= IS_REPEAT;
                }
                return Some(out);
            }
            EV_CHAR => {
                let unit = event.a & 0xffff;
                // Win32 and the CEF bridge accept one UTF-16 code unit per CHAR. Forward both
                // halves of a surrogate pair in order, exactly as each WM_CHAR arrived from the game.
                if (unit < 0x20 && unit != 0x0d) || unit == 0x7f {
                    return None; // raw key events own controls other than Enter (keypress)
                }
                out.kind = KEY_CHAR;
                out.a = unit as i32;
                out.b = 1; // WM_CHAR's repeat count defaults to 1; v1 carries no original lParam.
                return Some(out);
            }
            _ => {}
        }
        let scale = if scale.is_finite() && scale >= 0.5 { scale } else { 1.0 };
        // Same floor convention as CEF's DeviceToLogical; don't round a point to the next target.
        out.x = (f64::from(event.x) / scale).floor() as i32;
        out.y = (f64::from(event.y) / scale).floor() as i32;
        match event.kind {
            EV_MOVE => {
                out.kind = MOUSE_MOVE;
                if self.last.is_some_and(|last|
                    event.x.abs_diff(last.x) > DOUBLE_CLICK_SLOP_PX || event.y.abs_diff(last.y) > DOUBLE_CLICK_SLOP_PX
                    || now_ms.checked_sub(last.ms).is_none_or(|elapsed| elapsed > double_click_ms)
                ) {
                    self.last = None;
                }
            }
            EV_BUTTON_DOWN | EV_BUTTON_UP => {
                let (button, flag) = match event.a {
                    0 => (0, LEFT_MOUSE),  // ring L/R/M vs CEF L/M/R
                    1 => (2, RIGHT_MOUSE),
                    2 => (1, MIDDLE_MOUSE),
                    _ => {
                        if event.kind == EV_BUTTON_DOWN { self.last = None; }
                        return None;
                    }
                };
                let slot = &mut self.releases[event.a as usize];
                out.a = button;
                if event.kind == EV_BUTTON_DOWN {
                    out.kind = MOUSE_DOWN;
                    out.modifiers |= flag;
                    let count = self.last.filter(|last|
                        last.button == event.a && event.x.abs_diff(last.x) <= DOUBLE_CLICK_SLOP_PX
                        && event.y.abs_diff(last.y) <= DOUBLE_CLICK_SLOP_PX && double_click_ms > 0
                        && now_ms.checked_sub(last.ms).is_some_and(|elapsed| elapsed <= double_click_ms)
                    ).map_or(1, |last| (last.count + 1).min(3));
                    self.last = Some(Press { button: event.a, x: event.x, y: event.y, ms: now_ms, count });
                    *slot = Some(count);
                    out.b = count;
                } else {
                    out.kind = MOUSE_UP;
                    out.modifiers &= !flag;
                    out.b = slot.take()?;
                }
            }
            EV_WHEEL => {
                // Raw wheel ticks (120/notch); legacy CEF accepts positive up/left. Win32's
                // horizontal wheel is positive to the right. Preserve sub-notch deltas.
                let delta = event.a as i32;
                if delta == 0 { return None; }
                out.kind = MOUSE_WHEEL;
                if event.flags & 1 != 0 {
                    out.a = delta.saturating_neg();
                } else if event.mods & MOD_SHIFT != 0 {
                    out.a = delta;
                } else {
                    out.b = delta;
                }
            }
            _ => return None,
        }
        Some(out)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn translate(state: &mut CefInput, kind: u8, a: u32, mods: u16, flags: u8) -> Option<cef::Input> {
        state.translate(InputEvent { kind, a, mods, flags, x: 126, y: -1 }, 1.25, 100, 500)
    }

    #[test]
    fn native_virtual_scancodes_extended_repeat_and_keyup() {
        let mut t = CefInput::default();
        let down = translate(&mut t, EV_KEY_DOWN, 0x0d | (0x1c << 8) | (1 << 16), 0, 0).unwrap();
        assert_eq!((down.kind, down.a, down.b, down.modifiers, down.system_key),
            (KEY_DOWN, 0x0d, 0x011c_0001, KEYPAD, 0));
        let repeat = translate(&mut t, EV_KEY_DOWN, 0x41 | (0x1e << 8) | (1 << 17), MOD_CTRL, 0).unwrap();
        assert_eq!((repeat.kind, repeat.a, repeat.b, repeat.modifiers),
            (KEY_DOWN, 0x41, 0x401e_0001, CTRL | IS_REPEAT));
        let up = translate(&mut t, EV_KEY_UP, 0x41 | (0x1e << 8), 0, 0).unwrap();
        assert_eq!((up.kind, up.b as u32, up.modifiers), (KEY_UP, 0xc01e_0001, 0));
    }

    #[test]
    fn system_key_and_side_flags() {
        let mut t = CefInput::default();
        let right_alt = translate(&mut t, EV_KEY_DOWN, 0x12 | (0x38 << 8) | (1 << 16), MOD_ALT, 0).unwrap();
        assert_eq!((right_alt.b, right_alt.modifiers, right_alt.system_key), (0x2138_0001, ALT | IS_RIGHT, 1));
        let right_shift = translate(&mut t, EV_KEY_DOWN, 0x10 | (0x36 << 8), MOD_SHIFT, 0).unwrap();
        assert_eq!((right_shift.modifiers, right_shift.system_key), (SHIFT | IS_RIGHT, 0));
        let f10 = translate(&mut t, EV_KEY_DOWN, 0x79 | (0x44 << 8), 0, 0).unwrap();
        assert_eq!((f10.b, f10.system_key), (0x0044_0001, 1));
    }

    #[test]
    fn committed_utf16_dead_key_result_and_enter_are_forwarded_once() {
        let mut t = CefInput::default();
        for unit in [0xd83d, 0xde00, 0x00e9, 0x0d] {
            let c = translate(&mut t, EV_CHAR, unit, MOD_SHIFT, 0).unwrap();
            assert_eq!((c.kind, c.a, c.b, c.system_key, c.modifiers), (KEY_CHAR, unit as i32, 1, 0, SHIFT));
        }
        for unit in [0, 8, 9, 27, 127] {
            assert!(translate(&mut t, EV_CHAR, unit, 0, 0).is_none());
        }
    }

    #[test]
    fn dpi_wheel_direction_and_ring_mouse_modifiers() {
        let mut t = CefInput::default();
        let m = translate(&mut t, EV_MOVE, 0, MOD_META | (1 << 9) | (1 << 10), 0).unwrap();
        assert_eq!((m.kind, m.x, m.y, m.modifiers), (MOUSE_MOVE, 100, -1, META | RIGHT_MOUSE | MIDDLE_MOUSE));
        let v = translate(&mut t, EV_WHEEL, 60, MOD_CTRL, 0).unwrap();
        assert_eq!((v.kind, v.a, v.b), (MOUSE_WHEEL, 0, 60));
        let h = translate(&mut t, EV_WHEEL, 120, 0, 1).unwrap();
        assert_eq!((h.a, h.b), (-120, 0));
        let shifted = translate(&mut t, EV_WHEEL, (-60i32) as u32, MOD_SHIFT, 0).unwrap();
        assert_eq!((shifted.a, shifted.b), (-60, 0));
    }

    #[test]
    fn clicks_keep_button_counts_and_reject_unknown_buttons() {
        let mut t = CefInput::default();
        let right = translate(&mut t, EV_BUTTON_DOWN, 1, 0, 0).unwrap();
        assert_eq!((right.kind, right.a, right.b, right.modifiers), (MOUSE_DOWN, 2, 1, RIGHT_MOUSE));
        let up = translate(&mut t, EV_BUTTON_UP, 1, 1 << 9, 0).unwrap();
        assert_eq!((up.kind, up.a, up.b, up.modifiers), (MOUSE_UP, 2, 1, 0));
        assert!(translate(&mut t, EV_BUTTON_UP, 1, 0, 0).is_none());
        let twice = translate(&mut t, EV_BUTTON_DOWN, 1, 0, 0).unwrap();
        assert_eq!((twice.a, twice.b), (2, 2));
        let middle = translate(&mut t, EV_BUTTON_DOWN, 2, 0, 0).unwrap();
        assert_eq!((middle.a, middle.b, middle.modifiers), (1, 1, MIDDLE_MOUSE));
        assert_eq!(translate(&mut t, EV_BUTTON_UP, 1, 0, 0).unwrap().b, 2);
        assert_eq!(translate(&mut t, EV_BUTTON_UP, 2, 0, 0).unwrap().b, 1);
        assert!(translate(&mut t, EV_BUTTON_DOWN, 3, 0, 0).is_none());
    }

    #[test]
    fn click_chain_expires_on_motion_or_timeout_and_survives_extreme_input() {
        let mut t = CefInput::default();
        translate(&mut t, EV_BUTTON_DOWN, 0, 0, 0).unwrap();
        translate(&mut t, EV_BUTTON_UP, 0, 0, 0).unwrap();
        t.translate(InputEvent { kind: EV_MOVE, x: i32::MIN, y: i32::MAX, ..Default::default() }, f64::NAN, 125, 500).unwrap();
        assert_eq!(translate(&mut t, EV_BUTTON_DOWN, 0, 0, 0).unwrap().b, 1);
        translate(&mut t, EV_BUTTON_UP, 0, 0, 0).unwrap();
        let next = t.translate(InputEvent { kind: EV_BUTTON_DOWN, x: 126, y: -1, ..Default::default() }, 1.25, 601, 500).unwrap();
        assert_eq!(next.b, 1);
    }
}

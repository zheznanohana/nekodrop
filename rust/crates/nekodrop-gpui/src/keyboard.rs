// SPDX-License-Identifier: GPL-2.0-only
//! Tab and Shift+Tab across every control. Controls only become focusable once
//! the keyboard is in use: a mouse click must neither show a ring nor take the
//! focus away from a text field.
use super::*;
use std::cell::Cell;

thread_local! { static ACTIVE: Cell<bool> = const { Cell::new(false) }; }

pub fn active() -> bool {
    ACTIVE.get()
}

/// Make a control reachable. Enter and Space press it through its `on_click`.
pub fn stop(mut d: Stateful<Div>) -> Stateful<Div> {
    if !active() {
        return d;
    }
    let square = d.style().corner_radii.top_left.is_none();
    d.tab_index(0).focus(move |s| {
        // Ink, not the accent: it has to show on a filled accent button too.
        let s = s.border_2().border_color(rgb(INK));
        if square { s.rounded(px(6.)) } else { s }
    })
}

/// Window roots call this once.
pub fn root(d: Div) -> Div {
    // The mode is shared, so every window has to redraw when it changes.
    // Otherwise the next one's first Tab would find no control to go to.
    d.capture_any_mouse_down(|_, _, cx| {
        if ACTIVE.replace(false) {
            cx.refresh_windows()
        }
    })
    .on_key_down(|e: &KeyDownEvent, w: &mut Window, cx: &mut App| {
        let m = e.keystroke.modifiers;
        if e.keystroke.key != "tab" || m.control || m.alt || m.platform {
            return;
        }
        cx.stop_propagation();
        let back = m.shift;
        let step = move |w: &mut Window| if back { w.focus_prev() } else { w.focus_next() };
        if ACTIVE.replace(true) {
            step(w)
        } else {
            // The controls join the tab order in the frame this refresh draws,
            // which is on screen by the second callback.
            cx.refresh_windows();
            w.on_next_frame(move |w, _| w.on_next_frame(move |w, _| step(w)));
        }
    })
}

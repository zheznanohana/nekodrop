// SPDX-License-Identifier: GPL-2.0-only
//! Status menus with a real backdrop. GPUI cannot blur its own pixels, so each
//! menu is a small window of its own and the compositor blurs what lies under
//! it, the radar included. It never takes the focus: Escape and Ctrl+V keep
//! going to the panel. Without transparency, with reduced motion and for
//! keyboard use the panel draws the same menu itself.
use super::*;
use nekodrop_win_shell::chrome::{self, PixelRect};

pub const WIDTH: f32 = 264.;

#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Kind {
    Quick,
    Receive,
}

/// The open menu, as its panel knows it.
#[derive(Clone)]
pub struct Host {
    pub kind: Kind,
    panel: AnyWindowHandle,
    /// `None` while the window is being created.
    window: Option<AnyWindowHandle>,
}

struct Flyout {
    parent: WeakEntity<Ui>,
    kind: Kind,
    panel: isize,
    at: Point<f32>,
    born: Instant,
    _watch: Vec<Subscription>,
}

/// Client pixels of a menu inside its panel. `y` is the top edge, or the
/// bottom one for a header at the bottom.
fn place(panel: PixelRect, scale: f32, at: Point<f32>, height: f32, up: bool) -> PixelRect {
    let px = |v: f32| (v * scale).round() as i32;
    let left = panel.left + px(at.x);
    let y = panel.top + px(at.y);
    let (top, bottom) = if up { (y - px(height), y) } else { (y, y + px(height)) };
    PixelRect { left, top, right: left + px(WIDTH), bottom }
}

impl Ui {
    fn flyout_wanted(&self) -> Option<Kind> {
        if self.quick_popup.is_some() {
            Some(Kind::Quick)
        } else if self.recv_popup.is_some() {
            Some(Kind::Receive)
        } else {
            None
        }
    }
    pub(super) fn close_menus(&mut self, cx: &mut Context<Self>) {
        self.quick_popup = None;
        self.recv_popup = None;
        cx.notify();
    }
    /// Run `f` with the panel's own window. A menu entry's click arrives with
    /// the menu's window, which must not be resized or own a dialog.
    pub(super) fn on_panel(
        &mut self,
        w: &mut Window,
        cx: &mut Context<Self>,
        f: impl FnOnce(&mut Self, &mut Window, &mut Context<Self>) + 'static,
    ) {
        match &self.flyout {
            Some(host) if host.window == Some(w.window_handle()) => {
                let (panel, me) = (host.panel, cx.weak_entity());
                cx.defer(move |cx| {
                    let _ = panel.update(cx, |_, w, cx| {
                        let _ = me.update(cx, |s, cx| f(s, w, cx));
                    });
                });
            }
            _ => f(self, w, cx),
        }
    }
    /// Both status menus: as windows where the backdrop works, else in place.
    pub(super) fn status_menus(
        &mut self,
        mut root: Div,
        height: f32,
        w: &mut Window,
        cx: &mut Context<Self>,
    ) -> Div {
        let wanted = self.flyout_wanted();
        // A menu opened from the keyboard stays where it is when the mouse takes
        // over: replacing it on the press would lose that click.
        let inline = wanted.is_some() && self.inline_flyout == wanted;
        let native = material::blurred() && !self.still && !keyboard::active() && !inline;
        let kind = wanted.filter(|_| native);
        self.inline_flyout = wanted.filter(|_| !native);
        if self.flyout.as_ref().map(|h| h.kind) != kind {
            let old = self.flyout.take().and_then(|h| h.window);
            if let Some(kind) = kind {
                self.flyout = Some(Host { kind, panel: w.window_handle(), window: None });
            }
            let me = cx.weak_entity();
            // Neither window may be touched while this one is being drawn.
            w.defer(cx, move |w, cx| {
                if let Some(old) = old {
                    let _ = old.update(cx, |_, w, _| w.remove_window());
                }
                let Some(kind) = kind else { return };
                let Some(parent) = me.upgrade() else { return };
                let plan = parent.update(cx, |s, cx| {
                    let due = s.flyout.as_ref().is_some_and(|h| h.kind == kind && h.window.is_none());
                    due.then(|| s.flyout_plan(kind, height, w, cx))
                });
                let Some(plan) = plan else { return };
                // A new window draws at once and asks the panel for its menu,
                // so the panel must not be borrowed here.
                let window = plan.and_then(|plan| open(&parent, kind, plan, cx));
                let orphan = parent.update(cx, |s, cx| {
                    // Without a window there is nothing to click: put the menu
                    // away rather than leave the panel covered.
                    if window.is_none() {
                        s.close_menus(cx)
                    }
                    cx.notify();
                    match &mut s.flyout {
                        Some(host) if host.kind == kind => {
                            host.window = window;
                            None
                        }
                        _ => window,
                    }
                });
                if let Some(orphan) = orphan {
                    let _ = orphan.update(cx, |_, w, _| w.remove_window());
                }
            });
        }
        if kind.is_some() {
            return root.child(div().absolute().size_full().occlude().on_mouse_down(
                MouseButton::Left,
                cx.listener(|s, _, _, cx| s.close_menus(cx)),
            ));
        }
        for kind in [Kind::Receive, Kind::Quick] {
            root = self.inline_menu(root, kind, wanted == Some(kind), height, w, cx);
        }
        root
    }
    pub(super) fn flyout_at(&self, kind: Kind, height: f32) -> (Point<f32>, bool) {
        let up = skin::layout().header == skin::HeaderPosition::Bottom;
        let x = match kind {
            Kind::Receive => 12.,
            Kind::Quick if skin::mac() => 188.,
            Kind::Quick => 134.,
        };
        (point(x, if up { height - 44. } else { 44. }), up)
    }
    pub(super) fn flyout_body(&self, kind: Kind, cx: &mut Context<Self>) -> (Div, f32) {
        match kind {
            Kind::Quick => self.quick_body(cx),
            Kind::Receive => self.receive_body(cx),
        }
    }
    fn flyout_plan(
        &mut self,
        kind: Kind,
        height: f32,
        w: &mut Window,
        cx: &mut Context<Self>,
    ) -> Option<Plan> {
        let panel = placement::handle(w);
        let client = chrome::client_rect(panel)?;
        let (at, up) = self.flyout_at(kind, height);
        let (_, h) = self.flyout_body(kind, cx);
        let rect = place(client, w.scale_factor(), at, h, up);
        // Moving, resizing or leaving the panel puts its menu away.
        let watch = vec![
            cx.observe_window_bounds(w, |s, _, cx| s.close_menus(cx)),
            cx.observe_window_activation(w, |s, w, cx| {
                if !w.is_window_active() {
                    s.close_menus(cx)
                }
            }),
        ];
        let bounds = Bounds::new(w.bounds().origin, size(px(WIDTH), px(h)));
        Some(Plan { panel, at, rect, bounds, watch })
    }
}

struct Plan {
    panel: isize,
    at: Point<f32>,
    rect: PixelRect,
    bounds: Bounds<Pixels>,
    watch: Vec<Subscription>,
}

fn open(parent: &Entity<Ui>, kind: Kind, plan: Plan, cx: &mut App) -> Option<AnyWindowHandle> {
    let parent = parent.clone();
    let options = WindowOptions {
        window_bounds: Some(WindowBounds::Windowed(plan.bounds)),
        titlebar: None,
        kind: WindowKind::PopUp,
        focus: false,
        show: false,
        is_movable: false,
        is_resizable: false,
        is_minimizable: false,
        ..Default::default()
    };
    cx.open_window(options, move |win, cx| {
        let Plan { panel, at, rect, mut watch, .. } = plan;
        adopt(win, panel);
        placement::place(win, rect);
        show(win, cx);
        cx.new(|cx| {
            watch.push(cx.observe(&parent, |_, _, cx| cx.notify()));
            Flyout {
                parent: parent.downgrade(),
                kind,
                panel,
                at,
                born: Instant::now(),
                _watch: watch,
            }
        })
    })
    .ok()
    .map(Into::into)
}

// Above its panel, never active, not in Alt+Tab.
fn adopt(win: &Window, panel: isize) {
    use windows_sys::Win32::UI::WindowsAndMessaging::{GWLP_HWNDPARENT, SetWindowLongPtrW};
    let hwnd = placement::handle(win);
    if hwnd != 0 {
        chrome::set_floating_ex_style(hwnd, true);
        unsafe {
            SetWindowLongPtrW(hwnd as _, GWLP_HWNDPARENT, panel);
        }
    }
}
fn show(win: &Window, cx: &mut App) {
    use windows_sys::Win32::UI::WindowsAndMessaging::{SW_SHOWNOACTIVATE, ShowWindow};
    let hwnd = placement::handle(win);
    cx.foreground_executor()
        .spawn(async move {
            if hwnd != 0 && chrome::client_rect(hwnd).is_some() {
                // Present once while hidden, so it never appears empty.
                placement::present(hwnd);
                unsafe {
                    ShowWindow(hwnd as _, SW_SHOWNOACTIVATE);
                }
            }
        })
        .detach();
}

impl Render for Flyout {
    fn render(&mut self, w: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let kind = self.kind;
        let Some(parent) = self.parent.upgrade() else {
            w.remove_window();
            return div();
        };
        let _geometry = skin::radius_scope(parent.read(cx).state.card_radius);
        let (body, h) = parent.update(cx, |ui, cx| ui.flyout_body(kind, cx));
        // The menu grows by a row when a relay or an account problem appears.
        if (f32::from(w.viewport_size().height) - h).abs() > 1. {
            let (panel, at) = (self.panel, self.at);
            let up = skin::layout().header == skin::HeaderPosition::Bottom;
            w.defer(cx, move |w, _| {
                if let Some(client) = chrome::client_rect(panel) {
                    placement::place(w, place(client, w.scale_factor(), at, h, up));
                }
            });
        }
        let t = self.born.elapsed().as_secs_f32() / motion::BASE;
        if t < 1. {
            w.request_animation_frame();
        }
        div()
            .size_full()
            .relative()
            .overflow_hidden()
            .font_family(ui_face())
            .text_color(rgb(INK))
            .bg(material::background(w, cx))
            .child(body.opacity(motion::smooth(t)))
    }
}

#[cfg(test)]
mod tests {
    use super::{PixelRect, place, point};
    #[test]
    fn menu_hangs_from_the_header_on_any_monitor() {
        let panel = PixelRect { left: -1000, top: -700, right: -415, bottom: 175 };
        for scale in [1., 1.25, 1.5, 2.] {
            let down = place(panel, scale, point(12., 44.), 200., false);
            assert_eq!(down.left, panel.left + (12. * scale) as i32);
            assert_eq!(down.top, panel.top + (44. * scale) as i32);
            assert_eq!((down.width(), down.height()), ((264. * scale) as i32, (200. * scale) as i32));
            let up = place(panel, scale, point(12., 300.), 200., true);
            assert_eq!(up.bottom, panel.top + (300. * scale) as i32);
            assert_eq!(up.height(), down.height());
        }
    }
}

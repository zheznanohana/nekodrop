// SPDX-License-Identifier: GPL-2.0-only
use super::*;
use serde_json::json;
use nekodrop_core::l10n::L;

fn char_w(c: char, size: f32) -> f32 {
    if (c as u32) >= 0x2E80 { size } else { 0.55 * size }
}
// Greedy wrap for translated hint sentences inside the popup's fixed width.
fn wrap(cx: &App, text: &str, width: f32, size: f32) -> Vec<String> {
    if thai::has_thai(text) {
        return thai::wrap(cx, text.to_owned(), width, size).split('\n').map(str::to_owned).collect();
    }
    let mut out: Vec<String> = Vec::new();
    let mut line = String::new();
    let mut w = 0.;
    for ch in text.chars() {
        let cw = char_w(ch, size);
        if w + cw > width && !line.is_empty() {
            if ch.is_whitespace() {
                out.push(line.clone());
                line.clear();
                w = 0.;
                continue;
            }
            if let Some(idx) = line.rfind(' ') {
                if idx > 0 && line[..idx].chars().count() > 10 {
                    let tail = line[idx + 1..].to_owned();
                    out.push(line[..idx].to_owned());
                    line = tail;
                    w = line.chars().map(|c| char_w(c, size)).sum();
                } else {
                    out.push(line.clone());
                    line.clear();
                    w = 0.;
                }
            } else {
                out.push(line.clone());
                line.clear();
                w = 0.;
            }
        }
        line.push(ch);
        w += cw;
    }
    out.push(line);
    let lines: Vec<String> = out.into_iter().map(|l| l.trim().to_owned()).filter(|l| !l.is_empty()).collect();
    if lines.is_empty() { vec![String::new()] } else { lines }
}
fn change(mode: usize) -> serde_json::Value {
    match mode {
        0 => json!({"Discoverable":false}),
        1 => json!({"Discoverable":true,"Receive":"contacts"}),
        _ => json!({"Discoverable":true,"Receive":"everyone"}),
    }
}
impl Ui {
    fn receive_mode(&self) -> usize {
        if self.options.first() == Some(&false) {
            0
        } else if self.options.get(10) == Some(&true) && self.state.apple_present && self.contacts {
            1
        } else {
            2
        }
    }
    pub(super) fn receive_button(&self, root: Div, height: f32, cx: &mut Context<Self>) -> Div {
        let header_y = skin::layout().header_y(height);
        let mode = self.receive_mode();
        root.child(click(
            at(if skin::mac(){96.}else{42.}, header_y + 5.5, 28., 28.).child(radar::mark(
                14.,
                14.,
                if mode == 0 { 0x888888 } else { TEAL },
            )),
            71001,
            cx,
            |s, _, _| {
                s.quick_popup = None;
                if s.recv_popup.take().is_none() {
                    s.recv_popup = Some(Instant::now())
                }
            },
        ))
    }
    /// The receive menu and its height.
    pub(super) fn receive_body(&self, cx: &mut Context<Self>) -> (Div, f32) {
        let enabled = self.options.get(10) == Some(&true);
        let signed = self.state.apple_present;
        let mode = self.receive_mode();
        let hint = if !enabled {
            L::t("recv.enableHint")
        } else if !signed {
            L::t("recv.needIdentity")
        } else {
            String::new()
        };
        let mut y = 34.;
        let mut menu = div().child(strong(txt(12., 20., 224., L::t("recv.title"), 12., INK)));
        let titles = [
            L::t("recv.off"),
            L::t("aid.contacts"),
            L::t("recv.everyone"),
        ];
        for (i, title) in titles.into_iter().enumerate() {
            if i == 1 && !enabled {
                continue;
            }
            let on = i == mode;
            let mut row = at(12., y, 238., 32.)
                .rounded(px(6.))
                .when(!on, |d| d.hover(|s| s.bg(rgb(TINT))))
                .child(
                    at(8., 10., 12., 12.)
                        .rounded_full()
                        .border(px(1.5))
                        .border_color(rgb(if on { TEAL } else { SUB })),
                )
                .child(txt(28., 16., 200., title, 13., if on { TEAL } else { INK }));
            if on {
                row = row.child(radar::disc(14., 16., 3., TEAL))
            }
            menu = menu.child(press(row, 71010 + i, cx, move |s, w, cx| {
                s.recv_popup = None;
                if i == 1 && !s.state.apple_present {
                    s.on_panel(w, cx, |s, w, cx| s.navigate(Some(2), w, cx));
                    return;
                }
                if s.demo {
                    s.options[0] = i != 0;
                    if i != 0 {
                        s.contacts = i == 1;
                    }
                } else {
                    s.dispatch(live::Action::Settings(change(i)))
                }
            }));
            y += 32.;
        }
        if !hint.is_empty() {
            let lines = wrap(cx, &hint, 238., 11.);
            let h = lines.len() as f32 * 16.;
            menu = menu.child(
                at(12., y + 6., 238., h)
                    .flex()
                    .flex_col()
                    .children(lines.into_iter().map(|l| {
                        div()
                            .text_size(px(11.))
                            .line_height(px(16.))
                            .text_color(rgb(SUB))
                            .whitespace_nowrap()
                            .child(l)
                    })),
            );
            y += h + 6.;
        }
        (menu, y + 12.)
    }
    /// Either menu drawn inside the panel, over an opaque surface.
    pub(super) fn inline_menu(
        &self,
        mut root: Div,
        kind: flyout::Kind,
        open: bool,
        height: f32,
        w: &mut Window,
        cx: &mut Context<Self>,
    ) -> Div {
        let p = motion::glide_to(
            w,
            cx,
            ("status-menu", kind as usize),
            if open { 1. } else { 0. },
            self.still,
            if open { motion::BASE } else { motion::FAST },
        );
        if !open && p <= 0.005 {
            return root;
        }
        let (surface, content) = motion::popup_alphas(p);
        let (menu, full_h) = self.flyout_body(kind, cx);
        if open {
            root = root.child(div().absolute().size_full().occlude().on_mouse_down(
                MouseButton::Left,
                cx.listener(|s, _, _, cx| s.close_menus(cx)),
            ));
        }
        let cur_h = full_h * (0.92 + 0.08 * p);
        let mut bg = rgb(BG);
        bg.a *= surface;
        let mut edge = rgb(EDGE);
        edge.a *= surface;
        let (at_, up) = self.flyout_at(kind, height);
        let y = if up { (at_.y - cur_h + 8. * (1. - p)).max(6.) } else { at_.y - 8. * (1. - p) };
        root.child(
            at(at_.x, y, flyout::WIDTH, cur_h)
                .bg(bg)
                .rounded(px(12.))
                .border_1()
                .border_color(edge)
                .overflow_hidden()
                .shadow(motion::popup_shadow(p))
                .when(open, |d| d.occlude())
                .child(menu.opacity(content)),
        )
    }
}
#[cfg(test)]
mod tests {
    use super::{change, json};
    #[test]
    fn off_preserves_last_policy() {
        assert_eq!(change(0), json!({"Discoverable":false}));
        assert_eq!(change(1)["Receive"], "contacts");
        assert_eq!(change(2)["Receive"], "everyone");
    }
}

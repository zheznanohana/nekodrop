// SPDX-License-Identifier: GPL-2.0-only
use super::*;
use radar::{arc, disc, node};
fn default_badge(x:f32,y:f32)->Div{
    disc(x,y,8.,TEAL).border(px(1.5)).border_color(rgb(BG)).child(icon(6.5,6.5,"\u{e735}",8.,ON_ACCENT))
}
pub(super) fn field<'a>(v: &'a serde_json::Value, k: &str) -> &'a str {
    v[k].as_str().unwrap_or_default()
}
pub(super) fn peer_status(peer: &serde_json::Value) -> std::borrow::Cow<'_, str> {
    let ask=&peer["ask"];
    if peer["confirmCancel"]==true { std::borrow::Cow::Owned(L::t("nearby.confirmCancel")) }
    else if !field(ask,"id").is_empty() {
        std::borrow::Cow::Borrowed(field(ask,if ask["receiving"]==true {"status"}else{"wants"}))
    }else{
        let status=field(peer,"status");
        std::borrow::Cow::Borrowed(if status.is_empty(){field(peer,"protocolLabel")}else{status})
    }
}

// A request is the one thing on this page that waits for the person. It takes
// the centre of the radar, over the hub, and fits every stage the page can have.
const REQUEST_W: f32 = 300.;
const REQUEST_H: f32 = 196.;
fn request_box(w: f32, h: f32) -> (f32, f32, f32, f32) {
    let (bw, bh) = (REQUEST_W.min(w - 24.), REQUEST_H.min(h - 16.));
    ((w - bw) * 0.5, (h - bh) * 0.5, bw, bh)
}

#[cfg(test)]
#[::core::prelude::v1::test]
fn request_is_centred_and_inside_every_stage() {
    for w in [340., 394., 406., 514.] {
        for h in [274., 328., 332., 376., 428.] {
            let (x, y, bw, bh) = request_box(w, h);
            assert!((x * 2. + bw - w).abs() < 0.01 && (y * 2. + bh - h).abs() < 0.01);
            assert!(x >= 12. && y >= 8. && bh >= 190.);
        }
    }
}

/// "12.3 MB", or nothing when the sender did not say.
fn offer_size(ask: &serde_json::Value) -> String {
    ask["totalBytes"].as_u64().filter(|n| *n > 0)
        .map(nekodrop_core::history::TransferRecord::format_bytes).unwrap_or_default()
}

#[cfg(test)]
#[::core::prelude::v1::test]
fn grid_cards_fit_width_across_columns_and_densities() {
    use skin::{Density, GridColumns, Layout};
    for density in [Density::Compact, Density::Comfortable, Density::Spacious] {
        for spec in [
            GridColumns::Fixed(1),
            GridColumns::Fixed(2),
            GridColumns::Fixed(3),
            GridColumns::Fixed(4),
            GridColumns::Auto,
        ] {
            let layout = Layout {
                grid_columns: spec,
                density,
                ..Layout::default()
            };
            let (card_h, gap) = layout.grid_metrics();
            for w in [396., 480., 640.] {
                let cols = layout.resolve_grid_columns(w);
                assert!((1..=4).contains(&cols));
                let card_w = (w - gap * (cols - 1) as f32) / cols as f32;
                assert!(card_w >= 100., "card too narrow: w={w} cols={cols} card_w={card_w}");
                let right = (cols - 1) as f32 * (card_w + gap) + card_w;
                assert!((right - w).abs() < 0.01);
                assert!(card_h >= 128.);
            }
        }
    }
}

pub(super) fn transferring(p: &serde_json::Value) -> bool {
    let ask = &p["ask"];
    let incoming = !field(ask, "id").is_empty();
    (incoming && ask["receiving"] == true)
        || (p["busy"] == true && (incoming || p["state"] != "sent"))
}

fn device_glyph(p: &serde_json::Value) -> &'static str {
    match field(p, "deviceKind") {
        "laptop" => "\u{e7f8}",
        "desktop" => "\u{e7f4}",
        "tablet" => "\u{e70a}",
        _ => "\u{e8ea}",
    }
}
fn mix(a: f32, b: f32, t: f32) -> f32 {
    a + (b - a) * t
}

impl Ui {
    // A device that has just left: a still picture of it, without a control.
    fn departed(&self, mut d: Div, w: f32, h: f32, r: f32, radar: bool, win: &Window) -> Div {
        let layout = skin::layout();
        for t in self.tracks.values() {
            let Some(alpha) = t.leaving(self.still) else { continue };
            win.request_animation_frame();
            let name = field(&t.last, "name").to_owned();
            let glyph = device_glyph(&t.last);
            let scale = 0.88 + 0.12 * alpha;
            d = d.child(if radar {
                let (dx, dy) = t.position(r, false);
                at(w / 2. + dx - 56., super::radar::hub_y(h) + dy - 29., 112., 93.)
                    .opacity(alpha)
                    .child(disc(56., 29., 25. * scale, 0xffffff).border_1().border_color(rgb(0xd1d1d1)))
                    .child(icon(56., 29., glyph, 19. * scale, INK))
                    .child(center(56., 67., 112., name, 12.5, INK).font_weight(FontWeight::MEDIUM))
            } else {
                let (x, y, width, height) = self.cell(t.slot(true).1, w, layout);
                let grid = self.mode == 2;
                let (a, ay) = if grid { (width / 2., 29.) } else { (30., height * 0.5 - 1.) };
                panel(x, y, width, height, 8., CARD)
                    .opacity(alpha)
                    .child(disc(a, ay, 18. * scale, TINT))
                    .child(icon(a, ay, glyph, 15. * scale, TEAL))
                    .child(strong(if grid { center(a, ay + 33., width - 8., name, 13., INK) }
                        else { txt(60., height * 0.5 - 11., width - 184., name, 13., INK) }))
            });
        }
        d
    }
    fn cell(&self, i: usize, w: f32, layout: skin::Layout) -> (f32, f32, f32, f32) {
        if self.mode == 2 {
            let cols = layout.resolve_grid_columns(w);
            let (height, gap) = layout.grid_metrics();
            let width = (w - gap * (cols - 1) as f32) / cols as f32;
            ((i % cols) as f32 * (width + gap), (i / cols) as f32 * (height + gap), width, height)
        } else {
            let (height, gap) = layout.list_metrics();
            (0., i as f32 * (height + gap), w, height)
        }
    }
    fn request(&self, w: f32, h: f32, win: &Window, cx: &mut Context<Self>) -> Option<Div> {
        let asks = |p: &&serde_json::Value| !field(&p["ask"], "id").is_empty() && p["ask"]["receiving"] != true;
        let waiting = self.state.devices.iter().filter(asks).count();
        let (i, p) = self.state.devices.iter().enumerate().find(|(_, p)| asks(p))?;
        let ask = &p["ask"];
        let rid = field(ask, "id");
        let age = self.tracks.get(field(p, "id")).map_or(1., |t| t.offer.elapsed().as_secs_f32());
        let t = if self.still { 1. } else { motion::ease(age / motion::BASE) };
        if t < 1. { win.request_animation_frame(); }
        let (surface, content) = motion::popup_alphas(t);
        let (x, y, bw, bh) = request_box(w, h);
        let mut bg = rgb(BG);
        bg.a = surface;
        let mut edge = rgb(TEAL);
        edge.a = 0.55 * surface;
        let mut veil = rgb(PANEL);
        veil.a = 0.62 * surface;
        let size = offer_size(ask);
        let text_x = 100.;
        let text_w = bw - text_x - 16.;
        let preview = field(ask, "icon");
        let tile = at(16., 16., 72., 72.).rounded(px(10.)).overflow_hidden().bg(rgb(TINT));
        let tile = if preview.is_empty() {
            tile.child(icon(36., 36., "\u{e896}", 28., TEAL))
        } else {
            tile.child(img(std::path::PathBuf::from(preview)).size_full()
                .rounded(px(10.)).object_fit(ObjectFit::Cover))
        };
        let half = (bw - 32. - 8.) * 0.5;
        let by = bh - 48.;
        let body = div().relative().size_full().opacity(content)
            .child(tile)
            .child(strong(txt(text_x, 27., text_w - if waiting > 1 { 34. } else { 0. },
                field(p, "name").to_owned(), 15., INK)))
            .when(waiting > 1, |d| d.child(numeric(txt(bw - 48., 27., 34.,
                format!("1/{waiting}"), 12., SUB)).justify_end()))
            .child(at(text_x, 40., text_w, 36.).overflow_hidden()
                .text_size(px(13.)).line_height(px(18.)).text_color(rgb(INK))
                .child(field(ask, "wants").to_owned()))
            .when(!size.is_empty(), |d| d.child(numeric(txt(text_x, 86., text_w, size, 12., SUB))))
            .child(txt(16., 116., bw - 32., field(p, "protocolLabel").to_owned(), 12., SUB))
            .child(self.answer(i, rid, false, 16., by, half, 32. / 25., cx))
            .child(self.answer(i, rid, true, 24. + half, by, half, 32. / 25., cx));
        Some(div()
            // Only quiets the radar behind it. A running transfer can still be cancelled.
            .child(at(0., 0., w, h).rounded(px(skin::card_radius(12.))).bg(veil))
            .child(at(x, y + 10. * (1. - t), bw, bh)
                .bg(bg).rounded(px(12.)).border_1().border_color(edge)
                .shadow(motion::popup_shadow(t)).occlude().child(body)))
    }
    pub fn nearby(
        &self,
        mut d: Div,
        w: f32,
        h: f32,
        r: f32,
        win: &Window,
        cx: &mut Context<Self>,
    ) -> Div {
        let peers = &self.state.devices;
        let n = peers.len();
        if n == 0 {
            d = self.departed(d, w, h, r, self.mode == 0, win);
            let (title, hint) = if self.live.is_none() && !self.demo {
                (L::t("demo.readOnly"), String::new())
            } else if self.state.version == 0 {
                (nekodrop_core::l10n::L::t("status.starting"), String::new())
            } else if self.state.online {
                (
                    nekodrop_core::l10n::L::t("radar.looking"),
                    nekodrop_core::l10n::L::t("radar.lookingHint"),
                )
            } else if self.state.options.iter().take(6).all(|x| !*x)
                && self.state.options.get(preferences::MTA_V1_OPTION) != Some(&true)
            {
                (
                    nekodrop_core::l10n::L::t("airdrop.off"),
                    L::t("radar.offProtocolHint"),
                )
            } else {
                (
                    L::t("radar.waitingService"),
                    L::t("radar.waitingServiceHint"),
                )
            };
            return d
                .child(strong(center(w / 2., h - 42., w, title, 13., INK)))
                .child(center(w / 2., h - 23., w, hint, 12., SUB));
        }
        let layout = skin::layout();
        let cols = layout.resolve_grid_columns(w);
        let (grid_h, grid_gap) = layout.grid_metrics();
        let grid_stride = grid_h + grid_gap;
        let (list_h, list_gap) = layout.list_metrics();
        let list_stride = list_h + list_gap;
        let radar = self.mode == 0 && n <= 8;
        let grid = self.mode == 2;
        let mut list = div().relative().w(px(w)).h(px(if grid {
            (n.div_ceil(cols) as f32 * grid_stride - grid_gap).max(0.)
        } else {
            (n as f32 * list_stride - list_gap).max(0.)
        }));
        for (i, p) in peers.iter().enumerate() {
            let id = field(p, "id");
            let ask = &p["ask"];
            let rid = field(ask, "id");
            let incoming = !rid.is_empty();
            let waiting = incoming && ask["receiving"] != true;
            let name = field(p, "name").to_owned();
            let glyph = device_glyph(p);
            let receiving = incoming && !waiting;
            let done = !incoming && p["state"] == "sent";
            let busy = p["busy"] == true;
            let unsupported = p["unsupported"] == true;
            let color = if done {
                GREEN
            } else if p["state"] == "failed" {
                skin::FAILED
            } else if p["state"] == "declined" {
                skin::DECLINED
            } else if waiting || p["state"] == "asking" {
                skin::ASKING
            } else if busy || incoming {
                skin::SENDING
            } else {
                SUB
            };
            let track = self.tracks.get(id);
            let animated = !self.still;
            let hover=track.map_or(0.,|p|p.highlight(!animated));
            let age = track.map_or(1., |t| t.born.elapsed().as_secs_f32());
            let offer = track.map_or(1., |t| t.offer.elapsed().as_secs_f32());
            let enter = if animated {
                motion::ease(age / motion::BASE)
            } else {
                1.
            };
            let progress = track.map_or(0., |t| t.value(receiving, !animated));
            let mut status=peer_status(p).into_owned();
            if waiting && !radar {
                let size = offer_size(ask);
                if !size.is_empty() { status = format!("{status} · {size}"); }
            }
            if animated
                && ((radar
                    && (waiting && offer < 2.4
                        || age < 0.2))
                    || track.is_some_and(motion::Peer::moving))
            {
                win.request_animation_frame()
            }
            if radar {
                let (dx, dy) = track.map_or_else(|| node(i, n, r), |t| t.position(r, self.still));
                let (caption_dx,label_width)=super::radar::caption_box(dx,dy,w,n,r);
                let caption_x=56.+caption_dx-dx;
                let status=super::radar::radar_status(p,label_width,cx);
                let (x, y) = (w / 2. + dx, super::radar::hub_y(h) + dy);
                let t = if done && animated {
                    track.map_or(1., |p| p.completed.elapsed().as_secs_f32())
                } else {
                    1.
                };
                let scale = (0.9 + 0.1 * enter)
                    * track.map_or(1., |p| p.grow(!animated))
                    * motion::peer_pop(t);
                let mut item = at(x - 56., y - 29., 112., 93.).opacity(
                    if (p["stale"] == true || unsupported) && !incoming && !busy {
                        if unsupported { 0.72 } else { 0.45 }
                    } else if animated {
                        (age / 0.2).min(1.)
                    } else {
                        1.
                    },
                );
                if hover>0. && !waiting {
                    item=item.child(disc(56.,29.,31.*scale,TINT).opacity(hover));
                }
                if waiting {
                    item = item.child(disc(
                        56.,
                        29.,
                        32.5 * if animated && offer<2.4 { motion::breathe(offer) } else { 0.94 },
                        0xe0eceb,
                    ))
                }
                item = item.child(
                    disc(56., 29., 25. * scale, 0xffffff)
                        .border(px(if p["state"] == "declined" { 2. } else { 1. }))
                        .border_color(rgb(if p["state"] == "declined" {
                            0x707070
                        } else {
                            0xd1d1d1
                        })),
                );
                if done {
                    let r = 25. * scale;
                    item = item.child(
                        at(56. - r, 29. - r, 2. * r, 2. * r)
                            .rounded_full()
                            .border(px(2.))
                            .border_color(rgb(GREEN))
                            .opacity(0.4 + 0.6 * (t / 0.16).min(1.)),
                    );
                    if t < 0.24 {
                        item = item.child(arc(56., 29., 22.5 * scale, 1.).opacity(1. - t / 0.24));
                    }
                    item = item.child(super::radar::check(scale, t));
                    if (0.08..0.78).contains(&t) {
                        item = item.child(super::radar::wave(56., 29., r, t - 0.08));
                    }
                }
                item = item
                    .child(icon(56., 29., glyph, 19. * scale, if unsupported { SUB } else { INK }).opacity(if done {
                        1. - (t / 0.12).min(1.)
                    } else {
                        1.
                    }))
                    .child(center(caption_x, 67., label_width.min(124.), name, 12.5, INK).font_weight(FontWeight::MEDIUM));
                if !waiting {
                    item = item.child(numeric(center(caption_x, 85., label_width, status, 11.5, color)))
                }
                if transferring(p) {
                    item = item.child(super::radar::ring(
                        56.,
                        29.,
                        22.5 * scale,
                        progress,
                        if animated { age } else { 0. },
                    ));
                }
                if p["isDefault"]==true {item=item.child(default_badge(56.+19.*scale,29.-19.*scale));}
                d = d.child(self.device(item, i, p, cx));
            } else {
                let (from, to, moved) = track.map_or((i, i, 1.), |t| t.slot(!animated));
                let (fx, fy, ..) = self.cell(from, w, layout);
                let (x, y, width, height) = self.cell(to, w, layout);
                let (x, y) = (mix(fx, x, moved), mix(fy, y, moved));
                let mut row = panel(x, y + 4.*(1.-enter), width, height, 8., if waiting { TINT } else { CARD })
                    .border_color(rgb(if waiting { TEAL } else { EDGE }))
                    .opacity(if unsupported && !incoming && !busy { 0.75 * enter } else { enter });
                if hover>0. && !waiting && !unsupported {
                    row=row.child(at(0.,0.,width-2.,height-2.).rounded(px(7.)).bg(rgb(TINT)).opacity(hover*0.6));
                }
                let a = if grid { width / 2. } else { 30. };
                let avatar_y = if grid {
                    if height < 136. { 24. } else { 29. }
                } else {
                    height * 0.5 - 1.
                };
                row = row
                    .child(disc(a, avatar_y, 18.*(0.9+0.1*enter), if unsupported { BG } else { TINT }))
                    .child(icon(a, avatar_y, glyph, 15.*(0.9+0.1*enter), if unsupported { SUB } else { TEAL }));
                if grid {
                    let name_y = avatar_y + if height < 136. { 30. } else { 33. };
                    let status_y = name_y + if height < 136. { 17. } else { 20. };
                    if p["isDefault"]==true {row=row.child(default_badge(a+13.,avatar_y - 13.));}
                    row = row
                        .child(strong(center(a, name_y, width - 8., name, 13., INK)))
                        .child(numeric(center(a, status_y, width - 8., status, 12., color)))
                } else {
                    let pinned=p["isDefault"]==true;
                    let title_y = (height * 0.5 - 22.).max(4.);
                    let status_y = height * 0.5 + 9.;
                    let mut title=at(60.,title_y,width-184.,22.).flex().items_center().gap(px(5.)).overflow_hidden();
                    if pinned {title=title.child(div().font_family(icon_face()).child(label("\u{e735}",11.,TEAL)));}
                    title=title.child(label(name,13.,INK).font_weight(FontWeight::SEMIBOLD).truncate());
                    if pinned {title=title.child(div().flex_none().px(px(5.)).rounded(px(4.)).bg(rgb(TINT)).child(label(nekodrop_core::l10n::L::t("def.badge"),10.,TEAL)));}
                    row = row
                        .child(title)
                        .child(numeric(txt(
                            60.,
                            status_y,
                            width - 184.,
                            if status.is_empty() {
                                field(p, "protocolLabel").into()
                            } else {
                                status
                            },
                            12.,
                            color,
                        )))
                }
                let by = if grid { height - 42. } else { height * 0.5 - 14. };
                if waiting {
                    if grid {
                        let gap = 6.;
                        let aw = ((width - 14. - gap) * 0.5).clamp(38., 48.);
                        let dw = ((width - 14. - gap) * 0.5).clamp(38., 50.);
                        let ax = (width - aw - gap - dw) * 0.5;
                        row = row
                            .child(self.answer(i, rid, true, ax, by, aw, 1., cx))
                            .child(self.answer(i, rid, false, ax + aw + gap, by, dw, 1., cx))
                    } else {
                        let action_x = width - 118.;
                        row = row
                            .child(self.answer(i, rid, true, action_x, by, 48., 1., cx))
                            .child(self.answer(i, rid, false, action_x + 56., by, 50., 1., cx))
                    }
                } else if receiving || busy {
                    let bar_w = if grid { (width - 20.).clamp(60., 96.) } else { 96. };
                    row = row.child(
                        at(if grid { a - bar_w * 0.5 } else { width - 110. }, by + 10., bar_w, 6.)
                            .bg(rgb(EDGE))
                            .rounded_full()
                            .child(at(0., 0., bar_w * progress, 6.).rounded_full().bg(rgb(TEAL))),
                    )
                } else if done {
                    row = row.child(icon(if grid { a } else { width - 36. },
                        by + 12., "\u{e73e}", 15., GREEN))
                } else if !incoming && !unsupported {
                    let send_w = if grid { (width - 16.).clamp(48., 64.) } else { 64. };
                    row = row.child(button(
                        if grid { a - send_w * 0.5 } else { width - 75. }, by, send_w, 26.,
                        nekodrop_core::l10n::L::t("dev.send"), false,
                    ))
                }
                if waiting || incoming {
                    list = list.child(row)
                } else {
                    list = list.child(self.device(row, i, p, cx))
                }
            }
        }
        if !radar {
            list = self.departed(list, w, h, r, false, win);
            return d.child(
                at(0., 0., w, h)
                    .id("peers")
                    .track_scroll(&self.peers)
                    .overflow_y_scroll()
                    .child(list.on_scroll_wheel(cx.listener(Self::wheel_peer))),
            );
        }
        d = self.departed(d, w, h, r, true, win);
        d.children(self.request(w, h, win, cx))
    }
}

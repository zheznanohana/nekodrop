// SPDX-License-Identifier: GPL-2.0-only
use super::*;
use module_fields::wrapped_height;
use nekodrop_core::l10n::L;
use serde_json::{json, Value};

const FLAGS: [(&str, &str); 5] = [
    ("dataPlaneAccel", "data-plane-accel"),
    ("stationWifi6", "station-wifi6"),
    ("coexPlan", "coex-plan"),
    ("fastUnlock", "fast-unlock"),
    ("highThroughput", "high-throughput"),
];
const CHANNELS: [u64; 4] = [0, 6, 44, 149];
#[cfg(test)]
mod tests {
    use super::{json, Options, CHANNELS, FLAGS};
    #[test]
    fn width_choices_and_card_change() {
        let mut form = Options::default();
        assert!(super::choices(&json!({}), 3).is_empty());
        let mut frame = json!({"hardwareId":"A","channelWidth":0,"supportedWidths":[20,40,160]});
        let rows = super::choices(&frame,3);
        assert_eq!(rows.iter().map(|r|r.0.as_str()).collect::<Vec<_>>(),["0","20","40"]);
        assert!(form.commands(&frame).unwrap().is_empty());
        form.width=Some(("A".into(),20));
        assert_eq!(form.commands(&frame).unwrap(),[json!({"do":"channel-width","width":20,"card":"A"})]);
        frame["hardwareId"]=json!("B");
        assert!(form.commands(&frame).is_err());
        form.width=Some(("B".into(),80));
        assert!(form.commands(&frame).is_err());
        frame["channelWidth"]=json!(40);
        form.width=Some(("B".into(),0));
        assert_eq!(form.commands(&frame).unwrap()[0]["width"],0);
    }
    #[test]
    fn pack_actions_follow_capabilities_and_hardware() {
        let mut form=Options::default();
        let mut frame=json!({"hardwareId":"A","supportedOptions":["highThroughput"],"pinChannel":0});
        let values=json!({"highThroughput":true,"pinChannel":44});
        form.stage(&frame,&values);
        assert!(form.matches(&frame,&values,&json!({})));
        assert_eq!(form.commands(&frame).unwrap(),[json!({"do":"high-throughput","on":true}),json!({"do":"pin-channel","channel":44})]);
        let perf=json!({"airdrop.fileRead":384});
        form.stage(&frame,&perf);
        assert!(form.matches(&frame,&perf,&json!({})));
        assert_eq!(form.commands(&frame).unwrap()[0]["values"]["airdrop"]["fileRead"],384);
        frame["hardwareId"]=json!("B");
        assert!(form.commands(&frame).is_err());
        frame["hardwareId"]=json!("A");frame["supportedOptions"]=json!([]);
        assert!(form.commands(&frame).is_err());
    }
    #[test]
    fn experimental_wire_contract() {
        let mut form = Options::default();
        let old = json!({});
        assert!(form.commands(&old).unwrap().is_empty());
        for (i, expected) in [
            "data-plane-accel",
            "station-wifi6",
            "coex-plan",
            "fast-unlock",
            "high-throughput",
        ]
        .iter()
        .enumerate()
        {
            form.flags[i] = Some(true);
            assert_eq!(
                form.commands(&old).unwrap(),
                [json!({"do":expected,"on":true})]
            );
            assert!(form.commands(&json!({"supportedOptions":[]})).is_err());
            assert!(form
                .commands(&json!({"supportedOptions":[FLAGS[i].0]}))
                .is_ok());
            let mut state = old.clone();
            state[FLAGS[i].0] = json!(true);
            assert!(form.commands(&state).unwrap().is_empty());
            form.flags[i] = Some(false);
            assert_eq!(
                form.commands(&state).unwrap(),
                [json!({"do":expected,"on":false})]
            );
            form.flags[i] = None;
        }
        for ch in CHANNELS {
            form.channel = Some(ch);
            let frame = json!({"pinChannel":if ch==0{6}else{0}});
            assert_eq!(
                form.commands(&frame).unwrap(),
                [json!({"do":"pin-channel","channel":ch})]
            );
        }
        form.channel = Some(36);
        assert!(form.commands(&old).is_err());
    }
    #[test]
    fn selected_card_and_model_do_not_follow_list_order() {
        let mut s = crate::live::Snapshot::default();
        s.wifi = json!({"manualCard":"two","manualModel":"m2"});
        s.cards =
            json!({"candidates":[{"hw":"one"},{"hw":"two"}],"models":[{"key":"m1"},{"key":"m2"}]});
        let mut form = Options::default();
        assert_eq!(
            form.manual(&s),
            Some(json!({"do":"card-manual","hw":"two","model":"m2"}))
        );
        form.card = Some("one".into());
        form.model = Some("m1".into());
        s.cards["candidates"].as_array_mut().unwrap().reverse();
        assert_eq!(
            form.manual(&s),
            Some(json!({"do":"card-manual","hw":"one","model":"m1"}))
        );
        s.cards["models"] = json!([]);
        assert!(form.manual(&s).is_none());
    }

    #[test]
    fn dedicated_interfaces_display_fields_and_only_explicit_eligible_selection() {
        let cards = json!({
            "interfaces": [
                {"instanceId":"PCI\\VEN_8086&DEV_272B\\BE","interface":"PCIe Wi-Fi (Netwaw18)","model":"Killer BE200","location":"PCI:slot=0","network":"online","driver":"Netwaw18","eligible":false,"selected":false,"held":false},
                {"instanceId":"USB\\VID_0E8D&PID_7612\\CARD-A","containerId":"container-a","interface":"USB interface (WinUSB)","model":"MediaTek MT7612U","location":"USB:bus=2;port_chain=[1, 3]","network":"offline","driver":"WinUSB","eligible":true,"selected":false,"held":false,"serial":null},
                {"instanceId":"USB\\VID_0E8D&PID_7612\\CARD-B","containerId":"container-b","interface":"USB interface (WinUSB)","model":"MediaTek MT7612U","location":"USB:bus=2;port_chain=[1, 5]","network":"offline","driver":"WinUSB","eligible":true,"selected":true,"held":true,"serial":"SN-B"}
            ],
            "airdrop": {"selected":{"instanceId":"USB\\VID_0E8D&PID_7612\\CARD-B"},"held":{"instanceId":"USB\\VID_0E8D&PID_7612\\CARD-B"},"transferBusy":false,"paused":null}
        });
        let rows = super::dedicated_rows(&cards);
        assert_eq!(rows.len(), 3);
        assert!(rows[0].command().is_none(), "BE200 must never be selectable");
        assert!(rows[0].detail().contains("network=online"));
        assert!(rows[0].identity_line().contains("VEN_8086"));
        assert!(!rows[0].eligible);
        assert!(rows[1].title().contains("MediaTek MT7612U"));
        assert!(rows[1].detail().contains("location=USB:bus=2;port_chain=[1, 3]"));
        assert!(rows[1].detail().contains("network=offline"));
        assert!(rows[1].detail().contains("driver=WinUSB"));
        let a = rows[1].command().unwrap();
        let b = rows[2].command().unwrap();
        assert_eq!(a["do"], "card-manual");
        assert_eq!(a["instanceId"], "USB\\VID_0E8D&PID_7612\\CARD-A");
        assert_eq!(a["containerId"], "container-a");
        assert_eq!(a["location"], "USB:bus=2;port_chain=[1, 3]");
        assert_eq!(b["instanceId"], "USB\\VID_0E8D&PID_7612\\CARD-B");
        assert_eq!(b["serial"], "SN-B");
        assert_ne!(a["instanceId"], b["instanceId"]);
        let empty_wifi = json!({});
        let airdrop = super::dedicated_state(&cards, &empty_wifi);
        assert!(super::dedicated_status(airdrop).contains("CARD-B"));
        let paused = json!({"paused":"cardMissing","pauseDetail":"selected card missing"});
        assert!(super::dedicated_status(&paused).contains("selected card missing"));
        assert!(!super::dedicated_status(&json!({"transferBusy":true})).is_empty());
        assert!(!super::dedicated_status(&json!({"suspended":true})).is_empty());
        assert!(super::dedicated_rows(&json!({})).is_empty());
    }
}

/// One row of the dedicated AirDrop card list from the service `cards` reply.
/// Selection is only ever produced by an explicit user click on an eligible row;
/// there is deliberately no "first row" fallback.
#[derive(Clone, Debug, PartialEq, Eq)]
pub(super) struct DedicatedRow {
    pub instance_id: String,
    pub container_id: Option<String>,
    pub interface: String,
    pub model: String,
    pub location: String,
    pub network: String,
    pub driver: String,
    pub eligible: bool,
    pub selected: bool,
    pub held: bool,
    pub serial: Option<String>,
}

impl DedicatedRow {
    /// Exact explicit-instance selection command, never VID/PID or list index.
    pub fn command(&self) -> Option<Value> {
        if !self.eligible || self.instance_id.trim().is_empty() {
            return None;
        }
        let mut cmd = json!({"do": "card-manual", "instanceId": self.instance_id});
        if let Some(container) = self.container_id.as_deref().filter(|v| !v.trim().is_empty()) {
            cmd["containerId"] = json!(container);
        }
        if !self.location.trim().is_empty() {
            cmd["location"] = json!(self.location);
        }
        if let Some(serial) = self.serial.as_deref().filter(|v| !v.trim().is_empty()) {
            cmd["serial"] = json!(serial);
        }
        Some(cmd)
    }
    pub fn title(&self) -> String {
        let prefix = if self.held {
            "● "
        } else if self.selected {
            "○ "
        } else {
            ""
        };
        format!("{prefix}{} · {}", self.model, self.interface)
    }
    pub fn detail(&self) -> String {
        format!(
            "location={} · network={} · driver={}",
            if self.location.is_empty() { "unknown" } else { self.location.as_str() },
            if self.network.is_empty() { "unknown" } else { self.network.as_str() },
            if self.driver.is_empty() { "unknown" } else { self.driver.as_str() },
        )
    }
    pub fn identity_line(&self) -> String {
        let eligibility = if self.eligible {
            String::new()
        } else {
            format!(" · {}", L::t("set.airdrop.ineligible"))
        };
        format!("instance={}{eligibility}", self.instance_id)
    }
}

fn dedicated_rows(cards: &Value) -> Vec<DedicatedRow> {
    cards["interfaces"]
        .as_array()
        .into_iter()
        .flatten()
        .filter_map(|item| {
            let instance_id = item["instanceId"].as_str()?.trim();
            if instance_id.is_empty() {
                return None;
            }
            Some(DedicatedRow {
                instance_id: instance_id.to_owned(),
                container_id: item["containerId"].as_str().map(str::to_owned),
                interface: item["interface"].as_str().unwrap_or_default().to_owned(),
                model: item["model"].as_str().unwrap_or_default().to_owned(),
                location: item["location"].as_str().unwrap_or_default().to_owned(),
                network: item["network"].as_str().unwrap_or("unknown").to_owned(),
                driver: item["driver"].as_str().unwrap_or_default().to_owned(),
                eligible: item["eligible"] == true,
                selected: item["selected"] == true,
                held: item["held"] == true,
                serial: item["serial"].as_str().map(str::to_owned),
            })
        })
        .collect()
}

fn dedicated_state<'a>(cards: &'a Value, wifi: &'a Value) -> &'a Value {
    // Live state snapshots update continuously; fall back to the latest cards
    // reply when the state watcher has not delivered an airdrop block yet.
    if wifi["airdrop"].is_object() {
        &wifi["airdrop"]
    } else {
        &cards["airdrop"]
    }
}

fn dedicated_status(airdrop: &Value) -> String {
    if let Some(reason) = airdrop["paused"].as_str().filter(|v| !v.is_empty()) {
        let detail = airdrop["pauseDetail"].as_str().unwrap_or_default();
        let detail = if detail.is_empty() { reason } else { detail };
        return L::f("set.airdrop.paused", &[&detail]);
    }
    if airdrop["transferBusy"] == true {
        return L::t("set.airdrop.busy");
    }
    if airdrop["suspended"] == true {
        return L::t("set.airdrop.suspended");
    }
    if let Some(instance) = airdrop["held"]["instanceId"].as_str().filter(|v| !v.is_empty()) {
        return L::f("set.airdrop.held", &[&instance]);
    }
    if let Some(instance) = airdrop["selected"]["instanceId"].as_str().filter(|v| !v.is_empty()) {
        return L::f("set.airdrop.selected", &[&instance]);
    }
    L::t("set.airdrop.none")
}

#[derive(Clone, Default)]
pub struct Options {
    pub open: Option<usize>,
    card: Option<String>,
    model: Option<String>,
    flags: [Option<bool>; 5],
    hardware_id: Option<String>,
    transfer: Value,
    channel: Option<u64>,
    width: Option<(String, u64)>,
    pending: bool,
}
fn supported(frame: &Value, key: &str) -> bool {
    !frame.is_null()
        && frame["supportedOptions"]
            .as_array()
            .is_none_or(|list| list.iter().any(|v| v == key))
}
fn current(frame: &Value, i: usize) -> bool {
    frame[FLAGS[i].0] == true
}
fn channel(frame: &Value) -> u64 {
    frame["pinChannel"].as_u64().unwrap_or_default()
}
fn widths(frame: &Value) -> Vec<u64> {
    let Some(rows) = frame["supportedWidths"].as_array() else { return vec![]; };
    [20, 40, 80].into_iter().filter(|n| rows.iter().any(|v|v.as_u64()==Some(*n))).collect()
}
fn choices(data: &Value, index: usize) -> Vec<(String, String)> {
    if index == 3 {
        let allowed = widths(data);
        if allowed.len() < 2 || data["hardwareId"].as_str().is_none_or(str::is_empty) {
            return vec![];
        }
        let mut rows = vec![("0".to_owned(), L::t("set.channelWidth.auto"))];
        rows.extend(allowed.into_iter().map(|n| (n.to_string(), format!("{n} MHz"))));
        return rows;
    }
    if index == 2 {
        return CHANNELS
            .iter()
            .map(|n| {
                (
                    n.to_string(),
                    if *n == 0 {
                        L::t("set.pinChannel.auto")
                    } else {
                        n.to_string()
                    },
                )
            })
            .collect();
    }
    let (field, key) = if index == 0 {
        ("candidates", "hw")
    } else {
        ("models", "key")
    };
    data[field]
        .as_array()
        .into_iter()
        .flatten()
        .filter_map(|item| {
            let id = item[key].as_str().filter(|v| !v.is_empty())?;
            let name = item["name"]
                .as_str()
                .filter(|s| !s.is_empty())
                .unwrap_or(id);
            let title = if index == 0 {
                let tag = L::t(if item["recognized"] == true {
                    "set.card.recognized"
                } else {
                    "set.card.unrecognized"
                });
                format!("{} ({}) · {}", name, id.trim_start_matches("PCI\\"), tag)
            } else {
                name.to_owned()
            };
            Some((id.to_owned(), title))
        })
        .collect()
}
impl Options {
    fn matches(&self,frame:&Value,settings:&Value,transfer:&Value)->bool{
        settings.as_object().is_some_and(|values|values.iter().all(|(key,v)|{
            if let Some((p,k))=nekodrop_transfer::tuning::field(key){
                return self.transfer[p].get(k).unwrap_or(&transfer[p][k])==v
            }
            if key=="pinChannel"{return self.channel.unwrap_or_else(||channel(frame))==*v}
            FLAGS.iter().position(|(k,_)|k==key).is_some_and(|i|self.flags[i].unwrap_or_else(||current(frame,i))==*v)
        }))
    }
    fn stage(&mut self, frame:&Value, settings:&Value){
        for (key,v) in settings.as_object().into_iter().flatten(){
            if let Some((p,k))=nekodrop_transfer::tuning::field(key){
                self.transfer[p][k]=v.clone()
            }
        }
        self.hardware_id=frame["hardwareId"].as_str().map(str::to_owned);
        for (i,(k,_)) in FLAGS.iter().enumerate(){
            if let Some(v)=settings[*k].as_bool(){self.flags[i]=(v!=current(frame,i)).then_some(v)}
        }
        if let Some(ch)=settings["pinChannel"].as_u64(){self.channel=(ch!=channel(frame)).then_some(ch)}
    }
    fn selected(
        &self,
        state: &live::Snapshot,
        i: usize,
        choices: &[(String, String)],
    ) -> Option<usize> {
        let key = match i {
            0 => self
                .card
                .as_deref()
                .or_else(|| state.wifi["manualCard"].as_str()),
            1 => self
                .model
                .as_deref()
                .or_else(|| state.wifi["manualModel"].as_str()),
            3 => {
                let frame = &state.wifi;
                let width = self.width.as_ref().filter(|(card,_)|frame["hardwareId"]==card.as_str())
                    .map(|(_,w)|*w).or_else(||frame["channelWidth"].as_u64()).unwrap_or(0);
                return choices.iter().position(|(id,_)| id.parse::<u64>()==Ok(width));
            }
            _ => {
                return CHANNELS
                    .iter()
                    .position(|n| *n == self.channel.unwrap_or_else(|| channel(&state.wifi)))
            }
        };
        choices
            .iter()
            .position(|(id, _)| Some(id.as_str()) == key)
            .or_else(|| (i == 0 && self.card.is_none() && !choices.is_empty()).then_some(0))
    }
    fn manual(&self, state: &live::Snapshot) -> Option<Value> {
        let key = |i| {
            let rows = choices(&state.cards, i);
            self.selected(state, i, &rows).map(|n| rows[n].0.clone())
        };
        let hw = key(0)?;
        let model = key(1)?;
        Some(json!({"do":"card-manual","hw":hw,"model":model}))
    }
    pub fn commands(&self, wifi: &Value) -> Result<Vec<Value>, String> {
        if self.hardware_id.as_ref().is_some_and(|id|wifi["hardwareId"].as_str()!=Some(id.as_str())){
            return Err(L::t("mcp.invalid"))
        }
        let mut out = vec![];
        if self.transfer.is_object(){
            out.push(json!({"do":"experiment-transfer","hardwareId":self.hardware_id,"values":self.transfer}));
        }
        for (i, (key, action)) in FLAGS.iter().enumerate() {
            if let Some(value) = self.flags[i] {
                if !supported(wifi, key) {
                    return Err(L::t("set.card.stateChanged"));
                }
                if value != current(wifi, i) {
                    out.push(json!({"do":action,"on":value}))
                }
            }
        }
        if let Some(ch) = self.channel {
            if wifi.is_null() || !CHANNELS.contains(&ch) {
                return Err(L::t("set.pinChannel.invalid"));
            }
            if ch != channel(wifi) {
                out.push(json!({"do":"pin-channel","channel":ch}))
            }
        }
        if let Some((card, width)) = &self.width {
            let allowed = widths(wifi);
            if wifi["hardwareId"] != card.as_str() || allowed.len() < 2
                || (*width != 0 && !allowed.contains(width)) {
                return Err(L::t("set.card.stateChanged"));
            }
            if wifi["channelWidth"].as_u64().unwrap_or(0) != *width {
                out.push(json!({"do":"channel-width","width":width,"card":card}));
            }
        }
        Ok(out)
    }
}
fn copy(x: f32, y: f32, width: f32, h: f32, text: String) -> Div {
    at(x, y, width, h)
        .text_size(px(12.))
        .line_height(px(16.))
        .text_color(rgb(SUB))
        .child(text)
}
impl Ui {
    pub fn fetch_cards(&mut self) {
        if self.prefs.hardware.pending {return;}
        self.dispatch(live::Action::Service(json!({"do":"cards"})))
    }
    /// Sends one `card-manual` frame, then asks the service for the card list
    /// again so the page echoes the choice the service actually accepted
    /// instead of the local one. The reply for both arrives as `service.cards` /
    /// `service.card-manual` events, which set `state.cards` and `card_message`.
    fn send_card(&mut self, cx: &mut Context<Self>, cmd: Value) {
        if self.prefs.hardware.pending {
            return;
        }
        let Some(l) = self.live.clone() else {
            self.prefs.message = L::t("status.noService");
            return;
        };
        self.prefs.hardware.pending = true;
        self.prefs.message.clear();
        cx.spawn(async move |weak, cx| {
            let result = l
                .request("hardware_options", json!([cmd, {"do":"cards"}]))
                .await;
            let _ = weak.update(cx, |ui, cx| {
                ui.prefs.hardware.pending = false;
                if let Err(e) = result {
                    ui.prefs.message = e
                }
                cx.notify()
            });
        })
        .detach();
    }
    fn combo(&self, i: usize, x: f32, y: f32, width: f32, cx: &mut Context<Self>) -> Div {
        let rows = choices(if i == 3 { &self.state.wifi } else { &self.state.cards }, i);
        let selected = self.prefs.hardware.selected(&self.state, i, &rows);
        let text = selected.map(|n| rows[n].1.clone()).unwrap_or_default();
        let control = panel(x, y, width, 28., 6., BG)
            .child(
                at(10., 0., width - 34., 26.)
                    .flex()
                    .items_center()
                    .child(label(text, 12., INK).max_w(px(width - 34.)).truncate()),
            )
            .child(icon(width - 17., 14., "\u{e70d}", 8., SUB));
        if rows.is_empty() || i == 2 && self.state.wifi.is_null() {
            return control.opacity(0.55);
        }
        div().child(click(control, 80200 + i, cx, move |s, _, _| {
            s.prefs.hardware.open = Some(i)
        }))
    }
    fn picker(
        &self,
        root: Div,
        i: usize,
        x: f32,
        y: f32,
        width: f32,
        extent: f32,
        cx: &mut Context<Self>,
    ) -> Div {
        let rows = choices(if i == 3 { &self.state.wifi } else { &self.state.cards }, i);
        let selected = self.prefs.hardware.selected(&self.state, i, &rows);
        let height = (rows.len() as f32 * 30. + 6.).min(240.);
        let offset = -f32::from(self.scroll.offset().y);
        let top = if y + 32. + height > offset + 582. {
            y - 4. - height
        } else {
            y + 32.
        };
        let mut body = div()
            .relative()
            .w_full()
            .h(px(rows.len() as f32 * 30. + 4.))
            .flex_shrink_0();
        for (n, (id, name)) in rows.into_iter().enumerate() {
            let active = selected == Some(n);
            let row = at(3., 2. + n as f32 * 30., width - 9., 30.)
                .rounded(px(5.))
                .when(active, |v| v.bg(rgb(TINT)))
                .when(!active, |v| v.hover(|s| s.bg(rgb(TINT))))
                .child(txt(
                    8.,
                    15.,
                    width - 23.,
                    name,
                    12.,
                    if active { TEAL } else { INK },
                ));
            body = body.child(press(row, 81000 + n, cx, move |s, _, cx| {
                {
                    let o = &mut s.prefs.hardware;
                    match i {
                        0 => o.card = Some(id.clone()),
                        1 => o.model = Some(id.clone()),
                        3 => {
                            let frame = &s.state.wifi;
                            o.width = frame["hardwareId"].as_str().zip(id.parse::<u64>().ok())
                                .filter(|(_,w)|frame["channelWidth"].as_u64().unwrap_or(0)!=*w)
                                .map(|(card,w)|(card.to_owned(),w));
                        }
                        _ => o.channel = id.parse().ok(),
                    }
                    o.open = None;
                }
                s.prefs.message.clear();
                // A card and a model are only meaningful as a pair, so picking
                // either one applies the pair as soon as both resolve.
                let cmd = if i < 2 {
                    s.prefs.hardware.manual(&s.state)
                } else {
                    None
                };
                if let Some(cmd) = cmd {
                    s.send_card(cx, cmd)
                }
            }))
        }
        root.child(at(0., 0., 560., extent).occlude().on_mouse_down(
            MouseButton::Left,
            cx.listener(|s, _, _, cx| {
                s.prefs.hardware.open = None;
                cx.notify()
            }),
        ))
        .child(
            panel(x, top, width, height, 7., CARD)
                .occlude()
                .shadow(motion::popup_shadow(1.))
                .id(("hardware-options", i))
                .overflow_y_scroll()
                .on_scroll_wheel(cx.listener(|_, _, _, cx| cx.stop_propagation()))
                .child(body),
        )
    }
    pub fn hardware_page(&self, cx: &mut Context<Self>) -> Div {
        let frame = &self.state.wifi;
        let options = &self.prefs.hardware;
        let card = frame["card"].as_str().unwrap_or_default();
        let found = !card.is_empty();
        let manual = frame["manualCard"].as_str().is_some_and(|s| !s.is_empty());
        let airdrop_state = dedicated_state(&self.state.cards, &self.state.wifi);
        let dedicated_mode = airdrop_state["required"] == true;
        // In dedicated AirDrop mode the legacy hardware-id/model picker is
        // hidden; only explicit interface instance selection is allowed.
        let show = (!found || manual) && !dedicated_mode;
        let status = if !found {
            L::t("set.card.none")
        } else if manual {
            L::f("set.card.manual", &[&card])
        } else {
            card.to_owned()
        };
        let hint=thai::wrap(cx,L::t("set.card.hint"),488.,12.);
        let hint_h=forms::height(cx,&hint,488.);
        let has_width = !choices(frame, 3).is_empty();
        let mut tuning = div();
        let mut row_y = [0.; 2];
        let mut top = 29.;
        for (n, key) in ["set.pinChannel", "set.channelWidth"].into_iter().enumerate() {
            if n == 1 && !has_width { break; }
            if n == 1 {
                tuning = tuning.child(at(31.,top,490.,1.).bg(rgb(EDGE)));
                top += 13.;
            }
            let hint = forms::wrap_hint(cx, L::t(&format!("{key}.short")), 330.);
            let lines = wrapped_height(cx, &hint, 330., 12.).max(17.) * 16. / 17.;
            let height = 24. + lines;
            row_y[n] = top + (height - 28.) / 2.;
            tuning = tuning
                .child(txt(31., top + 8., 334., L::t(key), 13., INK))
                .child(copy(31., top + 23., 330., lines, hint))
                .child(self.combo(n + 2, 377., row_y[n], 144., cx));
            top += height + 14.;
        }
        // Shift the full adapter section, including its manual pickers, as one unit.
        let shift = top - 16. + 12.;
        let combo_top=96.+hint_h;
        let manual_h=combo_top+108.+if !self.state.card_message.is_empty() || frame.is_null() || self.state.cards["candidates"].as_array().is_some_and(Vec::is_empty){32.}else{0.};
        let combo_top = combo_top + shift;
        let mut d = div()
            .relative()
            .w_full()
            .child(panel(16.,16.,520.,top-16.,8.,CARD))
            .child(tuning)
            .child(panel(
                16.,
                shift + 16.,
                520.,
                if show { manual_h } else { 84. },
                8.,
                CARD,
            ))
            .child(strong(txt(31., shift + 40., 316., L::t("set.card"), 13., INK)))
            .child(
                at(415., shift + 30., 106., 20.).flex().justify_end().child(
                    label(
                        L::t(if found {
                            "set.card.detectedBadge"
                        } else {
                            "set.card.unrecognized"
                        }),
                        11.,
                        if found { GREEN } else { SUB },
                    )
                    .rounded_full()
                    .bg(rgb(if found { 0xdff6dd } else { BG }))
                    .px(px(8.)),
                ),
            )
            .child(txt(31., shift + 67., 490., status, 13., SUB));
        if show {
            let msg = if frame.is_null() {
                L::t("status.noService")
            } else if !self.state.card_message.is_empty() {
                self.state.card_message.clone()
            } else if self.state.cards["candidates"]
                .as_array()
                .is_some_and(Vec::is_empty)
            {
                L::t("set.card.nolist")
            } else {
                String::new()
            };
            d = d
                .child(forms::note(32.,shift+84.,488.,hint_h,hint))
                .child(self.combo(0,32.,combo_top,488.,cx))
                .child(self.combo(1,32.,combo_top+36.,488.,cx))
                .child(click(
                    button(32.,combo_top+76.,160.,32., L::t("set.card.apply"), true),
                    80301,
                    cx,
                    |s, _, cx| {
                        let Some(cmd) = s.prefs.hardware.manual(&s.state) else {
                            s.prefs.message = L::t("set.card.pick");
                            return;
                        };
                        s.send_card(cx, cmd)
                    },
                ))
                .child(click(
                    button(200.,combo_top+76.,132.,32., L::t("set.card.auto"), false),
                    80302,
                    cx,
                    |s, _, cx| {
                        s.prefs.hardware.card = None;
                        s.prefs.hardware.model = None;
                        s.send_card(cx, json!({"do":"card-manual","hw":"","model":""}))
                    },
                ))
                .child(txt(32.,combo_top+128.,488.,msg,12.,SUB));
        }
        let base=shift+if show{manual_h+28.}else{112.};
        let mut y = base + 43.;
        let mut controls = div().child(strong(txt(
            31.,
            base + 24.,
            460.,
            L::t("set.experimental"),
            13.,
            INK,
        )));
        if FLAGS.iter().any(|(key, _)| !supported(frame, key)) {
            controls = controls.child(txt(
                31.,
                y + 7.,
                488.,
                L::t("set.optionsUnsupported"),
                12.,
                SUB,
            ));
            y += 28.;
        }
        for (i, (key, _)) in FLAGS.iter().enumerate() {
            let enabled = supported(frame, key);
            let title = L::t(&format!("set.{key}"));
            let hint = forms::wrap_hint(cx, L::t(&format!("set.{key}.short")), 432.);
            let lines = wrapped_height(cx, &hint, 432., 12.).max(17.) * 16. / 17.;
            let height = lines + 24.;
            let on = options.flags[i].unwrap_or_else(|| current(frame, i));
            let toggle = pages::toggle(482., y + height / 2. - 10., on,self.still);
            let mut row = div()
                .child(txt(31., y + 8., 438., title, 13., INK))
                .child(copy(31., y + 24., 432., lines, hint));
            if enabled {
                row = row.child(click(toggle, 80400 + i, cx, move |s, _, _| {
                    s.prefs.hardware.flags[i] = (!on != current(&s.state.wifi, i)).then_some(!on)
                }))
            } else {
                row = row.child(toggle).opacity(0.5)
            }
            controls = controls
                .child(row)
                .child(at(31., y + height + 12., 490., 1.).bg(rgb(EDGE)));
            y += height + 28.;
        }
        for (i,(pack,feature)) in self.prefs.installed["experiments"].as_array().into_iter().flatten()
            .filter(|p|p["hardware"].as_array().is_some_and(|a|a.iter().any(|id|id==&frame["hardwareId"])))
            .flat_map(|p|p["features"].as_array().into_iter().flatten().map(move|f|(p,f))).enumerate(){
            let Some(bindings)=feature["on"].as_object() else{continue};
            let enabled=bindings.keys().all(|k|k=="pinChannel"||nekodrop_transfer::tuning::field(k).is_some()||frame["supportedOptions"].as_array().is_some_and(|a|a.iter().any(|v|v==k)));
            let on=options.matches(frame,&feature["on"],&self.state.mcp.buffers);
            let action=feature[if on{"off"}else{"on"}].clone();
            let title=feature["name"].as_str().unwrap_or_default().to_string();
            let hint=forms::wrap_hint(cx,format!("{} · {} · {}",pack["author"].as_str().unwrap_or_default(),feature["hint"].as_str().unwrap_or_default(),bindings.iter().map(|(k,v)|{
                let label=if let Some((_,field))=nekodrop_transfer::tuning::field(k){
                    format!("{}: {} → {} {}",k,feature["off"][k],v,if nekodrop_transfer::tuning::unit(field)=="KiB"{"KiB"}else{""})
                }else if k=="pinChannel"{
                    format!("{}: {} → {}",L::t("set.pinChannel"),feature["off"][k],v)
                }else{
                    format!("{} {}",L::t(&format!("set.{k}")),if v==true{"✓"}else{"×"})
                };label
            }).collect::<Vec<_>>().join(" + ")),432.);
            let lines=wrapped_height(cx,&hint,432.,12.).max(17.)*16./17.;
            let height=lines+24.;
            let toggle=pages::toggle(482.,y+height/2.-10.,on,self.still);
            let mut row=div().child(txt(31.,y+8.,438.,title,13.,INK)).child(copy(31.,y+24.,432.,lines,hint));
            let hw=frame["hardwareId"].clone();
            if enabled{
                row=row.child(click(toggle,124000+i,cx,move|s,_,_|{
                    if s.state.wifi["hardwareId"]==hw{s.prefs.hardware.stage(&s.state.wifi,&action);}
                }))
            }else{row=row.child(toggle).opacity(0.5)}
            controls=controls.child(row).child(at(31.,y+height+12.,490.,1.).bg(rgb(EDGE)));
            y+=height+28.;
        }
        y -= 8.;
        let mut extent = y + 16.;
        d = d
            .h(px(extent))
            .child(panel(16., base, 520., y - base, 8., CARD))
            .child(controls);
        // Dedicated USB AirDrop card selector backed by real service
        // `cards/interfaces/airdrop`. It never selects a row automatically.
        let dedicated = dedicated_rows(&self.state.cards);
        let airdrop = airdrop_state;
        if !dedicated.is_empty() || airdrop.is_object() {
            let row_h = 58.;
            let top = extent + 12.;
            let message = self.state.card_message.clone();
            let extra = if message.is_empty() { 0. } else { 22. };
            let rows_top = top + 84. + extra;
            let height = 84. + extra + dedicated.len() as f32 * row_h + 16.;
            let paused = airdrop["paused"].as_str().is_some_and(|s| !s.is_empty())
                || airdrop["suspended"] == true;
            let busy = airdrop["transferBusy"] == true;
            let mut block = div()
                .child(strong(txt(31., top + 24., 460., L::t("set.airdrop"), 13., INK)))
                .child(txt(
                    31.,
                    top + 45.,
                    490.,
                    dedicated_status(airdrop),
                    12.,
                    if paused || busy { 0xb42318 } else { SUB },
                ))
                .child(copy(31., top + 62., 488., 16., L::t("set.airdrop.hint")));
            if !message.is_empty() {
                block = block.child(txt(31., top + 80., 488., message, 11., 0xb42318));
            }
            for (n, row) in dedicated.iter().enumerate() {
                let ry = rows_top + n as f32 * row_h;
                let mut line = div()
                    .child(at(31., ry, 488., 1.).bg(rgb(EDGE)))
                    .child(txt(
                        31.,
                        ry + 8.,
                        370.,
                        row.title(),
                        12.,
                        if row.held || row.selected { TEAL } else { INK },
                    ))
                    .child(txt(31., ry + 24., 370., row.detail(), 11., SUB))
                    .child(txt(31., ry + 40., 370., row.identity_line(), 10., SUB));
                if let Some(cmd) = row.command() {
                    let label = L::t(if paused || row.selected {
                        "set.airdrop.reselect"
                    } else {
                        "set.airdrop.select"
                    });
                    line = line.child(click(
                        button(412., ry + 14., 96., 28., label, row.eligible),
                        80500 + n,
                        cx,
                        move |s, _, cx| {
                            s.send_card(cx, cmd.clone());
                        },
                    ));
                } else {
                    line = line.child(
                        button(412., ry + 14., 96., 28., L::t("set.airdrop.unavailable"), false)
                            .opacity(0.45),
                    );
                }
                block = block.child(line);
            }
            d = d
                .child(panel(16., top, 520., height, 8., CARD))
                .child(block);
            extent = top + height + 16.;
            d = d.h(px(extent));
        }
        if let Some(i) = options.open {
            if i == 2 || (i == 3 && has_width) {
                return self.picker(d, i, 377., row_y[i-2], 144., extent, cx);
            }
            if show && i < 2 {
                return self.picker(d, i,32.,combo_top+36.*i as f32,488., extent, cx);
            }
        }
        d
    }
}

// SPDX-License-Identifier: GPL-2.0-only
//! One compositor backdrop per window. The other surfaces are ordinary GPUI
//! fills, not nested blur passes. Never fade a parent containing text/controls.
use super::*;
use nekodrop_win_shell::{chrome, contract::NativeThemeTokens};
use serde_json::Value;
use std::cell::Cell;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Mode {
    #[default]
    Solid,
    Mica,
    Tabbed,
    Acrylic,
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Style {
    pub mode: Mode,
    pub dark: bool,
    corners: &'static str,
    // Transparency is off or missing, though the theme would use it. The solid
    // surfaces then carry the depth a backdrop would have given.
    fallback: bool,
}

impl Style {
    pub fn resolve(t: &Value, dark: bool, enabled: bool) -> Self {
        let name = t["chrome"]["backdrop"]
            .as_str()
            .or_else(|| t["backdrop"].as_str());
        // The panel floats over other windows, so blur is the default for every
        // window. A pack that names Mica, Mica Alt or solid keeps it.
        let wished = match name {
            _ if t["base"] == "framed" => Mode::Solid,
            Some("acrylic") | None => Mode::Acrylic,
            Some("tabbed") => Mode::Tabbed,
            Some("mica") => Mode::Mica,
            _ => Mode::Solid,
        };
        let mode = if enabled { wished } else { Mode::Solid };
        let corners = match t["chrome"]["corners"].as_str() {
            Some("square") => "square",
            Some("roundSmall") => "roundSmall",
            _ => "round",
        };
        Self {
            mode,
            dark,
            corners,
            fallback: mode != wished,
        }
    }

    pub fn apply(self, t: &mut NativeThemeTokens) {
        t.use_mica = self.mode != Mode::Solid;
        t.backdrop_mode = match self.mode {
            Mode::Solid => "solid",
            Mode::Mica => "mica",
            Mode::Tabbed => "tabbed",
            Mode::Acrylic => "acrylic",
        }
        .into();
        t.window_corners = self.corners.into();
    }
}

// Read on the existing system theme tick, not on every animation frame.
pub fn supported() -> bool {
    use windows_sys::Win32::UI::{
        Accessibility::{HCF_HIGHCONTRASTON, HIGHCONTRASTW},
        WindowsAndMessaging::{SPI_GETHIGHCONTRAST, SystemParametersInfoW},
    };
    if std::env::var("GPUI_DISABLE_DIRECT_COMPOSITION").is_ok_and(|v| v == "1" || v == "true")
        || !chrome::backdrop_allowed(
            chrome::windows_build_number(),
            chrome::transparency_enabled(),
            chrome::accent_on_title_bars(),
        )
    {
        return false;
    }
    let mut hc: HIGHCONTRASTW = unsafe { std::mem::zeroed() };
    hc.cbSize = std::mem::size_of::<HIGHCONTRASTW>() as u32;
    unsafe {
        SystemParametersInfoW(
            SPI_GETHIGHCONTRAST,
            hc.cbSize,
            (&mut hc as *mut HIGHCONTRASTW).cast(),
            0,
        ) != 0
            && hc.dwFlags & HCF_HIGHCONTRASTON == 0
    }
}

/// Whether windows of the current theme are drawn over a blurred desktop.
pub fn blurred() -> bool {
    skin::style().mode == Mode::Acrylic
}

fn sync(w: &Window, style: Style, tint: Rgba) -> Mode {
    let hwnd = placement::handle(w);
    if hwnd == 0 {
        return Mode::Solid;
    }
    let mut native = NativeThemeTokens::fluent(style.dark);
    style.apply(&mut native);
    // Do not stack the GPUI acrylic accent policy over the DWM backdrop.
    w.set_background_appearance(WindowBackgroundAppearance::Opaque);
    if style.mode == Mode::Acrylic {
        native.use_mica = false;
        chrome::sync_window_chrome(hwnd, &native);
        w.set_background_appearance(WindowBackgroundAppearance::Blurred);
        // GPUI asks for an untinted blur. Give the tint to the compositor and
        // draw none: GPUI adds up destination alpha, so anything half
        // transparent over a tinted root came out darker than it should.
        let byte = |v: f32| (v.clamp(0., 1.) * 255.).round() as u8;
        let tint = [byte(tint.r), byte(tint.g), byte(tint.b), byte(wash(style.dark))];
        if !chrome::set_acrylic_tint(hwnd, tint) {
            w.set_background_appearance(WindowBackgroundAppearance::Opaque);
            return Mode::Solid;
        }
        return Mode::Acrylic;
    }
    if chrome::sync_window_chrome(hwnd, &native) {
        style.mode
    } else {
        Mode::Solid
    }
}

pub fn background(w: &mut Window, cx: &mut App) -> Background {
    let style = skin::style();
    let base = rgb(BG);
    // This state belongs to the rendered window (never a reused HWND). Reapply
    // only on a material or palette transition, even while radar animates.
    let cache = w.use_keyed_state("nekodrop-backdrop", cx, |_, _| Cell::new(None));
    let applied = cache.read(cx);
    let mode = match applied.get() {
        Some((previous, tint, mode)) if previous == style && tint == base => mode,
        _ => {
            let mode = sync(w, style, base);
            applied.set(Some((style, base, mode)));
            mode
        }
    };
    if mode != Mode::Solid {
        // The compositor tints both Mica and the blur.
        return solid_background(Rgba { a: 0., ..base });
    }
    if !style.fallback {
        return solid_background(base);
    }
    // Light from above and a breath of the accent below, so the cards still
    // stand off the window on Windows 10 or with transparency switched off.
    let (top, bottom) = solid_wash(base, rgb(TEAL), style.dark);
    linear_gradient(180., linear_color_stop(top, 0.), linear_color_stop(bottom, 1.))
}

fn solid_wash(base: Rgba, accent: Rgba, dark: bool) -> (Rgba, Rgba) {
    let mix = |to: Rgba, k: f32| Rgba {
        r: base.r + (to.r - base.r) * k,
        g: base.g + (to.g - base.g) * k,
        b: base.b + (to.b - base.b) * k,
        a: 1.,
    };
    let white = Rgba { r: 1., g: 1., b: 1., a: 1. };
    if dark { (mix(white, 0.035), mix(accent, 0.035)) } else { (mix(white, 0.45), mix(accent, 0.06)) }
}

/// How much of the blur the tint covers. Text sits directly on it in places:
/// at these values it stays readable over a black or a white wallpaper.
fn wash(dark: bool) -> f32 {
    if dark { 0.8 } else { 0.76 }
}

pub fn surface(key: u32) -> Background {
    let style = skin::style();
    let mut base = rgb(key);
    let solid = style.mode == Mode::Solid;
    if solid && !style.fallback || !matches!(key, CARD | PANEL) {
        return solid_background(base);
    }
    // A single fill per surface. The falloff is intentionally subtle so
    // neighbouring cards don't look like separate panes of coloured glass.
    let mut top = base;
    let amount = if style.dark { 0.012 } else { 0.34 };
    top.r += (1. - base.r) * amount;
    top.g += (1. - base.g) * amount;
    top.b += (1. - base.b) * amount;
    if !solid {
        top.a = 0.98;
        base.a = if key == PANEL { 0.945 } else { 0.93 };
    }
    linear_gradient(
        160.,
        linear_color_stop(top, 0.),
        linear_color_stop(base, 1.),
    )
}

#[cfg(test)]
mod tests {
    use super::{Mode, NativeThemeTokens, Rgba, Style, skin, solid_wash, wash};
    use serde_json::json;
    #[test]
    fn every_window_blurs_unless_the_pack_says_otherwise() {
        for (t, mode) in [
            (json!({}), Mode::Acrylic),
            (json!({"backdrop":"mica"}), Mode::Mica),
            (json!({"backdrop":"tabbed"}), Mode::Tabbed),
            (json!({"backdrop":"solid"}), Mode::Solid),
            (json!({"backdrop":"acrylic"}), Mode::Acrylic),
            (json!({"backdrop":"other"}), Mode::Solid),
            (json!({"base":"framed"}), Mode::Solid),
        ] {
            assert_eq!(Style::resolve(&t, false, true).mode, mode);
            // Only a theme that lost its backdrop gets the shaded solid.
            assert!(!Style::resolve(&t, false, true).fallback);
            assert_eq!(Style::resolve(&t, false, false).fallback, mode != Mode::Solid);
        }
        for dark in [false, true] {
            assert!((0.7..=0.8).contains(&wash(dark)));
        }
    }
    #[test]
    fn solid_fallback_is_opaque_and_barely_shaded() {
        let grey = |v: f32| Rgba { r: v, g: v, b: v, a: 1. };
        let accent = Rgba { r: 0., g: 0.5, b: 0.5, a: 1. };
        for (base, dark) in [(grey(0.95), false), (grey(0.12), true)] {
            let (top, bottom) = solid_wash(base, accent, dark);
            for c in [top, bottom] {
                assert_eq!(c.a, 1.);
                assert!((c.r - base.r).abs() < 0.07 && (c.g - base.g).abs() < 0.07);
            }
            assert!(top.r > bottom.r);
        }
    }
    #[test]
    fn builtins_and_overrides_respect_system_policy() {
        for t in skin::builtins() {
            let expected = match skin::id(&t) {
                "ink" | "comic" => Mode::Solid,
                _ => Mode::Acrylic,
            };
            assert_eq!(Style::resolve(&t, false, true).mode, expected);
            assert_eq!(Style::resolve(&t, true, false).mode, Mode::Solid);
        }
        let custom =
            json!({"backdrop":"solid","chrome":{"backdrop":"tabbed","corners":"roundSmall"}});
        let mut native = NativeThemeTokens::fluent(true);
        Style::resolve(&custom, true, true).apply(&mut native);
        assert_eq!(native.backdrop_mode, "tabbed");
        assert_eq!(native.window_corners, "roundSmall");
        assert!(native.use_mica);
        Style::resolve(&custom, true, false).apply(&mut native);
        assert!(!native.use_mica);
        assert_eq!(native.backdrop_mode, "solid");
    }
}

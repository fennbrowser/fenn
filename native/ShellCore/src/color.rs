/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

//! Colour harmony for theme glows, in OKLab (Björn Ottosson), so hue
//! rotations keep lightness and chroma.
//!
//! Pure functions over 8-bit sRGB. Moved from `native/WinUIPane/ThemeGlow.h`
//! unchanged in behaviour; the presenter keeps only rendering (backdrops,
//! brushes, composition). Results are opaque: alpha is the caller's.

use std::f64::consts::PI;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ShellRgb {
    pub r: u8,
    pub g: u8,
    pub b: u8,
}

#[derive(Clone, Copy, Debug)]
struct Lab {
    l: f64,
    a: f64,
    b: f64,
}

/// IEEE 754 remainder (C's `remainder`): the quotient rounds to nearest, ties
/// to even, so the result lies in [-y/2, y/2].
fn remainder(x: f64, y: f64) -> f64 {
    x - y * (x / y).round_ties_even()
}

fn to_linear(c: f64) -> f64 {
    if c <= 0.04045 {
        c / 12.92
    } else {
        ((c + 0.055) / 1.055).powf(2.4)
    }
}

fn to_gamma(c: f64) -> f64 {
    if c <= 0.0031308 {
        12.92 * c
    } else {
        1.055 * c.powf(1.0 / 2.4) - 0.055
    }
}

fn to_oklab(c: ShellRgb) -> Lab {
    let r = to_linear(f64::from(c.r) / 255.0);
    let g = to_linear(f64::from(c.g) / 255.0);
    let b = to_linear(f64::from(c.b) / 255.0);
    let l = (0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b).cbrt();
    let m = (0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b).cbrt();
    let s = (0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b).cbrt();
    Lab {
        l: 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
        a: 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
        b: 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s,
    }
}

/// The nearest sRGB colour, and whether the colour was inside sRGB.
fn from_oklab(lab: Lab) -> (ShellRgb, bool) {
    let l = (lab.l + 0.3963377774 * lab.a + 0.2158037573 * lab.b).powf(3.0);
    let m = (lab.l - 0.1055613458 * lab.a - 0.0638541728 * lab.b).powf(3.0);
    let s = (lab.l - 0.0894841775 * lab.a - 1.2914855480 * lab.b).powf(3.0);
    let rgb = [
        4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
        -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
        -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s,
    ];
    let mut inside = true;
    let mut channel = [0u8; 3];
    for (out, value) in channel.iter_mut().zip(rgb) {
        if !(-1e-4..=1.0 + 1e-4).contains(&value) {
            inside = false;
        }
        // `round` matches C's `lround` (half away from zero); a NaN from
        // non-finite input saturates to 0 rather than misbehaving.
        *out = (to_gamma(value.clamp(0.0, 1.0)).clamp(0.0, 1.0) * 255.0).round() as u8;
    }
    (
        ShellRgb {
            r: channel[0],
            g: channel[1],
            b: channel[2],
        },
        inside,
    )
}

fn from_polar(lightness: f64, chroma: f64, hue: f64) -> ShellRgb {
    from_oklab(Lab {
        l: lightness,
        a: chroma * hue.cos(),
        b: chroma * hue.sin(),
    })
    .0
}

/// The largest chroma sRGB holds at this lightness and hue, up to `limit`.
fn max_chroma(lightness: f64, hue: f64, limit: f64) -> f64 {
    let (mut low, mut high) = (0.0, limit);
    for _ in 0..20 {
        let c = (low + high) / 2.0;
        let inside = from_oklab(Lab {
            l: lightness,
            a: c * hue.cos(),
            b: c * hue.sin(),
        })
        .1;
        if inside {
            low = c;
        } else {
            high = c;
        }
    }
    low
}

/// Another hue as vivid as the base. Keeping the base's lightness turns some
/// hues muddy (a blue's complement at a blue's lightness is olive), because
/// sRGB holds each hue's strongest colour at a different lightness. Move the
/// lightness only as far as needed to keep the base's chroma.
pub fn rotate(base: ShellRgb, degrees: f64) -> ShellRgb {
    let lab = to_oklab(base);
    let chroma = lab.a.hypot(lab.b);
    let hue = lab.b.atan2(lab.a) + degrees * PI / 180.0;
    let (mut best, mut best_chroma) = (lab.l, -1.0);
    for step in 0..=60 {
        let sign = if step % 2 == 1 { 1.0 } else { -1.0 };
        let lightness = lab.l + sign * 0.005 * f64::from((step + 1) / 2);
        if !(0.35..=0.92).contains(&lightness) {
            continue;
        }
        let fit = max_chroma(lightness, hue, chroma);
        if fit >= chroma * 0.98 {
            best = lightness;
            best_chroma = fit;
            break;
        }
        if fit > best_chroma {
            best = lightness;
            best_chroma = fit;
        }
    }
    from_polar(best, best_chroma, hue)
}

/// `a` moved toward `b` by `t`, in OKLab.
pub fn mix(a: ShellRgb, b: ShellRgb, t: f64) -> ShellRgb {
    let (x, y) = (to_oklab(a), to_oklab(b));
    from_oklab(Lab {
        l: x.l + (y.l - x.l) * t,
        a: x.a + (y.a - x.a) * t,
        b: x.b + (y.b - x.b) * t,
    })
    .0
}

/// The colour as light for the theme. Glow colours are composited over the
/// window's own light or dark base, so a dark pick on a light window reads as
/// a grey veil, not coloured light (navy, brown and black did), and a pale
/// pick on a dark window as fog. Keep the hue, move lightness into a band that
/// suits the theme, and keep as much chroma as sRGB holds there. Complements
/// then meet at a pale highlight (light) or a soft dark (dark) instead of mid
/// grey.
pub fn lift(color: ShellRgb, dark: bool) -> ShellRgb {
    let lab = to_oklab(color);
    let chroma = lab.a.hypot(lab.b);
    let picked = lab.b.atan2(lab.a);
    // Yellow only stays yellow when light. Under the dark frost the window
    // sits near 20 % brightness, where yellow can only read as brown, and the
    // greenish side of it as olive. Hues near yellow (about 95 degrees in
    // OKLCH, fading out by 40 degrees either side, before orange and lime) get
    // a higher dark band and turn toward amber (62 degrees), which darkens
    // into a warm bronze instead.
    let from_yellow = remainder(picked - 95.0 * PI / 180.0, 2.0 * PI).abs();
    let reach = 40.0 * PI / 180.0;
    let yellow = if from_yellow < reach {
        0.5 * (1.0 + (PI * from_yellow / reach).cos())
    } else {
        0.0
    };
    let hue = if dark {
        picked - 0.8 * yellow * remainder(picked - 62.0 * PI / 180.0, 2.0 * PI)
    } else {
        picked
    };
    let lightness = if dark {
        lab.l.clamp(0.5 + 0.1 * yellow, 0.68 + 0.14 * yellow)
    } else {
        lab.l.clamp(0.72, 0.9)
    };
    from_polar(lightness, max_chroma(lightness, hue, chroma), hue)
}

/// Whether the colour is close enough to grey that it has no usable hue.
pub fn neutral(color: ShellRgb) -> bool {
    let lab = to_oklab(color);
    lab.a.hypot(lab.b) < 0.03
}

#[cfg(test)]
mod tests {
    use super::*;

    fn rgb(r: u8, g: u8, b: u8) -> ShellRgb {
        ShellRgb { r, g, b }
    }

    /// Rows from the C++ implementation this module replaced
    /// (`ThemeGlow.h` before 2026-11-20), compiled standalone with clang-cl
    /// and run on an RGB lattice: input, lift(light), lift(dark), rotate 15,
    /// rotate 180, rotate -120, mix with white at 0.3, mix with (20,30,200) at
    /// 0.65, neutral. The full 1,728-row lattice matched exactly on Windows;
    /// this is every 37th row. Other platforms' libm may differ in the last
    /// bit, so channels may differ by one.
    const PARITY: &[[u8; 25]] = &include!("color_parity.in");

    fn close(actual: ShellRgb, expected: &[u8]) -> bool {
        [actual.r, actual.g, actual.b]
            .iter()
            .zip(expected)
            .all(|(a, e)| a.abs_diff(*e) <= 1)
    }

    #[test]
    fn matches_the_replaced_cpp_implementation() {
        assert!(PARITY.len() > 40);
        for row in PARITY {
            let c = rgb(row[0], row[1], row[2]);
            let white = rgb(255, 255, 255);
            let checks = [
                (lift(c, false), &row[3..6], "lift light"),
                (lift(c, true), &row[6..9], "lift dark"),
                (rotate(c, 15.0), &row[9..12], "rotate 15"),
                (rotate(c, 180.0), &row[12..15], "rotate 180"),
                (rotate(c, -120.0), &row[15..18], "rotate -120"),
                (mix(c, white, 0.3), &row[18..21], "mix white"),
                (mix(c, rgb(20, 30, 200), 0.65), &row[21..24], "mix blue"),
            ];
            for (actual, expected, what) in checks {
                assert!(
                    close(actual, expected),
                    "{what} of {c:?}: {actual:?} vs {expected:?}"
                );
            }
            assert_eq!(neutral(c), row[24] == 1, "neutral {c:?}");
        }
    }

    #[test]
    fn mix_endpoints_return_the_endpoints() {
        let (a, b) = (rgb(200, 40, 90), rgb(10, 180, 60));
        assert!(close(mix(a, b, 0.0), &[a.r, a.g, a.b]));
        assert!(close(mix(a, b, 1.0), &[b.r, b.g, b.b]));
    }

    #[test]
    fn greys_are_neutral_and_saturated_colours_are_not() {
        for v in [0, 64, 128, 255] {
            assert!(neutral(rgb(v, v, v)));
        }
        assert!(!neutral(rgb(220, 30, 30)));
        assert!(!neutral(rgb(30, 60, 220)));
    }

    #[test]
    fn lift_moves_lightness_into_the_theme_band() {
        for c in [
            rgb(0, 0, 0),
            rgb(10, 20, 120),
            rgb(250, 250, 240),
            rgb(230, 200, 20),
        ] {
            let light = to_oklab(lift(c, false)).l;
            assert!((0.71..=0.91).contains(&light), "light {c:?} {light}");
            let dark = to_oklab(lift(c, true)).l;
            assert!((0.49..=0.83).contains(&dark), "dark {c:?} {dark}");
        }
    }

    #[test]
    fn non_finite_inputs_do_not_panic() {
        let c = rgb(120, 60, 200);
        let _ = mix(c, rgb(0, 0, 0), f64::NAN);
        let _ = mix(c, rgb(0, 0, 0), f64::INFINITY);
        let _ = rotate(c, f64::NAN);
        let _ = rotate(c, f64::INFINITY);
    }

    #[test]
    fn ieee_remainder_rounds_the_quotient_to_even() {
        assert_eq!(remainder(5.0, 2.0), 1.0);
        assert_eq!(remainder(7.0, 2.0), -1.0);
        assert_eq!(remainder(-1.0, 4.0), -1.0);
        // 1.5 rounds to 2, so 3π lands on -π, not π.
        assert!((remainder(3.0 * PI, 2.0 * PI) + PI).abs() < 1e-12);
    }
}

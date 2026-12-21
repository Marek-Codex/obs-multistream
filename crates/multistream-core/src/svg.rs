use serde::Serialize;
use std::f64::consts::PI;

/// A single normalized vector path instruction inside `[0.0, 1.0] x [0.0, 1.0]`
/// (aspect-preserved and centered from the source SVG `viewBox`).
#[derive(Debug, Clone, PartialEq, Serialize)]
#[serde(tag = "op", rename_all = "snake_case")]
pub enum PathOp {
    MoveTo {
        x: f32,
        y: f32,
    },
    LineTo {
        x: f32,
        y: f32,
    },
    CubicTo {
        x1: f32,
        y1: f32,
        x2: f32,
        y2: f32,
        x: f32,
        y: f32,
    },
    Close,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum SvgError {
    InvalidViewBox,
    InvalidPath,
}

impl std::fmt::Display for SvgError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            Self::InvalidViewBox => write!(f, "invalid SVG viewBox"),
            Self::InvalidPath => write!(f, "invalid SVG path data"),
        }
    }
}

impl std::error::Error for SvgError {}

#[derive(Clone, Copy)]
struct ViewBox {
    min_x: f64,
    min_y: f64,
    width: f64,
    height: f64,
}

impl ViewBox {
    fn parse(s: &str) -> Result<Self, SvgError> {
        let vals: Vec<f64> = s
            .split(|c: char| c.is_ascii_whitespace() || c == ',')
            .filter(|t| !t.is_empty())
            .map(|t| t.parse::<f64>().map_err(|_| SvgError::InvalidViewBox))
            .collect::<Result<_, _>>()?;
        if vals.len() != 4 || !vals.iter().all(|v| v.is_finite()) {
            return Err(SvgError::InvalidViewBox);
        }
        if vals[2] <= 0.0 || vals[3] <= 0.0 {
            return Err(SvgError::InvalidViewBox);
        }
        Ok(Self {
            min_x: vals[0],
            min_y: vals[1],
            width: vals[2],
            height: vals[3],
        })
    }

    /// Maps a point in SVG viewBox coordinates into normalized `[0.0, 1.0]`
    /// preserving aspect ratio and centering along the shorter axis.
    fn map(&self, x: f64, y: f64) -> (f32, f32) {
        let span = self.width.max(self.height);
        let pad_x = (span - self.width) * 0.5;
        let pad_y = (span - self.height) * 0.5;
        let nx = (x - self.min_x + pad_x) / span;
        let ny = (y - self.min_y + pad_y) / span;
        (nx as f32, ny as f32)
    }
}

struct Parser<'a> {
    bytes: &'a [u8],
    pos: usize,
}

impl<'a> Parser<'a> {
    fn new(s: &'a str) -> Self {
        Self {
            bytes: s.as_bytes(),
            pos: 0,
        }
    }

    fn skip_ws_comma(&mut self) {
        while self.pos < self.bytes.len() {
            let b = self.bytes[self.pos];
            if b.is_ascii_whitespace() || b == b',' {
                self.pos += 1;
            } else {
                break;
            }
        }
    }

    fn peek_cmd(&mut self) -> Option<u8> {
        self.skip_ws_comma();
        let &b = self.bytes.get(self.pos)?;
        if b.is_ascii_alphabetic() {
            Some(b)
        } else {
            None
        }
    }

    fn next_cmd(&mut self) -> Option<u8> {
        let c = self.peek_cmd()?;
        self.pos += 1;
        Some(c)
    }

    fn has_number(&mut self) -> bool {
        self.skip_ws_comma();
        matches!(
            self.bytes.get(self.pos),
            Some(b'0'..=b'9' | b'+' | b'-' | b'.')
        )
    }

    fn next_number(&mut self) -> Result<f64, SvgError> {
        self.skip_ws_comma();
        let start = self.pos;
        if matches!(self.bytes.get(self.pos), Some(b'+' | b'-')) {
            self.pos += 1;
        }
        let mut saw_digit = false;
        while matches!(self.bytes.get(self.pos), Some(b'0'..=b'9')) {
            saw_digit = true;
            self.pos += 1;
        }
        if matches!(self.bytes.get(self.pos), Some(b'.')) {
            self.pos += 1;
            while matches!(self.bytes.get(self.pos), Some(b'0'..=b'9')) {
                saw_digit = true;
                self.pos += 1;
            }
        }
        if !saw_digit {
            return Err(SvgError::InvalidPath);
        }
        if matches!(self.bytes.get(self.pos), Some(b'e' | b'E')) {
            self.pos += 1;
            if matches!(self.bytes.get(self.pos), Some(b'+' | b'-')) {
                self.pos += 1;
            }
            let exp_start = self.pos;
            while matches!(self.bytes.get(self.pos), Some(b'0'..=b'9')) {
                self.pos += 1;
            }
            if self.pos == exp_start {
                return Err(SvgError::InvalidPath);
            }
        }
        let slice =
            std::str::from_utf8(&self.bytes[start..self.pos]).map_err(|_| SvgError::InvalidPath)?;
        let val = slice.parse::<f64>().map_err(|_| SvgError::InvalidPath)?;
        if !val.is_finite() {
            return Err(SvgError::InvalidPath);
        }
        Ok(val)
    }

    /// SVG arc flags (`large-arc-flag`, `sweep-flag`) may be packed as `01` or `10`
    /// with no delimiter between them.
    fn next_flag(&mut self) -> Result<bool, SvgError> {
        self.skip_ws_comma();
        match self.bytes.get(self.pos) {
            Some(b'0') => {
                self.pos += 1;
                Ok(false)
            }
            Some(b'1') => {
                self.pos += 1;
                Ok(true)
            }
            _ => Err(SvgError::InvalidPath),
        }
    }
}

/// Converts an SVG elliptical arc (W3C SVG 1.1 Appendix F.6.5 / F.6.6) into
/// cubic Bezier curves appended to `ops`.
#[allow(clippy::too_many_arguments)]
fn push_arc_as_cubics(
    ops: &mut Vec<PathOp>,
    vb: ViewBox,
    x1: f64,
    y1: f64,
    mut rx: f64,
    mut ry: f64,
    x_rot_deg: f64,
    large_arc: bool,
    sweep: bool,
    x2: f64,
    y2: f64,
) {
    if (x1 - x2).abs() < 1e-12 && (y1 - y2).abs() < 1e-12 {
        return;
    }
    rx = rx.abs();
    ry = ry.abs();
    if rx < 1e-12 || ry < 1e-12 {
        let (x, y) = vb.map(x2, y2);
        ops.push(PathOp::LineTo { x, y });
        return;
    }

    let phi = x_rot_deg.to_radians();
    let (sin_p, cos_p) = phi.sin_cos();

    // Step 1: Compute (x1', y1')
    let dx2 = (x1 - x2) * 0.5;
    let dy2 = (y1 - y2) * 0.5;
    let x1p = cos_p * dx2 + sin_p * dy2;
    let y1p = -sin_p * dx2 + cos_p * dy2;

    // Step 2: Ensure radii are large enough (F.6.6.3)
    let x1p_sq = x1p * x1p;
    let y1p_sq = y1p * y1p;
    let mut rx_sq = rx * rx;
    let mut ry_sq = ry * ry;
    let lambda = x1p_sq / rx_sq + y1p_sq / ry_sq;
    if lambda > 1.0 {
        let s = lambda.sqrt();
        rx *= s;
        ry *= s;
        rx_sq = rx * rx;
        ry_sq = ry * ry;
    }

    // Step 3: Compute center (cx', cy')
    let num = (rx_sq * ry_sq - rx_sq * y1p_sq - ry_sq * x1p_sq).max(0.0);
    let den = (rx_sq * y1p_sq + ry_sq * x1p_sq).max(1e-24);
    let sign = if large_arc == sweep { -1.0 } else { 1.0 };
    let coef = sign * (num / den).sqrt();
    let cxp = coef * (rx * y1p / ry);
    let cyp = coef * (-ry * x1p / rx);

    // Step 4: Compute center (cx, cy)
    let cx = cos_p * cxp - sin_p * cyp + (x1 + x2) * 0.5;
    let cy = sin_p * cxp + cos_p * cyp + (y1 + y2) * 0.5;

    // Step 5: Compute theta1 and dtheta
    let angle = |ux: f64, uy: f64, vx: f64, vy: f64| -> f64 {
        let cross = ux * vy - uy * vx;
        let dot = ux * vx + uy * vy;
        cross.atan2(dot)
    };
    let ux = (x1p - cxp) / rx;
    let uy = (y1p - cyp) / ry;
    let vx = (-x1p - cxp) / rx;
    let vy = (-y1p - cyp) / ry;
    let theta1 = angle(1.0, 0.0, ux, uy);
    let mut dtheta = angle(ux, uy, vx, vy);
    if !sweep && dtheta > 0.0 {
        dtheta -= 2.0 * PI;
    } else if sweep && dtheta < 0.0 {
        dtheta += 2.0 * PI;
    }

    // Subdivide into <= pi/2 segments for high-accuracy cubic Bezier approximation.
    let segs = ((dtheta.abs() / (PI * 0.5)).ceil() as usize).max(1);
    let seg_angle = dtheta / segs as f64;
    let alpha = (4.0 / 3.0) * (seg_angle * 0.25).tan();

    let to_xy = |t: f64| -> (f64, f64) {
        let (st, ct) = t.sin_cos();
        let px = rx * ct;
        let py = ry * st;
        (cx + cos_p * px - sin_p * py, cy + sin_p * px + cos_p * py)
    };
    let to_deriv = |t: f64| -> (f64, f64) {
        let (st, ct) = t.sin_cos();
        let dx = -rx * st;
        let dy = ry * ct;
        (cos_p * dx - sin_p * dy, sin_p * dx + cos_p * dy)
    };

    for i in 0..segs {
        let t0 = theta1 + i as f64 * seg_angle;
        let t1 = t0 + seg_angle;
        let (p0x, p0y) = to_xy(t0);
        let (d0x, d0y) = to_deriv(t0);
        let (p1x, p1y) = to_xy(t1);
        let (d1x, d1y) = to_deriv(t1);

        let (x1m, y1m) = vb.map(p0x + alpha * d0x, p0y + alpha * d0y);
        let (x2m, y2m) = vb.map(p1x - alpha * d1x, p1y - alpha * d1y);
        let (xm, ym) = vb.map(p1x, p1y);
        ops.push(PathOp::CubicTo {
            x1: x1m,
            y1: y1m,
            x2: x2m,
            y2: y2m,
            x: xm,
            y: ym,
        });
    }
}

/// Compiles an SVG `<path d="...">` string and `viewBox` into normalized `PathOp`s.
pub fn compile_svg_path(d: &str, view_box: &str) -> Result<Vec<PathOp>, SvgError> {
    let vb = ViewBox::parse(view_box)?;
    let mut p = Parser::new(d);
    let mut ops = Vec::new();

    let (mut cx, mut cy) = (0.0f64, 0.0f64);
    let (mut sx, mut sy) = (0.0f64, 0.0f64);
    let (mut last_c2x, mut last_c2y) = (0.0f64, 0.0f64);
    let (mut last_qx, mut last_qy) = (0.0f64, 0.0f64);
    let mut prev_cmd = 0u8;
    let mut active_cmd = 0u8;

    loop {
        if let Some(c) = p.next_cmd() {
            active_cmd = c;
        } else if !p.has_number() {
            break;
        } else if active_cmd == 0 {
            return Err(SvgError::InvalidPath);
        } else if active_cmd == b'M' {
            active_cmd = b'L';
        } else if active_cmd == b'm' {
            active_cmd = b'l';
        }

        let rel = active_cmd.is_ascii_lowercase();
        let up = active_cmd.to_ascii_uppercase();

        match up {
            b'M' => {
                let mut x = p.next_number()?;
                let mut y = p.next_number()?;
                if rel {
                    x += cx;
                    y += cy;
                }
                cx = x;
                cy = y;
                sx = x;
                sy = y;
                let (nx, ny) = vb.map(x, y);
                ops.push(PathOp::MoveTo { x: nx, y: ny });
                prev_cmd = b'M';
                // Subsequent coordinate pairs without a new command are treated as lineto.
                active_cmd = if rel { b'l' } else { b'L' };
            }
            b'L' => {
                let mut x = p.next_number()?;
                let mut y = p.next_number()?;
                if rel {
                    x += cx;
                    y += cy;
                }
                cx = x;
                cy = y;
                let (nx, ny) = vb.map(x, y);
                ops.push(PathOp::LineTo { x: nx, y: ny });
                prev_cmd = b'L';
            }
            b'H' => {
                let mut x = p.next_number()?;
                if rel {
                    x += cx;
                }
                cx = x;
                let (nx, ny) = vb.map(cx, cy);
                ops.push(PathOp::LineTo { x: nx, y: ny });
                prev_cmd = b'H';
            }
            b'V' => {
                let mut y = p.next_number()?;
                if rel {
                    y += cy;
                }
                cy = y;
                let (nx, ny) = vb.map(cx, cy);
                ops.push(PathOp::LineTo { x: nx, y: ny });
                prev_cmd = b'V';
            }
            b'C' => {
                let (mut x1, mut y1) = (p.next_number()?, p.next_number()?);
                let (mut x2, mut y2) = (p.next_number()?, p.next_number()?);
                let (mut x, mut y) = (p.next_number()?, p.next_number()?);
                if rel {
                    x1 += cx;
                    y1 += cy;
                    x2 += cx;
                    y2 += cy;
                    x += cx;
                    y += cy;
                }
                last_c2x = x2;
                last_c2y = y2;
                cx = x;
                cy = y;
                let (x1m, y1m) = vb.map(x1, y1);
                let (x2m, y2m) = vb.map(x2, y2);
                let (xm, ym) = vb.map(x, y);
                ops.push(PathOp::CubicTo {
                    x1: x1m,
                    y1: y1m,
                    x2: x2m,
                    y2: y2m,
                    x: xm,
                    y: ym,
                });
                prev_cmd = b'C';
            }
            b'S' => {
                let (x1, y1) = if prev_cmd == b'C' || prev_cmd == b'S' {
                    (2.0 * cx - last_c2x, 2.0 * cy - last_c2y)
                } else {
                    (cx, cy)
                };
                let (mut x2, mut y2) = (p.next_number()?, p.next_number()?);
                let (mut x, mut y) = (p.next_number()?, p.next_number()?);
                if rel {
                    x2 += cx;
                    y2 += cy;
                    x += cx;
                    y += cy;
                }
                last_c2x = x2;
                last_c2y = y2;
                cx = x;
                cy = y;
                let (x1m, y1m) = vb.map(x1, y1);
                let (x2m, y2m) = vb.map(x2, y2);
                let (xm, ym) = vb.map(x, y);
                ops.push(PathOp::CubicTo {
                    x1: x1m,
                    y1: y1m,
                    x2: x2m,
                    y2: y2m,
                    x: xm,
                    y: ym,
                });
                prev_cmd = b'S';
            }
            b'Q' => {
                let (mut qx, mut qy) = (p.next_number()?, p.next_number()?);
                let (mut x, mut y) = (p.next_number()?, p.next_number()?);
                if rel {
                    qx += cx;
                    qy += cy;
                    x += cx;
                    y += cy;
                }
                let x1 = cx + (2.0 / 3.0) * (qx - cx);
                let y1 = cy + (2.0 / 3.0) * (qy - cy);
                let x2 = x + (2.0 / 3.0) * (qx - x);
                let y2 = y + (2.0 / 3.0) * (qy - y);
                last_qx = qx;
                last_qy = qy;
                cx = x;
                cy = y;
                let (x1m, y1m) = vb.map(x1, y1);
                let (x2m, y2m) = vb.map(x2, y2);
                let (xm, ym) = vb.map(x, y);
                ops.push(PathOp::CubicTo {
                    x1: x1m,
                    y1: y1m,
                    x2: x2m,
                    y2: y2m,
                    x: xm,
                    y: ym,
                });
                prev_cmd = b'Q';
            }
            b'T' => {
                let (qx, qy) = if prev_cmd == b'Q' || prev_cmd == b'T' {
                    (2.0 * cx - last_qx, 2.0 * cy - last_qy)
                } else {
                    (cx, cy)
                };
                let (mut x, mut y) = (p.next_number()?, p.next_number()?);
                if rel {
                    x += cx;
                    y += cy;
                }
                let x1 = cx + (2.0 / 3.0) * (qx - cx);
                let y1 = cy + (2.0 / 3.0) * (qy - cy);
                let x2 = x + (2.0 / 3.0) * (qx - x);
                let y2 = y + (2.0 / 3.0) * (qy - y);
                last_qx = qx;
                last_qy = qy;
                cx = x;
                cy = y;
                let (x1m, y1m) = vb.map(x1, y1);
                let (x2m, y2m) = vb.map(x2, y2);
                let (xm, ym) = vb.map(x, y);
                ops.push(PathOp::CubicTo {
                    x1: x1m,
                    y1: y1m,
                    x2: x2m,
                    y2: y2m,
                    x: xm,
                    y: ym,
                });
                prev_cmd = b'T';
            }
            b'A' => {
                let rx = p.next_number()?;
                let ry = p.next_number()?;
                let x_rot = p.next_number()?;
                let large_arc = p.next_flag()?;
                let sweep = p.next_flag()?;
                let mut x = p.next_number()?;
                let mut y = p.next_number()?;
                if rel {
                    x += cx;
                    y += cy;
                }
                push_arc_as_cubics(&mut ops, vb, cx, cy, rx, ry, x_rot, large_arc, sweep, x, y);
                cx = x;
                cy = y;
                prev_cmd = b'A';
            }
            b'Z' => {
                ops.push(PathOp::Close);
                cx = sx;
                cy = sy;
                prev_cmd = b'Z';
                active_cmd = 0;
            }
            _ => return Err(SvgError::InvalidPath),
        }
    }

    Ok(ops)
}

/// Built-in crisp UI icon paths (all 24x24 viewBox, single path, zero Qt6Svg dependency).
pub fn ui_icon(name: &str) -> Option<(&'static str, &'static str)> {
    let pair = match name {
        "plus" => (
            "M11 4a1 1 0 1 1 2 0v7h7a1 1 0 1 1 0 2h-7v7a1 1 0 1 1-2 0v-7H4a1 1 0 1 1 0-2h7V4z",
            "0 0 24 24",
        ),
        "pencil" => (
            "M3 17.25V21h3.75L17.81 9.94l-3.75-3.75L3 17.25zM20.71 7.04a1 1 0 0 0 0-1.41l-2.34-2.34a1 1 0 0 0-1.41 0l-1.83 1.83 3.75 3.75 1.83-1.83z",
            "0 0 24 24",
        ),
        "trash" => (
            "M9 3h6l1 2h4v2H4V5h4l1-2zM6 9h12l-1 12H7L6 9zm4 2v8h1.5v-8H10zm2.5 0v8H14v-8h-1.5z",
            "0 0 24 24",
        ),
        "play" => ("M7 4.5v15l12-7.5-12-7.5z", "0 0 24 24"),
        "stop" => ("M6 6h12v12H6z", "0 0 24 24"),
        "arrow_up" => (
            "M12 5l-7 7 1.4 1.4L11 8.8V19h2V8.8l4.6 4.6L19 12l-7-7z",
            "0 0 24 24",
        ),
        "arrow_down" => (
            "M12 19l7-7-1.4-1.4L13 15.2V5h-2v10.2l-4.6-4.6L5 12l7 7z",
            "0 0 24 24",
        ),
        "key" => (
            "M7 14a5 5 0 1 1 4.9-6H22v4h-2v3h-3v-3h-5.1A5 5 0 0 1 7 14zm0-7a2 2 0 1 0 0 4 2 2 0 0 0 0-4z",
            "0 0 24 24",
        ),
        "eye" => (
            "M12 5C6.5 5 2.1 8.4.5 12c1.6 3.6 6 7 11.5 7s9.9-3.4 11.5-7C21.9 8.4 17.5 5 12 5zm0 11a4 4 0 1 1 0-8 4 4 0 0 1 0 8zm0-6a2 2 0 1 0 0 4 2 2 0 0 0 0-4z",
            "0 0 24 24",
        ),
        "eye_off" => (
            "M2.8 1.4L1.4 2.8l3.1 3.1C2.8 7.3 1.3 9.5.5 12c1.6 3.6 6 7 11.5 7 2.1 0 4.1-.5 5.8-1.4l3.4 3.4 1.4-1.4L2.8 1.4zM12 17c-4.3 0-7.9-2.5-9.3-5 .8-1.5 2-3 3.6-4.1l2.1 2.1a4 4 0 0 0 5.6 5.6l2.1 2.1c-1.3.8-2.7 1.3-4.1 1.3zm0-12c-1.2 0-2.4.2-3.5.5l1.6 1.6A4 4 0 0 1 16 11c0 .6-.1 1.2-.4 1.7l2.9 2.9c2.2-1.4 3.8-3.4 4.9-5.6C21.9 8.4 17.5 5 12 5z",
            "0 0 24 24",
        ),
        "more" => (
            "M5 10a2 2 0 1 0 0 4 2 2 0 0 0 0-4zm7 0a2 2 0 1 0 0 4 2 2 0 0 0 0-4zm7 0a2 2 0 1 0 0 4 2 2 0 0 0 0-4z",
            "0 0 24 24",
        ),
        "info" => (
            "M12 2a10 10 0 1 0 0 20 10 10 0 0 0 0-20zm1 15h-2v-6h2v6zm0-8h-2V7h2v2z",
            "0 0 24 24",
        ),
        "broadcast" => (
            "M12 10a2 2 0 1 0 0 4 2 2 0 0 0 0-4zm-4.2-2.2a6 6 0 0 0 0 8.4l1.4-1.4a4 4 0 0 1 0-5.6L7.8 7.8zm8.4 0l-1.4 1.4a4 4 0 0 1 0 5.6l1.4 1.4a6 6 0 0 0 0-8.4zM4.9 4.9a10 10 0 0 0 0 14.2l1.4-1.4a8 8 0 0 1 0-11.4L4.9 4.9zm14.2 0l-1.4 1.4a8 8 0 0 1 0 11.4l1.4 1.4a10 10 0 0 0 0-14.2z",
            "0 0 24 24",
        ),
        "copy" => (
            "M16 1H4a2 2 0 0 0-2 2v14h2V3h12V1zm3 4H8a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h11a2 2 0 0 0 2-2V7a2 2 0 0 0-2-2zm0 16H8V7h11v14z",
            "0 0 24 24",
        ),
        "external" => (
            "M14 3v2h3.59l-9.83 9.83 1.41 1.41L19 6.41V10h2V3h-7zm5 16H5V5h7V3H5a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h14a2 2 0 0 0 2-2v-7h-2v7z",
            "0 0 24 24",
        ),
        "search" => (
            "M15.5 14h-.79l-.28-.27A6.47 6.47 0 0 0 16 9.5 6.5 6.5 0 1 0 9.5 16c1.61 0 3.09-.59 4.23-1.57l.27.28v.79l5 4.99L20.49 19l-4.99-5zm-6 0C7.01 14 5 11.99 5 9.5S7.01 5 9.5 5 14 7.01 14 9.5 11.99 14 9.5 14z",
            "0 0 24 24",
        ),
        _ => return None,
    };
    Some(pair)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_arcs_compressed_flags_and_shorthand_beziers() {
        let ops = compile_svg_path(
            "M10 10a5 5 0 0110 0s5-5 0-10q-2-2-4 0t-4 0h-2v2Z",
            "0 0 24 24",
        )
        .expect("should parse complex SVG path");
        assert!(ops.len() >= 8);
        for op in &ops {
            match *op {
                PathOp::MoveTo { x, y } | PathOp::LineTo { x, y } => {
                    assert!(x.is_finite() && y.is_finite());
                }
                PathOp::CubicTo {
                    x1,
                    y1,
                    x2,
                    y2,
                    x,
                    y,
                } => {
                    assert!(
                        x1.is_finite()
                            && y1.is_finite()
                            && x2.is_finite()
                            && y2.is_finite()
                            && x.is_finite()
                            && y.is_finite()
                    );
                }
                PathOp::Close => {}
            }
        }
    }

    #[test]
    fn compiles_chained_decimals_and_negative_separators() {
        let ops = compile_svg_path("M.5.5l1.5-2.5L.5.5z", "0 0 4 4").unwrap();
        assert_eq!(ops.len(), 4);
    }

    #[test]
    fn compiles_all_builtin_ui_icons() {
        for name in [
            "plus",
            "pencil",
            "trash",
            "play",
            "stop",
            "arrow_up",
            "arrow_down",
            "key",
            "eye",
            "eye_off",
            "more",
            "info",
            "broadcast",
            "copy",
            "external",
            "search",
        ] {
            let (d, vb) = ui_icon(name).expect(name);
            let ops = compile_svg_path(d, vb).expect(name);
            assert!(!ops.is_empty(), "{name} produced no ops");
            for op in ops {
                match op {
                    PathOp::MoveTo { x, y } | PathOp::LineTo { x, y } => {
                        assert!(
                            (-0.05..=1.05).contains(&x) && (-0.05..=1.05).contains(&y),
                            "{name}: ({x},{y})"
                        );
                    }
                    PathOp::CubicTo {
                        x1,
                        y1,
                        x2,
                        y2,
                        x,
                        y,
                    } => {
                        assert!(
                            (-0.2..=1.2).contains(&x1) && (-0.2..=1.2).contains(&y1),
                            "{name} c1"
                        );
                        assert!(
                            (-0.2..=1.2).contains(&x2) && (-0.2..=1.2).contains(&y2),
                            "{name} c2"
                        );
                        assert!(
                            (-0.05..=1.05).contains(&x) && (-0.05..=1.05).contains(&y),
                            "{name} end"
                        );
                    }
                    PathOp::Close => {}
                }
            }
        }
    }
}

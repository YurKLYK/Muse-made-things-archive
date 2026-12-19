//! PNG sprite sheet -> .ysp conversion (see docs/sprite-format.md).
//! Frame size is fixed at 35x35; the sheet must be an exact multiple.

use std::collections::HashMap;
use std::fs;
use std::path::Path;

pub const FRAME: u32 = 35;

pub struct SpriteInfo {
    pub frames_x: u32,
    pub frames_y: u32,
    pub palette_count: usize,
    pub bytes: usize,
}

fn rgb565(r: u8, g: u8, b: u8) -> u16 {
    (((r & 0xF8) as u16) << 8) | (((g & 0xFC) as u16) << 3) | ((b >> 3) as u16)
}

pub fn convert_png_to_ysp(input: &Path, output: &Path) -> Result<SpriteInfo, String> {
    let image = image::open(input)
        .map_err(|e| format!("PNGを開けません: {e}"))?
        .to_rgba8();
    let (width, height) = image.dimensions();
    if width % FRAME != 0 || height % FRAME != 0 {
        return Err(format!(
            "シート {width}x{height} がフレーム {FRAME}x{FRAME} の倍数ではありません（140x140、または70x35の2枚でも可）"
        ));
    }
    let frames_x = width / FRAME;
    let frames_y = height / FRAME;

    let mut counts: HashMap<[u8; 3], usize> = HashMap::new();
    for pixel in image.pixels() {
        if pixel[3] >= 128 {
            *counts.entry([pixel[0], pixel[1], pixel[2]]).or_default() += 1;
        }
    }
    let mut palette: Vec<[u8; 3]> = if counts.len() <= 63 {
        let mut colors: Vec<[u8; 3]> = counts.keys().copied().collect();
        colors.sort();
        colors
    } else {
        // Keep the 63 most-used colours; rarer pixels snap to the nearest.
        let mut by_count: Vec<([u8; 3], usize)> = counts.into_iter().collect();
        by_count.sort_by(|a, b| b.1.cmp(&a.1).then(a.0.cmp(&b.0)));
        by_count.truncate(63);
        let mut colors: Vec<[u8; 3]> = by_count.into_iter().map(|(c, _)| c).collect();
        colors.sort();
        colors
    };
    if palette.is_empty() {
        palette.push([0, 0, 0]);
    }
    let lookup: HashMap<[u8; 3], u8> = palette
        .iter()
        .enumerate()
        .map(|(i, c)| (*c, (i + 1) as u8))
        .collect();

    let mut indexes = Vec::with_capacity((width * height) as usize);
    for pixel in image.pixels() {
        if pixel[3] < 128 {
            indexes.push(0);
            continue;
        }
        let color = [pixel[0], pixel[1], pixel[2]];
        if let Some(&index) = lookup.get(&color) {
            indexes.push(index);
        } else {
            let mut best = 0usize;
            let mut best_distance = i32::MAX;
            for (i, candidate) in palette.iter().enumerate() {
                let distance = (0..3)
                    .map(|ch| {
                        let d = color[ch] as i32 - candidate[ch] as i32;
                        d * d
                    })
                    .sum::<i32>();
                if distance < best_distance {
                    best_distance = distance;
                    best = i;
                }
            }
            indexes.push((best + 1) as u8);
        }
    }

    let mut out = Vec::new();
    out.extend_from_slice(b"YSP1");
    for value in [FRAME as u16, FRAME as u16, frames_x as u16, frames_y as u16] {
        out.extend_from_slice(&value.to_le_bytes());
    }
    out.push((palette.len() + 1) as u8);
    out.push(0); // transparent index
    out.extend_from_slice(&[0, 0]); // reserved
    out.extend_from_slice(&0u16.to_le_bytes()); // transparent palette entry
    for color in &palette {
        out.extend_from_slice(&rgb565(color[0], color[1], color[2]).to_le_bytes());
    }
    out.extend_from_slice(&indexes);

    if let Some(parent) = output.parent() {
        fs::create_dir_all(parent).map_err(|e| e.to_string())?;
    }
    fs::write(output, &out).map_err(|e| e.to_string())?;
    Ok(SpriteInfo {
        frames_x,
        frames_y,
        palette_count: palette.len() + 1,
        bytes: out.len(),
    })
}

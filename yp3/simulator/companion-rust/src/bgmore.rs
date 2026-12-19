//! BGMore spectral-lag loop search, ported from the MIT-licensed
//! shipshapen/BGMore algorithm. Audio decoding and FFT are native Rust,
//! so the companion ships as a single executable.
use rustfft::{num_complex::Complex, FftPlanner};
use std::fs::File;
use std::path::Path;
use symphonia::core::audio::SampleBuffer;
use symphonia::core::codecs::DecoderOptions;
use symphonia::core::errors::Error;
use symphonia::core::formats::FormatOptions;
use symphonia::core::io::MediaSourceStream;
use symphonia::core::meta::MetadataOptions;
use symphonia::core::probe::Hint;

const SAMPLE_RATE: usize = 16000;
const MAX_SCAN_SECONDS: usize = 20 * 60;

fn decode_mono_16k(path: &Path) -> Result<Vec<f32>, String> {
    let file = File::open(path).map_err(|e| e.to_string())?;
    let stream = MediaSourceStream::new(Box::new(file), Default::default());
    let mut hint = Hint::new();
    if let Some(ext) = path.extension().and_then(|e| e.to_str()) {
        hint.with_extension(ext);
    }
    let probed = symphonia::default::get_probe()
        .format(
            &hint,
            stream,
            &FormatOptions::default(),
            &MetadataOptions::default(),
        )
        .map_err(|e| e.to_string())?;
    let mut format = probed.format;
    let track = format
        .default_track()
        .ok_or_else(|| "no audio track".to_string())?;
    let track_id = track.id;
    let mut decoder = symphonia::default::get_codecs()
        .make(&track.codec_params, &DecoderOptions::default())
        .map_err(|e| e.to_string())?;
    let mut mono: Vec<f32> = Vec::new();
    let mut sample_rate = 0usize;
    loop {
        let packet = match format.next_packet() {
            Ok(packet) => packet,
            Err(Error::IoError(_)) => break,
            Err(error) => return Err(error.to_string()),
        };
        if packet.track_id() != track_id {
            continue;
        }
        let decoded = match decoder.decode(&packet) {
            Ok(decoded) => decoded,
            Err(Error::DecodeError(_)) => continue,
            Err(error) => return Err(error.to_string()),
        };
        let spec = *decoded.spec();
        sample_rate = spec.rate as usize;
        let channels = spec.channels.count().max(1);
        let mut buffer = SampleBuffer::<f32>::new(decoded.capacity() as u64, spec);
        buffer.copy_interleaved_ref(decoded);
        for frame in buffer.samples().chunks(channels) {
            mono.push(frame.iter().sum::<f32>() / channels as f32);
            if sample_rate > 0 && mono.len() >= sample_rate * MAX_SCAN_SECONDS {
                break;
            }
        }
        if sample_rate > 0 && mono.len() >= sample_rate * MAX_SCAN_SECONDS {
            break;
        }
    }
    if sample_rate == 0 || mono.is_empty() {
        return Err("no audio decoded".into());
    }
    if sample_rate == SAMPLE_RATE {
        return Ok(mono);
    }
    let out_len = mono.len() * SAMPLE_RATE / sample_rate;
    let mut out = Vec::with_capacity(out_len);
    for i in 0..out_len {
        let pos = i as f64 * sample_rate as f64 / SAMPLE_RATE as f64;
        let index = pos.floor() as usize;
        let frac = (pos - index as f64) as f32;
        let a = mono[index.min(mono.len() - 1)];
        let b = mono[(index + 1).min(mono.len() - 1)];
        out.push(a + (b - a) * frac);
    }
    Ok(out)
}

pub fn find_loop(path: &Path) -> Result<Option<(f64, f64)>, String> {
    let samples = decode_mono_16k(path)?;
    Ok(find_repeated_loop(&samples, 0.80))
}

fn find_repeated_loop(samples: &[f32], threshold: f32) -> Option<(f64, f64)> {
    let frame = 2048usize;
    if samples.len() <= frame {
        return None;
    }
    let hop = (frame / 4).max((samples.len() - frame) / 3200);
    let count = (samples.len() - frame) / hop + 1;
    if count < 24 {
        return None;
    }
    let bands = 48usize;
    let mut edges = vec![0usize; bands + 1];
    for index in 0..=bands {
        let frequency = 55.0 * (8000.0f64 / 55.0).powf(index as f64 / bands as f64);
        edges[index] = ((frequency * frame as f64 / SAMPLE_RATE as f64).round() as usize)
            .clamp(1, frame / 2);
        if index > 0 && edges[index] <= edges[index - 1] {
            edges[index] = edges[index - 1] + 1;
        }
    }
    let mut planner = FftPlanner::<f32>::new();
    let fft = planner.plan_fft_forward(frame);
    let window: Vec<f32> = (0..frame)
        .map(|i| {
            0.5 - 0.5
                * (2.0 * std::f32::consts::PI * i as f32 / (frame - 1) as f32).cos()
        })
        .collect();
    let mut features = vec![0.0f32; count * bands];
    let mut energies = vec![0.0f32; count];
    let mut buffer = vec![Complex::new(0.0, 0.0); frame];
    for row in 0..count {
        for i in 0..frame {
            buffer[i] = Complex::new(samples[row * hop + i] * window[i], 0.0);
        }
        fft.process(&mut buffer);
        let magnitude: Vec<f32> = buffer[..frame / 2].iter().map(|c| c.norm()).collect();
        energies[row] = magnitude[1..].iter().map(|m| m * m).sum();
        for band in 0..bands {
            let end = edges[band + 1].min(frame / 2);
            let sum: f32 = magnitude[edges[band]..end].iter().sum();
            features[row * bands + band] = (sum * 100.0).ln_1p();
        }
        let slice = &mut features[row * bands..(row + 1) * bands];
        let mean = slice.iter().sum::<f32>() / bands as f32;
        for value in slice.iter_mut() {
            *value -= mean;
        }
        let norm = slice
            .iter()
            .map(|v| v * v)
            .sum::<f32>()
            .sqrt()
            .max(1e-6);
        for value in slice.iter_mut() {
            *value /= norm;
        }
    }
    let max_energy = energies.iter().cloned().fold(0.0f32, f32::max);
    let silent: Vec<bool> = energies
        .iter()
        .map(|e| *e < max_energy * 3e-6)
        .collect();
    let hop_seconds = hop as f64 / SAMPLE_RATE as f64;
    let min_lag = ((10.0 / hop_seconds).round() as usize).max(4);
    let min_run = ((3.0 / hop_seconds).round() as usize).max(3);
    let max_silence_bridge = ((4.0 / hop_seconds).round() as usize).max(2);

    // (musical run length, mean similarity, start frame, lag)
    let mut candidates: Vec<(usize, f32, usize, usize)> = Vec::new();
    for lag in min_lag..=count.saturating_sub(min_run) {
        let mut in_run = false;
        let (mut start, mut musical, mut gap, mut neutral) = (0usize, 0usize, 0usize, 0usize);
        let mut sim_sum = 0.0f32;
        let mut best: Option<(usize, f32, usize, usize)> = None;
        for index in 0..count - lag {
            let both_silent = silent[index] && silent[index + lag];
            let one_silent = silent[index] ^ silent[index + lag];
            if both_silent {
                if in_run {
                    neutral += 1;
                    if neutral > max_silence_bridge {
                        if musical >= min_run
                            && best.map(|b| musical > b.0).unwrap_or(true)
                        {
                            best = Some((musical, sim_sum / musical as f32, start, lag));
                        }
                        in_run = false;
                        musical = 0;
                        sim_sum = 0.0;
                        gap = 0;
                        neutral = 0;
                    }
                }
                continue;
            }
            if one_silent {
                if in_run {
                    gap += 1;
                    if gap > 3 {
                        if musical >= min_run
                            && best.map(|b| musical > b.0).unwrap_or(true)
                        {
                            best = Some((musical, sim_sum / musical as f32, start, lag));
                        }
                        in_run = false;
                        musical = 0;
                        sim_sum = 0.0;
                        gap = 0;
                        neutral = 0;
                    }
                }
                continue;
            }
            let similarity: f32 = features[index * bands..(index + 1) * bands]
                .iter()
                .zip(&features[(index + lag) * bands..(index + lag + 1) * bands])
                .map(|(a, b)| a * b)
                .sum();
            if similarity >= threshold {
                if !in_run {
                    in_run = true;
                    start = index;
                }
                musical += 1;
                sim_sum += similarity;
                gap = 0;
                neutral = 0;
            } else if in_run {
                gap += 1;
                if gap > 3 {
                    if musical >= min_run && best.map(|b| musical > b.0).unwrap_or(true) {
                        best = Some((musical, sim_sum / musical as f32, start, lag));
                    }
                    in_run = false;
                    musical = 0;
                    sim_sum = 0.0;
                    gap = 0;
                    neutral = 0;
                }
            }
        }
        if in_run && musical >= min_run && best.map(|b| musical > b.0).unwrap_or(true) {
            best = Some((musical, sim_sum / musical as f32, start, lag));
        }
        if let Some(candidate) = best {
            candidates.push(candidate);
        }
    }
    if candidates.is_empty() {
        return None;
    }
    candidates.sort_by(|a, b| b.0.cmp(&a.0));
    let mut best = candidates[0];
    for candidate in candidates.iter().skip(1).take(39) {
        if candidate.0 as f64 >= 0.92 * best.0 as f64 && candidate.1 > best.1 + 0.04 {
            best = *candidate;
        }
    }
    let (_, _, start_frame, lag) = best;
    let start_sample = ((start_frame + 1) * hop).min(samples.len() - 1);
    let coarse_end = start_sample + lag * hop;
    let radius = hop + 512;
    let win = ((0.35 * SAMPLE_RATE as f64).round() as usize)
        .min(samples.len().saturating_sub(coarse_end + radius + 1))
        .min(samples.len() - start_sample - 1);
    let end_sample = if win < 256 {
        coarse_end.min(samples.len() - 1)
    } else {
        let reference = &samples[start_sample..start_sample + win];
        let ref_energy: f32 = reference.iter().map(|v| v * v).sum();
        if ref_energy < 1e-9 {
            coarse_end.min(samples.len() - 1)
        } else {
            let ncc = |delta: isize| -> f32 {
                let at = coarse_end as isize + delta;
                if at < 0 || at as usize + win > samples.len() {
                    return f32::NEG_INFINITY;
                }
                let candidate = &samples[at as usize..at as usize + win];
                let energy: f32 = candidate.iter().map(|v| v * v).sum();
                if energy < 1e-9 {
                    0.0
                } else {
                    reference
                        .iter()
                        .zip(candidate)
                        .map(|(a, b)| a * b)
                        .sum::<f32>()
                        / (ref_energy * energy).sqrt()
                }
            };
            let radius = radius as isize;
            let mut best_delta = (-radius..=radius).step_by(4).max_by(|a, b| {
                ncc(*a).partial_cmp(&ncc(*b)).unwrap_or(std::cmp::Ordering::Equal)
            })?;
            best_delta = ((best_delta - 4).max(-radius)..=(best_delta + 4).min(radius))
                .max_by(|a, b| {
                    ncc(*a).partial_cmp(&ncc(*b)).unwrap_or(std::cmp::Ordering::Equal)
                })?;
            (coarse_end as isize + best_delta)
                .clamp(0, samples.len() as isize - 1) as usize
        }
    };
    Some((
        start_sample as f64 / SAMPLE_RATE as f64,
        end_sample as f64 / SAMPLE_RATE as f64,
    ))
}

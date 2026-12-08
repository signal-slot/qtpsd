// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

//! Headless Slint renderer: `slint_capture <input.slint> <output.png>`.
//! Renders the root component at its natural size with the software renderer,
//! needing neither a display server nor slint-viewer.

use std::rc::Rc;

use slint::platform::software_renderer::{MinimalSoftwareWindow, RepaintBufferType};
use slint::platform::{Platform, WindowAdapter};
use slint::{PhysicalSize, Rgb8Pixel};
use slint_interpreter::{Compiler, ComponentHandle};

struct HeadlessPlatform {
    window: Rc<MinimalSoftwareWindow>,
}

impl Platform for HeadlessPlatform {
    fn create_window_adapter(&self) -> Result<Rc<dyn WindowAdapter>, slint::PlatformError> {
        Ok(self.window.clone())
    }
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    if args.len() < 3 {
        eprintln!("Usage: {} <input.slint> <output.png>", args[0]);
        std::process::exit(2);
    }
    let (input, output) = (&args[1], &args[2]);

    let window = MinimalSoftwareWindow::new(RepaintBufferType::NewBuffer);
    slint::platform::set_platform(Box::new(HeadlessPlatform { window: window.clone() }))
        .expect("set_platform");

    let compiler = Compiler::default();
    let result = spin_on::spin_on(compiler.build_from_path(input));
    if result.has_errors() {
        result.print_diagnostics();
        std::process::exit(1);
    }
    let Some(name) = result.component_names().next().map(|s| s.to_string()) else {
        eprintln!("no exported component in {input}");
        std::process::exit(1);
    };
    let definition = result.component(&name).expect("component");
    let instance = definition.create().expect("create");
    instance.show().expect("show");

    // A software window does not adopt the root Window's preferred size by
    // itself, so read the root component's own `width`/`height` (what
    // slint-viewer opens its window with) from the source: the exporter writes
    // them as top-level `width: <n>px;` lines of the root component.
    let (mut w, mut h) = root_size(input);
    if w == 0 || h == 0 {
        let size: PhysicalSize = instance.window().size();
        (w, h) = (size.width.max(1), size.height.max(1));
    }
    window.set_size(PhysicalSize::new(w, h));

    let mut buffer = vec![Rgb8Pixel::default(); (w * h) as usize];
    // White background, as the viewer's window; a few passes so that images
    // and layouts settle.
    let mut rendered = false;
    for _ in 0..3 {
        slint::platform::update_timers_and_animations();
        window.draw_if_needed(|renderer| {
            renderer.render(&mut buffer, w as usize);
            rendered = true;
        });
    }
    if !rendered {
        window.request_redraw();
        window.draw_if_needed(|renderer| {
            renderer.render(&mut buffer, w as usize);
        });
    }

    let file = std::fs::File::create(output).expect("create output");
    let mut enc = png::Encoder::new(std::io::BufWriter::new(file), w, h);
    enc.set_color(png::ColorType::Rgb);
    enc.set_depth(png::BitDepth::Eight);
    let mut writer = enc.write_header().expect("png header");
    let raw: Vec<u8> = buffer.iter().flat_map(|p| [p.r, p.g, p.b]).collect();
    writer.write_image_data(&raw).expect("png data");
}

fn root_size(path: &str) -> (u32, u32) {
    let text = std::fs::read_to_string(path).unwrap_or_default();
    let (mut w, mut h) = (0, 0);
    let mut in_root = false;
    for line in text.lines() {
        if line.starts_with("export component") || line.starts_with("component") {
            if in_root {
                break;
            }
            in_root = line.starts_with("export component");
            continue;
        }
        if !in_root {
            continue;
        }
        let t = line.trim();
        // direct children of the root have exactly one level of indentation
        let depth = line.len() - line.trim_start().len();
        if depth != 4 {
            continue;
        }
        for (key, out) in [("width:", &mut w), ("height:", &mut h)] {
            if let Some(v) = t.strip_prefix(key) {
                if let Ok(n) = v.trim().trim_end_matches(';').trim_end_matches("px").trim().parse::<f64>() {
                    *out = n.round() as u32;
                }
            }
        }
    }
    (w, h)
}

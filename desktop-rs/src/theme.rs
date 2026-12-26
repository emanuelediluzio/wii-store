use eframe::egui::*;

pub const BLUE: Color32 = Color32::from_rgb(0, 107, 200);
pub const AQUA: Color32 = Color32::from_rgb(0, 188, 236);
pub const INK: Color32 = Color32::from_rgb(20, 52, 88);
pub const MUTED: Color32 = Color32::from_rgb(70, 103, 135);
pub const PALE: Color32 = Color32::from_rgb(231, 246, 255);
pub const WHITE: Color32 = Color32::WHITE;

fn heavy() -> FontFamily {
    FontFamily::Name("Nunito Bold".into())
}
pub fn bold(text: impl Into<String>, size: f32) -> RichText {
    RichText::new(text).font(FontId::new(size, heavy()))
}
pub fn setup(ctx: &Context) {
    let mut fonts = FontDefinitions::default();
    let mut fallback = fonts.families[&FontFamily::Proportional].clone();
    fonts.font_data.insert(
        "Nunito".into(),
        FontData::from_static(include_bytes!("../assets/Nunito550.ttf")).into(),
    );
    fonts.font_data.insert(
        "Bold".into(),
        FontData::from_static(include_bytes!("../assets/Nunito800.ttf")).into(),
    );
    fonts
        .families
        .get_mut(&FontFamily::Proportional)
        .unwrap()
        .insert(0, "Nunito".into());
    fallback.insert(0, "Bold".into());
    fonts.families.insert(heavy(), fallback);
    ctx.set_fonts(fonts);
    ctx.set_visuals(Visuals::light());
    ctx.style_mut(|s| {
        s.text_styles
            .insert(TextStyle::Heading, FontId::new(23., heavy()));
        s.text_styles
            .insert(TextStyle::Body, FontId::proportional(15.));
        s.text_styles
            .insert(TextStyle::Button, FontId::new(15., heavy()));
        s.text_styles
            .insert(TextStyle::Small, FontId::proportional(13.));
        s.visuals.override_text_color = Some(INK);
        s.visuals.selection.bg_fill = BLUE;
        s.visuals.selection.stroke = Stroke::new(1_f32, WHITE);
        s.visuals.extreme_bg_color = WHITE;
        let w = &mut s.visuals.widgets;
        for widget in [&mut w.inactive, &mut w.hovered, &mut w.active, &mut w.open] {
            widget.corner_radius = CornerRadius::same(12);
            widget.bg_stroke = Stroke::new(1_f32, Color32::from_rgb(175, 216, 238));
            widget.weak_bg_fill = WHITE;
            widget.fg_stroke.color = INK;
        }
        w.hovered.bg_stroke = Stroke::new(2_f32, AQUA);
        w.hovered.weak_bg_fill = PALE;
        s.spacing.interact_size.y = 30.;
        s.spacing.button_padding = vec2(12., 5.);
        s.spacing.item_spacing = vec2(10., 10.);
    });
}

pub fn sky(ui: &Ui) {
    let rect = ui.max_rect();
    let mut mesh = Mesh::default();
    for layer in 0..4 {
        let start = mesh.vertices.len() as u32;
        for i in 0..=80 {
            let t = i as f32 / 80.;
            let x = rect.left() + rect.width() * t;
            let (y, top, bottom) = if layer == 0 {
                (
                    rect.top(),
                    Color32::from_rgb(245, 252, 255),
                    Color32::from_rgb(155, 221, 250),
                )
            } else {
                let u = layer as f32;
                (
                    rect.top()
                        + rect.height() * (0.59 + u * 0.075 + 0.075 * (t * 6.6 + u * 1.35).sin()),
                    Color32::from_rgb(217, 244, 255),
                    Color32::from_rgb(159, 221, 248),
                )
            };
            mesh.colored_vertex(pos2(x, y), top);
            mesh.colored_vertex(pos2(x, rect.bottom()), bottom);
            if i > 0 {
                let j = start + 2 * i;
                mesh.indices.extend([j - 2, j - 1, j, j, j - 1, j + 1]);
            }
        }
    }
    ui.painter().add(Shape::mesh(mesh));
}

pub fn panel() -> Frame {
    Frame::new()
        .fill(WHITE)
        .corner_radius(24)
        .inner_margin(22)
        .stroke(Stroke::new(1_f32, Color32::from_rgb(196, 228, 245)))
        .shadow(Shadow {
            offset: [0, 5],
            blur: 12,
            spread: 0,
            color: Color32::from_rgba_unmultiplied(25, 94, 153, 23),
        })
}
pub fn button(text: &str, width: f32, primary: bool) -> Button<'static> {
    Button::new(bold(text, 17.).color(if primary { WHITE } else { BLUE }))
        .min_size(vec2(width, 44.))
        .corner_radius(22)
        .fill(if primary { BLUE } else { PALE })
}
pub fn logo(p: &Painter, origin: Pos2, size: f32) {
    let u = size / 26.;
    for i in 0..4 {
        let xy = origin + vec2((i % 2) as f32, (i / 2) as f32) * 14. * u;
        p.rect_filled(
            Rect::from_min_size(xy, Vec2::splat(12. * u)),
            4. * u,
            if i == 1 { AQUA } else { BLUE },
        );
    }
}
pub fn folder(p: &Painter, c: Pos2, s: f32) {
    let r = |x, y, w, h, rad: f32, col| {
        p.rect_filled(
            Rect::from_min_size(c + vec2(x, y) * s, vec2(w, h) * s),
            rad * s,
            col,
        );
    };
    r(-38., -30., 32., 24., 6., BLUE);
    r(-38., -23., 76., 48., 6., BLUE);
    r(-32., -18., 64., 32., 3., WHITE);
    r(-38., -13., 76., 42., 6., Color32::from_rgb(46, 189, 246));
    r(-30., -6., 29., 3., 2., Color32::from_white_alpha(200));
}
pub fn folder_hero(ui: &mut Ui) {
    let (r, _) = ui.allocate_exact_size(vec2(220., 116.), Sense::hover());
    let p = ui.painter();
    let c = r.center();
    p.circle_filled(c, 55., PALE);
    for (x, y, size) in [
        (-79., -18., 4.),
        (-66., 25., 3.),
        (76., 13., 5.),
        (57., -34., 3.),
    ] {
        p.circle_filled(c + vec2(x, y), size, Color32::from_rgb(140, 224, 255));
    }
    folder(p, c, 1.08);
}
pub fn shop_icon(p: &Painter, c: Pos2, color: Color32, inside: Color32) {
    p.circle_stroke(c - vec2(0., 6.), 6., Stroke::new(2_f32, color));
    p.rect_filled(
        Rect::from_center_size(c + vec2(0., 3.), vec2(27., 19.)),
        5,
        color,
    );
    for size in [vec2(9., 2.), vec2(2., 9.)] {
        p.rect_filled(Rect::from_center_size(c + vec2(-6., 3.), size), 1, inside);
    }
    for i in [0., 1.] {
        p.circle_filled(c + vec2(4. + 5. * i, 5. - 5. * i), 2., inside);
    }
}
/// Compact monitor, library spines, friends and remote controls in the Wii palette.
pub fn glyph(p: &Painter, tab: usize, c: Pos2, fg: Color32, bg: Color32) {
    let block = |x, y, w, h, radius, color| {
        p.rect_filled(
            Rect::from_center_size(c + vec2(x, y), vec2(w, h)),
            radius,
            color,
        );
    };
    match tab {
        0 => {
            block(0., -2., 26., 18., 4, fg);
            block(0., -2., 20., 12., 2, bg);
            block(0., 8., 4., 4., 1, fg);
            block(0., 10., 14., 3., 1, fg);
        }
        1 => shop_icon(p, c, fg, bg),
        2 => {
            for x in [-6., 6.] {
                for y in [-6., 6.] {
                    block(x, y, 10., 10., 3, fg);
                }
            }
        }
        3 => {
            for x in [-8., 0., 8.] {
                let y = if x == 0. { -2. } else { 1. };
                block(x, y, 6., 21., 2, fg);
                block(x, y + 6., 3., 2., 1, bg);
            }
        }
        4 => {
            for (x, y) in [(-6., -1.), (7., 1.)] {
                p.circle_filled(c + vec2(x, y - 5.), 5., fg);
                block(x, y + 6., 12., 9., 4, fg);
            }
        }
        _ => {
            block(0., 0., 28., 18., 8, fg);
            block(-6., 0., 8., 2., 1, bg);
            block(-6., 0., 2., 8., 1, bg);
            for (x, y) in [(5., 2.), (9., -2.)] {
                p.circle_filled(c + vec2(x, y), 2., bg);
            }
        }
    }
}

pub fn header(ui: &mut Ui, active: bool, tab: usize) -> usize {
    let (r, _) = ui.allocate_exact_size(vec2(ui.available_width(), 100.), Sense::hover());
    let p = ui.painter();
    p.rect_filled(r, 0, WHITE);
    p.hline(
        r.x_range(),
        r.bottom(),
        Stroke::new(1_f32, Color32::from_rgb(193, 225, 242)),
    );
    let y = r.center().y;
    let left = r.left() + 28.;
    logo(p, pos2(left, y - 24.), 35.);
    p.text(
        pos2(left + 46., y - 10.),
        Align2::LEFT_CENTER,
        "Wii Store",
        FontId::new(25., heavy()),
        INK,
    );
    p.circle_filled(
        pos2(left + 51., y + 15.),
        4.,
        if active {
            Color32::from_rgb(4, 176, 132)
        } else {
            Color32::from_rgb(147, 170, 195)
        },
    );
    p.text(
        pos2(left + 62., y + 15.),
        Align2::LEFT_CENTER,
        if active { "Sharing on" } else { "Sharing off" },
        FontId::new(13., heavy()),
        MUTED,
    );
    let about = ui
        .interact(
            Rect::from_min_size(pos2(24., y - 24.), vec2(180., 48.)),
            ui.id().with("about"),
            Sense::click(),
        )
        .on_hover_cursor(CursorIcon::PointingHand)
        .on_hover_text("About Wii Store");
    let id = ui.id().with("show_about");
    let mut open = about.clicked() || ui.data(|data| data.get_temp::<bool>(id).unwrap_or_default());
    if open {
        Window::new("About Wii Store")
            .open(&mut open)
            .default_width(430.)
            .show(ui.ctx(), |ui| {
                ui.label(concat!("Wii Store ", env!("CARGO_PKG_VERSION")));
                ui.collapsing("Nunito font license", |ui| {
                    ScrollArea::vertical().max_height(280.).show(ui, |ui| {
                        ui.label(include_str!("../assets/Nunito-OFL.txt"));
                    });
                });
            });
        ui.data_mut(|data| data.insert_temp(id, open));
    }
    let mut next = tab;
    let mut x = left + 174.;
    let right = r.right() - 24.;
    let shop_width = ((right - x - 374.) / 2.).clamp(210., 263.);
    for (i, name, caption) in [
        (1, "Roms Games Shop", "Download games"),
        (2, "Open Shop Channel", "Download apps"),
    ] {
        let bounds = Rect::from_min_size(pos2(x, y - 34.), vec2(shop_width, 68.));
        let resp = ui
            .interact(bounds, ui.id().with(("nav", i)), Sense::click())
            .on_hover_cursor(CursorIcon::PointingHand);
        let on = tab == i;
        let fill = if on {
            BLUE
        } else if resp.hovered() {
            PALE
        } else {
            Color32::from_rgb(244, 251, 255)
        };
        p.rect_filled(bounds, 19, fill);
        p.rect_stroke(
            bounds,
            19,
            if resp.hovered() || resp.has_focus() {
                Stroke::new(2_f32, AQUA)
            } else {
                Stroke::new(
                    1_f32,
                    if on {
                        BLUE
                    } else {
                        Color32::from_rgb(187, 221, 242)
                    },
                )
            },
            StrokeKind::Inside,
        );
        let icon = pos2(x + 32., y);
        let accent = if i == 1 {
            BLUE
        } else {
            Color32::from_rgb(0, 158, 198)
        };
        let icon_bg = if on { WHITE } else { accent };
        p.rect_filled(Rect::from_center_size(icon, Vec2::splat(40.)), 12, icon_bg);
        glyph(p, i, icon, if on { BLUE } else { WHITE }, icon_bg);
        p.text(
            pos2(x + 62., y - 11.),
            Align2::LEFT_CENTER,
            name,
            FontId::new(if shop_width < 228. { 15. } else { 16.5 }, heavy()),
            if on { WHITE } else { INK },
        );
        p.text(
            pos2(x + 62., y + 12.),
            Align2::LEFT_CENTER,
            caption,
            FontId::new(14., heavy()),
            if on { WHITE } else { BLUE },
        );
        if resp.clicked() {
            next = i;
        }
        x += shop_width + 12.;
    }
    let step = (right - x - 12.) / 4.;
    for (i, name, pad) in [
        (0, "Shared folders", 14.),
        (3, "My games", -5.),
        (4, "Friends", -10.),
        (5, "Remote Play", 1.),
    ] {
        let width = step + pad;
        let bounds = Rect::from_min_size(pos2(x, y - 34.), vec2(width, 68.));
        let resp = ui
            .interact(bounds, ui.id().with(("nav", i)), Sense::click())
            .on_hover_cursor(CursorIcon::PointingHand);
        let on = tab == i;
        let fill = if on { PALE } else { WHITE };
        if on || resp.hovered() || resp.has_focus() {
            p.rect_filled(bounds, 18, fill);
            p.rect_stroke(
                bounds,
                18,
                Stroke::new(
                    2_f32,
                    if on {
                        AQUA
                    } else {
                        Color32::from_rgb(176, 218, 242)
                    },
                ),
                StrokeKind::Inside,
            );
        }
        glyph(p, i, bounds.center() - vec2(0., 10.), BLUE, fill);
        p.text(
            bounds.center() + vec2(0., 16.),
            Align2::CENTER_CENTER,
            name,
            FontId::new(if step < 92. { 13. } else { 14. }, heavy()),
            if on { BLUE } else { INK },
        );
        if resp.clicked() {
            next = i;
        }
        x += width + 4.;
    }
    next
}

pub fn segment(text: &str, width: f32, selected: bool) -> Button<'static> {
    Button::new(bold(text, 15.).color(if selected { WHITE } else { BLUE }))
        .min_size(vec2(width, 36.))
        .corner_radius(18)
        .fill(if selected { BLUE } else { PALE })
}

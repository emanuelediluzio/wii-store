// Local invitations connect directly to a room. Friends everywhere is opt-in
// and uses a separate identity that never goes to a room host.
use crate::avatars;
use crate::theme::{self, AQUA, BLUE, INK, MUTED, PALE, WHITE};
use eframe::egui::{self, Color32, Ui};
use serde::{Deserialize, Serialize};
use std::{
    collections::{HashMap, HashSet, VecDeque},
    fs,
    io::{self, Read},
    path::Path,
    sync::{mpsc, Mutex, OnceLock},
    time::{Duration, Instant},
};
use tiny_http::{Request, Response};
use uuid::Uuid;

const MAX_BODY: usize = 560;
const MAX_VALUE: usize = 96;
const MAX_MESSAGES: usize = 150;
const MAX_RESPONSE: u64 = 32768;

struct Member {
    nick: String,
    bio: String,
    icon: String,
    seen: Instant,
    last: Option<Instant>,
    favorites: HashSet<String>,
}
struct Message {
    from: String,
    to: Option<String>,
    kind: &'static str,
    text: String,
}
#[derive(Default)]
struct Room {
    members: HashMap<String, Member>,
    messages: VecDeque<Message>,
    /// Game title -> how many times someone in the room started it.
    plays: HashMap<String, u32>,
}
static ROOM: OnceLock<Mutex<Room>> = OnceLock::new();
pub fn key() -> &'static str {
    static KEY: OnceLock<String> = OnceLock::new();
    KEY.get_or_init(|| format!("{:024}{:08}", 0, Uuid::new_v4().as_u128() % 100_000_000))
}
/// The short room code friends type on a Wii: the last 8 digits of the key.
pub fn code() -> &'static str {
    &key()[24..]
}
/// "ip:code", "ip code" or "ip:32-hex-key" -> (ip, key).
pub fn parse_invitation(addr: &str) -> Option<(std::net::Ipv4Addr, String)> {
    let addr = addr.trim();
    let (ip, k) = addr.split_once([':', ' ', '/'])?;
    let ip: std::net::Ipv4Addr = ip.trim().parse().ok()?;
    let k = k.trim();
    let k = if (1..=8).contains(&k.len()) && k.bytes().all(|c| c.is_ascii_digit()) {
        format!("{:024}{:0>8}", 0, k)
    } else {
        k.to_string()
    };
    (k.len() == 32 && Uuid::parse_str(&k).is_ok()).then_some((ip, k))
}
/// A preset avatar name or a 12x12 / 16x16 grayscale photo in hex.
fn valid_icon(s: &str) -> bool {
    avatars::NAMES.contains(&s)
        || ((s.len() == 144 || s.len() == 256) && s.bytes().all(|c| c.is_ascii_hexdigit()))
}
impl Room {
    fn update(&mut self, body: &str) -> Result<String, u16> {
        if !body.bytes().all(|c| (32..127).contains(&c)) {
            return Err(400);
        }
        let fields: Vec<_> = body.splitn(6, '|').collect();
        let &[id, nick, icon, bio, op, value] = fields.as_slice() else {
            return Err(400);
        };
        if id.len() != 32
            || Uuid::parse_str(id).is_err()
            || !(2..=16).contains(&nick.len())
            || !nick
                .bytes()
                .all(|c| c.is_ascii_alphanumeric() || b"_-".contains(&c))
            || !valid_icon(icon)
            || bio.len() > 40
            || bio.contains('|')
            || value.len() > MAX_VALUE
            || value.contains('|')
            || !matches!(op, "poll" | "say" | "invite" | "star" | "play")
        {
            return Err(400);
        }
        if self
            .members
            .iter()
            .any(|(k, m)| k != id && m.nick.eq_ignore_ascii_case(nick))
        {
            return Err(409);
        }
        if !self.members.contains_key(id) && self.members.len() >= 24 {
            return Err(503);
        }
        let find = |members: &HashMap<String, Member>, who: &str| {
            members
                .iter()
                .find(|(k, m)| *k != id && m.nick.eq_ignore_ascii_case(who))
                .map(|(k, m)| (k.clone(), m.nick.clone()))
        };
        let favorite = if op == "star" {
            Some(find(&self.members, value).ok_or(404u16)?.0)
        } else {
            None
        };
        // "@Nick text" is a private message for Nick only.
        let (to, text) = match value.strip_prefix('@') {
            Some(rest) if matches!(op, "say" | "invite") => {
                let (who, text) = rest.split_once(' ').unwrap_or((rest, ""));
                (Some(find(&self.members, who).ok_or(404u16)?.1), text)
            }
            _ => (None, value),
        };
        let now = Instant::now();
        let user = self.members.entry(id.into()).or_insert_with(|| Member {
            nick: nick.into(),
            icon: icon.into(),
            bio: bio.into(),
            seen: now,
            last: None,
            favorites: HashSet::new(),
        });
        user.seen = now;
        user.nick = nick.into();
        user.icon = icon.into();
        user.bio = bio.into();
        if let Some(target) = favorite {
            if !user.favorites.remove(&target) {
                user.favorites.insert(target);
            }
        }
        if op == "play" {
            let title = text.trim();
            if title.is_empty() || title.starts_with('@') {
                return Err(400);
            }
            *self.plays.entry(title.into()).or_default() += 1;
            if self.plays.len() > 200 {
                let low = self.plays.iter().min_by_key(|p| *p.1).map(|p| p.0.clone());
                if let Some(k) = low {
                    self.plays.remove(&k);
                }
            }
        }
        if matches!(op, "say" | "invite" | "play") {
            if text.trim().is_empty() {
                return Err(400);
            }
            if user
                .last
                .is_some_and(|t| t.elapsed() < Duration::from_millis(450))
            {
                return Err(429);
            }
            user.last = Some(now);
            self.messages.push_back(Message {
                from: nick.into(),
                to,
                kind: match op {
                    "invite" => "invite",
                    "play" => "play",
                    _ => "say",
                },
                text: text.trim().into(),
            });
            if self.messages.len() > MAX_MESSAGES {
                self.messages.pop_front();
            }
        }
        let favorites = &self.members[id].favorites;
        let mut people: Vec<_> = self
            .members
            .iter()
            .map(|(k, m)| {
                (
                    k != id,
                    !favorites.contains(k),
                    m.seen.elapsed().as_secs() >= 20,
                    m.nick.to_lowercase(),
                    format!(
                        "P|{}|{}|{}|{}|{}",
                        m.nick,
                        (m.seen.elapsed().as_secs() < 20) as u8,
                        favorites.contains(k) as u8,
                        m.icon,
                        m.bio
                    ),
                )
            })
            .collect();
        // Me first, then favorites, then online friends, then by name.
        people.sort();
        let mut out: Vec<String> = people.into_iter().map(|p| p.4).collect();
        out.extend(
            self.messages
                .iter()
                .filter(|m| {
                    m.to.as_ref().is_none_or(|to| {
                        to.eq_ignore_ascii_case(nick) || m.from.eq_ignore_ascii_case(nick)
                    })
                })
                .map(|m| {
                    format!(
                        "M|{}|{}|{}|{}",
                        m.from,
                        m.to.as_deref().unwrap_or(""),
                        m.kind,
                        m.text
                    )
                }),
        );
        Ok(out.join("\n"))
    }
}
static PENDING: Mutex<Vec<String>> = Mutex::new(Vec::new());
/// Tell the room you started a game (sent with the next chat request).
pub fn announce(title: &str) {
    let t: String = title
        .chars()
        .filter(|c| (' '..='~').contains(c) && *c != '|')
        .take(MAX_VALUE)
        .collect();
    if !t.trim().is_empty() && !t.starts_with('@') {
        let mut p = PENDING.lock().unwrap();
        p.truncate(4);
        p.insert(0, t);
    }
}
/// Games started in this room, most played first.
pub fn plays() -> Vec<(String, u32)> {
    let room = ROOM.get_or_init(Default::default).lock().unwrap();
    let mut v: Vec<_> = room.plays.iter().map(|(k, v)| (k.clone(), *v)).collect();
    v.sort_by(|a, b| b.1.cmp(&a.1).then(a.0.cmp(&b.0)));
    v
}
pub fn serve(mut req: Request) -> io::Result<()> {
    if req.method().as_str() != "POST" || req.body_length().is_none_or(|n| n > MAX_BODY) {
        return req.respond(Response::empty(400));
    }
    let mut data = String::new();
    req.as_reader()
        .take(MAX_BODY as u64 + 1)
        .read_to_string(&mut data)?;
    let result = ROOM
        .get_or_init(Default::default)
        .lock()
        .unwrap()
        .update(&data);
    match result {
        Ok(s) => req.respond(Response::from_string(s).with_chunked_threshold(usize::MAX)),
        Err(n) => req.respond(Response::empty(n)),
    }
}

#[derive(Serialize, Deserialize)]
struct Profile {
    id: String,
    nick: String,
    bio: String,
    icon: String,
}
impl Default for Profile {
    fn default() -> Self {
        Self {
            id: Uuid::new_v4().simple().to_string(),
            nick: String::new(),
            bio: String::new(),
            icon: avatars::NAMES[0].into(),
        }
    }
}
struct Person {
    nick: String,
    online: bool,
    favorite: bool,
    icon: String,
    bio: String,
}
struct Line {
    from: String,
    to: String,
    invite: bool,
    play: bool,
    text: String,
}
#[derive(Default)]
pub struct Chat {
    profile: Profile,
    joined: bool,
    global: bool,
    global_profile: Profile,
    my_code: String,
    add_code: String,
    playing: HashMap<String, String>,
    remote: String,
    people: Vec<Person>,
    lines: Vec<Line>,
    /// Empty = room, otherwise the nickname of the private conversation.
    thread: String,
    seen: HashMap<String, usize>,
    text: String,
    status: String,
    rx: Option<mpsc::Receiver<Result<String, String>>>,
    last: Option<Instant>,
    sent: Option<String>,
}

/// Draws a preset avatar or a grayscale photo, clipped to a circle-ish rounded square.
pub fn avatar(ui: &mut Ui, code: &str, size: f32) -> egui::Response {
    let (r, resp) = ui.allocate_exact_size(egui::vec2(size, size), egui::Sense::click());
    let p = ui.painter().with_clip_rect(r);
    let rgb = |v: u32| Color32::from_rgb((v >> 16) as u8, (v >> 8) as u8, v as u8);
    let (side, pixel): (usize, Box<dyn Fn(usize) -> Color32>) =
        if let Some(k) = avatars::NAMES.iter().position(|n| *n == code) {
            let px = avatars::PIXELS[k].as_bytes();
            (
                16,
                Box::new(move |i| rgb(avatars::PALETTE[k][(px[i] - b'0') as usize])),
            )
        } else if valid_icon(code) {
            let side = if code.len() == 256 { 16 } else { 12 };
            let px = code.as_bytes().to_vec();
            (
                side,
                Box::new(move |i| {
                    let v = (px[i] as char).to_digit(16).unwrap() as u8;
                    Color32::from_rgb(v * 14, 40 + v * 13, 90 + v * 10)
                }),
            )
        } else {
            p.circle_filled(r.center(), size / 2., BLUE);
            return resp;
        };
    let cell = size / side as f32;
    for i in 0..side * side {
        p.rect_filled(
            egui::Rect::from_min_size(
                r.min + egui::vec2((i % side) as f32 * cell, (i / side) as f32 * cell),
                egui::vec2(cell + 0.5, cell + 0.5),
            ),
            0,
            pixel(i),
        );
    }
    resp
}
fn dot(ui: &mut Ui, online: bool) {
    let (r, _) = ui.allocate_exact_size(egui::vec2(10., 10.), egui::Sense::hover());
    ui.painter().circle_filled(
        r.center(),
        4.5,
        if online {
            Color32::from_rgb(31, 185, 120)
        } else {
            Color32::from_rgb(178, 194, 210)
        },
    );
}

impl Chat {
    pub fn new(home: &Path) -> Self {
        Self {
            global_profile: fs::read(home.join("friends-online.json"))
                .ok()
                .and_then(|b| serde_json::from_slice(&b).ok())
                .unwrap_or_default(),
            profile: fs::read(home.join("profile.json"))
                .ok()
                .and_then(|b| serde_json::from_slice(&b).ok())
                .unwrap_or_default(),
            ..Default::default()
        }
    }
    fn parse(&mut self, txt: &str) {
        self.my_code.clear();
        self.playing.clear();
        self.people.clear();
        self.lines.clear();
        for line in txt.lines() {
            let v: Vec<_> = line.splitn(6, '|').collect();
            match v.as_slice() {
                ["C", code] => self.my_code = code.to_string(),
                ["G", who, title] => {
                    self.playing.insert(who.to_string(), title.to_string());
                }
                ["P", who, on, star, pic, bio] => self.people.push(Person {
                    nick: who.to_string(),
                    online: *on == "1",
                    favorite: *star == "1",
                    icon: pic.to_string(),
                    bio: bio.to_string(),
                }),
                ["M", from, to, kind, text] => self.lines.push(Line {
                    from: from.to_string(),
                    to: to.to_string(),
                    invite: *kind == "invite",
                    play: *kind == "play",
                    text: text.to_string(),
                }),
                _ => {}
            }
        }
    }
    fn peer_of<'a>(&self, l: &'a Line) -> &'a str {
        if l.to.is_empty() {
            ""
        } else if l.from.eq_ignore_ascii_case(&self.profile.nick) {
            &l.to
        } else {
            &l.from
        }
    }
    fn unread(&self, peer: &str) -> usize {
        let total = self
            .lines
            .iter()
            .filter(|l| self.peer_of(l) == peer)
            .count();
        total.saturating_sub(*self.seen.get(peer).unwrap_or(&0))
    }
    fn icon_of(&self, nick: &str) -> String {
        self.people
            .iter()
            .find(|p| p.nick == nick)
            .map(|p| p.icon.clone())
            .unwrap_or_default()
    }

    fn setup(&mut self, ui: &mut Ui, home: &Path, host: Option<std::net::IpAddr>) {
        let previous = self.global;
        ui.horizontal(|ui| {
            ui.label(theme::bold("Friends", 25.).color(INK));
            ui.add_space(30.);
            if ui
                .add(theme::segment("Local room", 150., !self.global))
                .clicked()
            {
                self.global = false;
            }
            if ui
                .add(theme::segment("Friends everywhere", 205., self.global))
                .clicked()
            {
                self.global = true;
            }
        });
        if previous != self.global {
            std::mem::swap(&mut self.profile, &mut self.global_profile);
            self.status.clear();
        }
        ui.colored_label(MUTED,if self.global {
            "Use a separate online profile. The Wii Store service stores your profile, messages and game activity. Wii connections use plain HTTP."
        }else{"Host while sharing, or join a friend's room on your network or Tailscale."});
        ui.add_space(12.);
        let p = &mut self.profile;
        ui.horizontal(|ui| {
            avatar(ui, &p.icon, 122.);
            ui.add_space(14.);
            ui.vertical(|ui| {
                ui.label(egui::RichText::new("Nickname").color(MUTED));
                ui.add(
                    egui::TextEdit::singleline(&mut p.nick)
                        .char_limit(16)
                        .desired_width(448.)
                        .hint_text(if self.global {
                            "2–16 letters or digits"
                        } else {
                            "2–16 letters, digits, - or _"
                        }),
                );
                ui.add_space(6.);
                ui.label(egui::RichText::new("About me").color(MUTED));
                ui.add(
                    egui::TextEdit::singleline(&mut p.bio)
                        .char_limit(40)
                        .desired_width(448.)
                        .hint_text("Ready for Mario Kart tonight"),
                );
            });
        });
        ui.add_space(12.);
        ui.label(egui::RichText::new("Picture").color(MUTED));
        ui.horizontal_wrapped(|ui| {
            for name in avatars::NAMES {
                let chosen = p.icon == name;
                egui::Frame::new()
                    .corner_radius(16)
                    .inner_margin(4)
                    .stroke(egui::Stroke::new(
                        3_f32,
                        if chosen { AQUA } else { Color32::TRANSPARENT },
                    ))
                    .show(ui, |ui| {
                        if avatar(ui, name, 56.).on_hover_text(name).clicked() {
                            p.icon = name.into();
                        }
                    });
            }
            if !self.global
                && ui
                    .add(theme::button("Photo…", 120., false))
                    .on_hover_text("Any PNG or JPEG becomes a 16×16 portrait")
                    .clicked()
            {
                if let Some(f) = rfd::FileDialog::new()
                    .add_filter("Image", &["png", "jpg", "jpeg"])
                    .pick_file()
                {
                    match image::open(f) {
                        Ok(img) => {
                            p.icon = img
                                .resize_to_fill(16, 16, image::imageops::FilterType::Triangle)
                                .to_luma8()
                                .into_raw()
                                .iter()
                                .map(|n| char::from_digit((n / 16) as u32, 16).unwrap())
                                .collect()
                        }
                        Err(_) => self.status = "That file is not a valid image.".into(),
                    }
                }
            }
        });
        ui.add_space(14.);
        if !self.global {
            ui.horizontal(|ui| {
                ui.label(egui::RichText::new("Join a friend's room").color(MUTED));
                ui.add(
                    egui::TextEdit::singleline(&mut self.remote)
                        .password(true)
                        .desired_width(260.)
                        .hint_text("Leave blank to host while sharing"),
                );
            });
        }
        ui.add_space(10.);
        if ui
            .add(theme::button(
                if self.global {
                    "Connect online"
                } else {
                    "Join room"
                },
                180.,
                true,
            ))
            .clicked()
        {
            if self.global
                && (!(2..=16).contains(&p.nick.len())
                    || !p.nick.bytes().all(|c| c.is_ascii_alphanumeric())
                    || p.bio.contains('|'))
            {
                self.status =
                    "Use a nickname with 2–16 letters or digits and no | in your bio.".into();
            } else if !self.global && self.remote.is_empty() && host.is_none() {
                self.status = "Start sharing or paste a friend's invitation.".into();
            } else if fs::create_dir_all(home)
                .and_then(|_| {
                    fs::write(
                        home.join(if self.global {
                            "friends-online.json"
                        } else {
                            "profile.json"
                        }),
                        serde_json::to_vec(p)?,
                    )
                })
                .is_err()
            {
                self.status = "Cannot save your profile.".into();
            } else {
                self.joined = true;
                self.parse("");
                self.seen.clear();
                self.text.clear();
                self.add_code.clear();
                PENDING.lock().unwrap().clear();
                self.last = None;
                self.thread.clear();
                self.status.clear();
            }
        }
        if !self.status.is_empty() {
            ui.colored_label(Color32::from_rgb(186, 56, 77), &self.status);
        }
    }

    pub fn joined(&self) -> bool {
        self.joined
    }

    pub fn show(&mut self, ui: &mut Ui, home: &Path, host: Option<std::net::IpAddr>) {
        if !self.joined {
            egui::ScrollArea::vertical()
                .auto_shrink([false, false])
                .show(ui, |ui| {
                    ui.vertical_centered(|ui| {
                        ui.set_max_width(744.);
                        ui.add_space(12.);
                        ui.with_layout(egui::Layout::top_down(egui::Align::Min), |ui| {
                            theme::panel()
                                .inner_margin(egui::Margin::symmetric(32, 24))
                                .show(ui, |ui| {
                                    ui.set_width(ui.available_width());
                                    ui.spacing_mut().item_spacing = egui::vec2(12., 8.);
                                    ui.spacing_mut().interact_size.y = 32.;
                                    self.setup(ui, home, host);
                                });
                        });
                    });
                });
            return;
        }
        self.receive();
        let mut action: Option<(&str, String)> = None;
        // Header: me, invitation, profile.
        ui.horizontal(|ui| {
            avatar(ui, &self.profile.icon, 44.);
            ui.vertical(|ui| {
                ui.label(theme::bold(&self.profile.nick, 19.).color(INK));
                ui.label(egui::RichText::new(&self.profile.bio).color(MUTED));
            });
            ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                if ui.add(theme::button("Edit profile", 150., false)).clicked() {
                    self.joined = false;
                    self.rx = None;
                    self.sent = None;
                }
                if self.global {
                    if !self.my_code.is_empty()
                        && ui.button(format!("Copy code  {}", self.my_code)).clicked()
                    {
                        ui.ctx().copy_text(self.my_code.clone());
                    }
                } else if let Some(ip) = host {
                    if ui
                        .add(theme::button("Copy invitation", 170., false))
                        .on_hover_text("Opens the room only, never your library")
                        .clicked()
                    {
                        ui.ctx().copy_text(format!("{ip}:{}", code()));
                        self.status = "Invitation copied.".into();
                    }
                    if self.remote.is_empty() {
                        ui.label(
                            egui::RichText::new(format!("Room  {ip}   code {}", code()))
                                .color(MUTED)
                                .size(14.),
                        )
                        .on_hover_text("On a Wii: Friends › Join a room, then type this");
                    }
                }
            });
        });
        if !self.joined {
            return;
        }
        ui.add_space(10.);
        if self.global {
            ui.horizontal(|ui| {
                ui.add(
                    egui::TextEdit::singleline(&mut self.add_code)
                        .desired_width(180.)
                        .hint_text("0000-0000-0000")
                        .char_limit(14),
                );
                if ui
                    .add_enabled(self.rx.is_none(), egui::Button::new("Add friend"))
                    .clicked()
                {
                    let digits = self.add_code.replace(['-', ' '], "");
                    if digits.len() == 12 && digits.bytes().all(|b| b.is_ascii_digit()) {
                        action = Some((
                            "add",
                            format!("{}-{}-{}", &digits[..4], &digits[4..8], &digits[8..]),
                        ));
                    } else {
                        self.status = "Enter all 12 digits.".into();
                    }
                }
                if !self.thread.is_empty()
                    && ui
                        .add_enabled(
                            self.rx.is_none(),
                            egui::Button::new(format!("Remove {}", self.thread)),
                        )
                        .clicked()
                {
                    action = Some(("remove", std::mem::take(&mut self.thread)));
                }
            });
        }
        let height = (ui.available_height() - 70.).max(260.);
        ui.horizontal_top(|ui| {
            // Sidebar: room + friends.
            egui::Frame::new()
                .fill(PALE)
                .corner_radius(18)
                .inner_margin(10)
                .show(ui, |ui| {
                    ui.set_width(232.);
                    ui.set_height(height);
                    ui.vertical(|ui| {
                        egui::ScrollArea::vertical()
                            .id_salt("people")
                            .show(ui, |ui| {
                                let room_unread = self.unread("");
                                if self.entry(ui, "", "Room", "Everyone here", true, room_unread) {
                                    self.thread.clear();
                                }
                                ui.add_space(6.);
                                ui.label(egui::RichText::new("FRIENDS").small().color(MUTED));
                                let me = self.profile.nick.clone();
                                let people: Vec<_> = self
                                    .people
                                    .iter()
                                    .filter(|p| !p.nick.eq_ignore_ascii_case(&me))
                                    .map(|p| {
                                        (
                                            p.nick.clone(),
                                            p.icon.clone(),
                                            self.playing.get(&p.nick).unwrap_or(&p.bio).clone(),
                                            p.online,
                                            p.favorite,
                                        )
                                    })
                                    .collect();
                                if people.is_empty() {
                                    ui.label(
                                        egui::RichText::new(
                                            "Nobody else yet. Share your invitation.",
                                        )
                                        .color(MUTED),
                                    );
                                }
                                for (nick, icon, bio, online, fav) in people {
                                    let unread = self.unread(&nick);
                                    ui.horizontal(|ui| {
                                        if self.entry(ui, &icon, &nick, &bio, online, unread) {
                                            self.thread = nick.clone();
                                        }
                                        let star = if fav { "★" } else { "☆" };
                                        if ui
                                            .add(
                                                egui::Button::new(
                                                    egui::RichText::new(star).color(BLUE).size(18.),
                                                )
                                                .frame(false),
                                            )
                                            .on_hover_text(if fav {
                                                "Remove favorite"
                                            } else {
                                                "Favorite"
                                            })
                                            .clicked()
                                            && self.rx.is_none()
                                        {
                                            action = Some(("star", nick.clone()));
                                        }
                                    });
                                }
                            });
                    });
                });
            ui.add_space(12.);
            // Conversation.
            ui.vertical(|ui| {
                let peer = self.thread.clone();
                let total = self
                    .lines
                    .iter()
                    .filter(|l| self.peer_of(l) == peer)
                    .count();
                self.seen.insert(peer.clone(), total);
                ui.horizontal(|ui| {
                    if peer.is_empty() {
                        ui.label(theme::bold("Room", 20.).color(INK));
                        ui.label(
                            egui::RichText::new("Everyone in the room can read this").color(MUTED),
                        );
                    } else {
                        avatar(ui, &self.icon_of(&peer), 30.);
                        ui.label(theme::bold(&peer, 20.).color(INK));
                        ui.label(egui::RichText::new("Private chat").color(MUTED));
                    }
                });
                ui.add_space(6.);
                let width = ui.available_width();
                egui::ScrollArea::vertical()
                    .id_salt(("talk", peer.clone()))
                    .stick_to_bottom(true)
                    .max_height(height - 40.)
                    .auto_shrink([false, false])
                    .show(ui, |ui| {
                        ui.set_width(width - 8.);
                        let lines: Vec<_> = self
                            .lines
                            .iter()
                            .filter(|l| self.peer_of(l) == peer)
                            .map(|l| (l.from.clone(), l.invite, l.play, l.text.clone()))
                            .collect();
                        if lines.is_empty() {
                            ui.add_space(40.);
                            ui.vertical_centered(|ui| {
                                ui.label(
                                    egui::RichText::new(if peer.is_empty() {
                                        "Say hello to the room!"
                                    } else {
                                        "Start a private conversation."
                                    })
                                    .color(MUTED)
                                    .size(17.),
                                )
                            });
                        }
                        for (from, invite, play, text) in lines {
                            if play {
                                ui.vertical_centered(|ui| {
                                    ui.label(
                                        egui::RichText::new(format!("▶  {from} started {text}"))
                                            .color(MUTED)
                                            .size(14.),
                                    )
                                });
                                ui.add_space(4.);
                                continue;
                            }
                            let mine = from.eq_ignore_ascii_case(&self.profile.nick);
                            let icon = self.icon_of(&from);
                            self.bubble(ui, &from, &icon, invite, &text, mine, peer.is_empty());
                        }
                    });
            });
        });
        ui.add_space(8.);
        ui.horizontal(|ui| {
            for face in [":)", ":D", "<3", ";)", ":P", "GG"] {
                if ui
                    .add(
                        egui::Button::new(egui::RichText::new(face).color(BLUE))
                            .corner_radius(14)
                            .fill(PALE),
                    )
                    .clicked()
                    && self.text.len() < 70
                {
                    self.text.push_str(face);
                }
            }
            let send_w = 104.;
            let edit = ui.add(
                egui::TextEdit::singleline(&mut self.text)
                    .char_limit(72)
                    .desired_width((ui.available_width() - 2. * send_w - 24.).max(120.))
                    .margin(egui::Margin::symmetric(12, 10))
                    .hint_text(if self.thread.is_empty() {
                        "Message the room, or a game + friend code".to_string()
                    } else {
                        format!("Message {}", self.thread)
                    }),
            );
            let ready = self.rx.is_none() && !self.text.trim().is_empty();
            let enter = edit.lost_focus() && ui.input(|i| i.key_pressed(egui::Key::Enter));
            if ui
                .add_enabled(ready, theme::button("Send", send_w, true))
                .clicked()
                || (enter && ready)
            {
                action = Some(("say", self.text.clone()));
                self.sent = Some(self.text.clone());
                edit.request_focus();
            }
            if ui
                .add_enabled(ready, theme::button("Invite", send_w, false))
                .on_hover_text("Send as a game invitation, e.g. MARIO KART 1234-5678-9000")
                .clicked()
            {
                action = Some(("invite", self.text.clone()));
                self.sent = Some(self.text.clone());
            }
        });
        if !self.status.is_empty() {
            ui.colored_label(MUTED, &self.status);
        }
        ui.ctx().request_repaint_after(Duration::from_millis(200));
        self.send_if_due(host, action, false);
    }

    fn receive(&mut self) {
        if let Some(Ok(result)) = self.rx.as_ref().map(|r| r.try_recv()) {
            self.rx = None;
            match result {
                Ok(txt) => {
                    // A status response carries a count, not a new conversation.
                    if !txt
                        .lines()
                        .nth(1)
                        .is_some_and(|line| line.starts_with("S|"))
                    {
                        self.parse(&txt);
                    }
                    self.status.clear();
                    if self.sent.as_ref() == Some(&self.text) {
                        self.text.clear();
                    }
                }
                Err(e) => self.status = e,
            }
            self.sent = None;
        }
    }

    // Keep presence and Dolphin launches visible after leaving the Friends tab.
    pub fn background(&mut self, ctx: &egui::Context, host: Option<std::net::IpAddr>) {
        if !self.joined {
            return;
        }
        self.receive();
        self.send_if_due(host, None, true);
        ctx.request_repaint_after(Duration::from_secs(2));
    }

    fn send_if_due(
        &mut self,
        host: Option<std::net::IpAddr>,
        action: Option<(&str, String)>,
        background: bool,
    ) {
        let interval = if background { 12 } else { 2 };
        if self.rx.is_none()
            && (action.is_some()
                || !PENDING.lock().unwrap().is_empty()
                || self
                    .last
                    .is_none_or(|t| t.elapsed() > Duration::from_secs(interval)))
        {
            let pending = if action.is_none() {
                PENDING.lock().unwrap().pop()
            } else {
                None
            };
            let (op, mut value) = action.or(pending.map(|t| ("play", t))).unwrap_or((
                if background && self.global {
                    "status"
                } else {
                    "poll"
                },
                String::new(),
            ));
            let private = matches!(op, "invite" | "say") && !self.thread.is_empty();
            let op = if private && self.global && op == "invite" {
                value = format!("Invite: {value}");
                "say"
            } else {
                op
            };
            if private {
                value = format!("@{} {value}", self.thread);
            }
            let p = &self.profile;
            let body = format!(
                "{}|{}|{}|{}|{op}|{}",
                p.id,
                p.nick,
                p.icon,
                p.bio,
                value.replace('|', "/")
            );
            let addr = if self.remote.is_empty() {
                host.map(|ip| format!("{ip}:{}", key())).unwrap_or_default()
            } else {
                self.remote.clone()
            };
            let (tx, rx) = mpsc::channel();
            self.rx = Some(rx);
            self.last = Some(Instant::now());
            let global = self.global;
            std::thread::spawn(move || {
                let _ = tx.send(if global {
                    post(
                        "https://wiistore-friends.emanuelediluzio0.workers.dev/v1/friends",
                        body,
                    )
                } else {
                    request(&addr, body)
                });
            });
        }
    }

    fn entry(
        &self,
        ui: &mut Ui,
        icon: &str,
        title: &str,
        sub: &str,
        online: bool,
        unread: usize,
    ) -> bool {
        let selected = self.thread == if icon.is_empty() { "" } else { title };
        let frame = egui::Frame::new()
            .fill(if selected {
                WHITE
            } else {
                Color32::TRANSPARENT
            })
            .stroke(egui::Stroke::new(
                if selected { 2_f32 } else { 0_f32 },
                if selected { AQUA } else { Color32::TRANSPARENT },
            ))
            .corner_radius(14)
            .inner_margin(egui::Margin::symmetric(8, 6));
        let resp = frame
            .show(ui, |ui| {
                ui.set_width(if icon.is_empty() { 196. } else { 168. });
                ui.horizontal(|ui| {
                    if icon.is_empty() {
                        let (r, _) =
                            ui.allocate_exact_size(egui::vec2(38., 38.), egui::Sense::hover());
                        ui.painter().rect_filled(r, 12, WHITE);
                        theme::logo(ui.painter(), r.min + egui::vec2(8., 8.), 22.);
                    } else {
                        avatar(ui, icon, 38.);
                    }
                    ui.vertical(|ui| {
                        ui.horizontal(|ui| {
                            ui.label(theme::bold(title, 16.).color(INK));
                            if !icon.is_empty() {
                                dot(ui, online);
                            }
                            if unread > 0 {
                                ui.label(
                                    egui::RichText::new(format!(" {unread} "))
                                        .color(WHITE)
                                        .background_color(BLUE)
                                        .small(),
                                );
                            }
                        });
                        ui.add(
                            egui::Label::new(egui::RichText::new(sub).color(MUTED).small())
                                .truncate(),
                        );
                    });
                });
            })
            .response
            .interact(egui::Sense::click());
        resp.on_hover_cursor(egui::CursorIcon::PointingHand)
            .clicked()
    }

    #[allow(clippy::too_many_arguments)]
    fn bubble(
        &self,
        ui: &mut Ui,
        from: &str,
        icon: &str,
        invite: bool,
        text: &str,
        mine: bool,
        room: bool,
    ) {
        let layout = if mine {
            egui::Layout::right_to_left(egui::Align::TOP)
        } else {
            egui::Layout::left_to_right(egui::Align::TOP)
        };
        ui.with_layout(layout, |ui| {
            if !mine {
                avatar(ui, icon, 34.);
            }
            let max = (ui.available_width() * 0.7).max(200.);
            egui::Frame::new()
                .fill(if mine { BLUE } else { WHITE })
                .stroke(egui::Stroke::new(
                    if invite { 2.5_f32 } else { 1_f32 },
                    if invite {
                        AQUA
                    } else {
                        Color32::from_rgb(196, 228, 245)
                    },
                ))
                .corner_radius(16)
                .inner_margin(egui::Margin::symmetric(14, 9))
                .show(ui, |ui| {
                    let natural = ui.fonts(|f| {
                        f.layout_no_wrap(text.to_owned(), egui::FontId::proportional(16.), INK)
                            .size()
                            .x
                    });
                    let head = if invite {
                        130.
                    } else if !mine && room {
                        60.
                    } else {
                        0.
                    };
                    ui.set_width(natural.max(head).min(max));
                    ui.vertical(|ui| {
                        if !mine && room {
                            ui.label(theme::bold(from, 14.).color(BLUE));
                        }
                        if invite {
                            ui.label(theme::bold("GAME INVITATION", 12.).color(if mine {
                                PALE
                            } else {
                                AQUA
                            }));
                        }
                        ui.add(
                            egui::Label::new(egui::RichText::new(text).size(16.).color(if mine {
                                WHITE
                            } else {
                                INK
                            }))
                            .wrap(),
                        );
                    });
                });
        });
        ui.add_space(6.);
    }
}
fn request(addr: &str, body: String) -> Result<String, String> {
    let invalid = "Enter a valid LAN or Tailscale invitation (address and room code).";
    let (ip, k) = parse_invitation(addr).ok_or(invalid)?;
    if !(ip.is_private()
        || ip.is_loopback()
        || ip.octets()[0] == 100 && (64..128).contains(&ip.octets()[1]))
    {
        return Err(invalid.into());
    }
    post(&format!("http://{ip}:8090/{k}/api/v1/friends"), body)
}
fn post(url: &str, body: String) -> Result<String, String> {
    let agent: ureq::Agent = ureq::Agent::config_builder()
        .max_redirects(0)
        .timeout_global(Some(Duration::from_secs(4)))
        .build()
        .into();
    let mut response = agent.post(url).send(body.as_str()).map_err(|e| match e {
        ureq::Error::StatusCode(409) => "Nickname taken. Edit your profile and choose another.",
        ureq::Error::StatusCode(404) => "Friend or code not found.",
        ureq::Error::StatusCode(429) => "Slow down a little.",
        ureq::Error::StatusCode(400) => {
            "Use 2–16 letters, numbers, - or _ for the nickname. Plain English characters only."
        }
        _ => "Room unavailable. Check sharing and invitation.",
    })?;
    response
        .body_mut()
        .with_config()
        .limit(MAX_RESPONSE)
        .read_to_string()
        .map_err(|_| "Invalid response".into())
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn worker_snapshot_is_scoped_to_the_current_room() {
        let mut chat = Chat::default();
        chat.profile.nick = "Mac".into();
        chat.parse("C|123456789012\nP|Wii|1|1|Star|Ready\nG|Wii|Kart\nM|Wii|Mac|say|Hello\nM|Mac|Wii|invite|Kart");
        assert_eq!(chat.my_code, "123456789012");
        assert!(chat.people[0].online && chat.people[0].favorite);
        assert_eq!(chat.playing["Wii"], "Kart");
        assert_eq!(chat.unread("Wii"), 2);
        assert_eq!(chat.unread(""), 0);
        chat.parse("");
        assert!(chat.my_code.is_empty() && chat.playing.is_empty());
        assert!(chat.people.is_empty() && chat.lines.is_empty());
    }
    #[test]
    fn room_contract() {
        let mut r = Room::default();
        let a = Uuid::new_v4().simple();
        let b = Uuid::new_v4().simple();
        let c = Uuid::new_v4().simple();
        assert!(r
            .update(&format!("{a}|Mac|Star|Hello|invite|Mario Kart 123"))
            .is_ok());
        assert_eq!(r.update(&format!("{b}|MAC|Moon||poll|")), Err(409));
        let data = r.update(&format!("{b}|Wii|Moon||star|Mac")).unwrap();
        assert!(data.contains("P|Mac|1|1|Star|Hello"));
        assert!(data.contains("M|Mac||invite|Mario Kart 123"));
        assert!(!data.contains(&a.to_string()));
        assert!(r.update("bad").is_err());
        // Private messages reach only sender and recipient.
        r.update(&format!("{c}|Eve|Sun||poll|")).unwrap();
        std::thread::sleep(Duration::from_millis(460));
        let mine = r
            .update(&format!("{b}|Wii|Moon||say|@mac see you at 9"))
            .unwrap();
        assert!(mine.contains("M|Wii|Mac|say|see you at 9"));
        let theirs = r.update(&format!("{a}|Mac|Star|Hello|poll|")).unwrap();
        assert!(theirs.contains("M|Wii|Mac|say|see you at 9"));
        let other = r.update(&format!("{c}|Eve|Sun||poll|")).unwrap();
        assert!(!other.contains("see you at 9"));
        assert_eq!(r.update(&format!("{c}|Eve|Sun||say|@nobody hi")), Err(404));
        // 16x16 photos are accepted.
        let photo = "a".repeat(256);
        assert!(r.update(&format!("{c}|Eve|{photo}||poll|")).is_ok());
        // Started games are announced to everyone and counted.
        std::thread::sleep(Duration::from_millis(460));
        let all = r.update(&format!("{c}|Eve|Sun||play|Wii Sports")).unwrap();
        assert!(all.contains("M|Eve||play|Wii Sports"));
        assert_eq!(r.plays.get("Wii Sports"), Some(&1));
        assert_eq!(r.update(&format!("{c}|Eve|Sun||play|@Mac x")), Err(400));
    }
    #[test]
    fn invitations() {
        let (ip, k) = parse_invitation("192.168.1.20:4821").unwrap();
        assert_eq!(ip.to_string(), "192.168.1.20");
        assert_eq!(k, format!("{}{}", "0".repeat(28), "4821"));
        assert_eq!(parse_invitation("10.0.0.2 00004821").unwrap().1, k);
        let full = Uuid::new_v4().simple().to_string();
        assert_eq!(
            parse_invitation(&format!("10.0.0.2:{full}")).unwrap().1,
            full
        );
        assert!(parse_invitation("10.0.0.2:abc").is_none());
        assert_eq!(key().len(), 32);
        assert_eq!(code().len(), 8);
    }
}

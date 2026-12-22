// A small, opt-in room for a trusted LAN. Room invitations never grant library access.
use eframe::egui::{self, Ui};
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
const ICONS: [&str; 6] = ["Star", "Cloud", "Wave", "Leaf", "Moon", "Sun"];
struct Member {
    nick: String,
    bio: String,
    icon: String,
    seen: Instant,
    last: Option<Instant>,
    favorites: HashSet<String>,
}
#[derive(Default)]
struct Room {
    members: HashMap<String, Member>,
    messages: VecDeque<String>,
}
static ROOM: OnceLock<Mutex<Room>> = OnceLock::new();
pub fn key() -> &'static str {
    static KEY: OnceLock<String> = OnceLock::new();
    KEY.get_or_init(|| Uuid::new_v4().simple().to_string())
}
fn valid_icon(s: &str) -> bool {
    ICONS.contains(&s) || (s.len() == 144 && s.bytes().all(|c| c.is_ascii_hexdigit()))
}
impl Room {
    fn update(&mut self, body: &str) -> Result<String, u16> {
        if !body.bytes().all(|c| (32..127).contains(&c)) {
            return Err(400);
        }
        let fields: Vec<_> = body.split('|').collect();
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
            || value.len() > 72
            || !matches!(op, "poll" | "say" | "invite" | "star")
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
        let now = Instant::now();
        let favorite = if op == "star" {
            Some(
                self.members
                    .iter()
                    .find(|(_, m)| m.nick.eq_ignore_ascii_case(value))
                    .ok_or(404u16)?
                    .0
                    .clone(),
            )
        } else {
            None
        };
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
        if matches!(op, "say" | "invite") {
            if value.trim().is_empty() {
                return Err(400);
            }
            if user
                .last
                .is_some_and(|t| t.elapsed() < Duration::from_millis(450))
            {
                return Err(429);
            }
            user.last = Some(now);
            self.messages.push_back(format!("M|{nick}|{op}|{value}"));
            if self.messages.len() > 40 {
                self.messages.pop_front();
            }
        }
        let favorites = &self.members[id].favorites;
        let mut people: Vec<_> = self
            .members
            .iter()
            .map(|(k, m)| {
                format!(
                    "P|{}|{}|{}|{}|{}",
                    m.nick,
                    (m.seen.elapsed().as_secs() < 20) as u8,
                    favorites.contains(k) as u8,
                    m.icon,
                    m.bio
                )
            })
            .collect();
        people.sort_by_key(|s| {
            let v: Vec<_> = s.split('|').collect();
            (v[3] != "1", v[2] != "1", v[1].to_owned())
        });
        people.extend(self.messages.iter().cloned());
        Ok(people.join("\n"))
    }
}
pub fn serve(mut req: Request) -> io::Result<()> {
    if req.method().as_str() != "POST" || req.body_length().is_none_or(|n| n > 340) {
        return req.respond(Response::empty(400));
    }
    let mut data = String::new();
    req.as_reader().take(341).read_to_string(&mut data)?;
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
            icon: "Star".into(),
        }
    }
}
#[derive(Default)]
pub struct Chat {
    profile: Profile,
    joined: bool,
    remote: String,
    content: String,
    text: String,
    status: String,
    rx: Option<mpsc::Receiver<Result<String, String>>>,
    last: Option<Instant>,
    sent: Option<String>,
}
fn icon(ui: &mut Ui, code: &str) {
    let (r, _) = ui.allocate_exact_size(egui::vec2(36., 36.), egui::Sense::hover());
    if code.len() == 144 && valid_icon(code) {
        for (i, b) in code.bytes().enumerate() {
            let v = (b as char).to_digit(16).unwrap() as u8;
            ui.painter().rect_filled(
                egui::Rect::from_min_size(
                    r.min + egui::vec2((i % 12) as f32 * 3., (i / 12) as f32 * 3.),
                    egui::vec2(3., 3.),
                ),
                0,
                egui::Color32::from_rgb(v * 14, 40 + v * 13, 90 + v * 10),
            );
        }
    } else {
        ui.painter()
            .circle_filled(r.center(), 17., crate::theme::BLUE);
        ui.painter().text(
            r.center(),
            egui::Align2::CENTER_CENTER,
            code.chars().next().unwrap_or('?'),
            egui::FontId::proportional(19.),
            egui::Color32::WHITE,
        );
    }
}
impl Chat {
    pub fn new(home: &Path) -> Self {
        Self {
            profile: fs::read(home.join("profile.json"))
                .ok()
                .and_then(|b| serde_json::from_slice(&b).ok())
                .unwrap_or_default(),
            ..Default::default()
        }
    }
    pub fn show(&mut self, ui: &mut Ui, home: &Path, host: Option<std::net::IpAddr>) {
        ui.heading("Friends");
        ui.label("Private room on a trusted network  ·  All members can read the last 40 messages. Use plain English characters.");
        if let Some(ip) = host {
            if ui.button("Copy room invitation").clicked() {
                ui.ctx().copy_text(format!("{ip}:{}", key()));
            }
        }
        let p = &mut self.profile;
        if !self.joined {
            ui.horizontal(|ui| {
                ui.label("Room invitation");
                ui.add(
                    egui::TextEdit::singleline(&mut self.remote)
                        .password(true)
                        .hint_text("Blank to host when sharing"),
                );
            });
            ui.horizontal(|ui| {
                icon(ui, &p.icon);
                ui.label("Nickname");
                ui.add(
                    egui::TextEdit::singleline(&mut p.nick)
                        .char_limit(16)
                        .desired_width(150.),
                );
                ui.label("About");
                ui.add(egui::TextEdit::singleline(&mut p.bio).char_limit(40));
            });
            ui.horizontal_wrapped(|ui| {
                for name in ICONS {
                    ui.selectable_value(&mut p.icon, name.into(), name);
                }
                if ui
                    .button("Photo…")
                    .on_hover_text("Convert to a small blue pixel portrait")
                    .clicked()
                {
                    if let Some(f) = rfd::FileDialog::new()
                        .add_filter("Image", &["png", "jpg", "jpeg"])
                        .pick_file()
                    {
                        match image::open(f) {
                            Ok(img) => {
                                p.icon = img
                                    .resize_to_fill(12, 12, image::imageops::FilterType::Triangle)
                                    .to_luma8()
                                    .into_raw()
                                    .iter()
                                    .map(|n| char::from_digit((n / 16) as u32, 16).unwrap())
                                    .collect()
                            }
                            Err(_) => self.status = "Invalid image".into(),
                        }
                    }
                }
            });
            if ui.button("Join room").clicked() {
                if self.remote.is_empty() && host.is_none() {
                    self.status = "Start sharing or enter a friend's invitation.".into();
                } else if fs::create_dir_all(home)
                    .and_then(|_| fs::write(home.join("profile.json"), serde_json::to_vec(p)?))
                    .is_err()
                {
                    self.status = "Cannot save profile".into();
                } else {
                    self.joined = true;
                    self.last = None;
                    self.content.clear();
                    self.status.clear();
                }
            }
            ui.label(&self.status);
            return;
        }
        let mut action = None;
        if ui.button("Leave / edit profile").clicked() {
            self.joined = false;
            self.rx = None;
            self.sent = None;
            self.content.clear();
            return;
        }
        if let Some(Ok(result)) = self.rx.as_ref().map(|r| r.try_recv()) {
            self.rx = None;
            match result {
                Ok(txt) => {
                    self.content = txt;
                    self.status.clear();
                    if self.sent.as_ref() == Some(&self.text) {
                        self.text.clear();
                    }
                }
                Err(e) => self.status = e,
            }
            self.sent = None;
        }
        ui.columns(2, |cols| {
            egui::ScrollArea::vertical()
                .id_salt("people")
                .max_height(280.)
                .show(&mut cols[0], |ui| {
                    for line in self.content.lines() {
                        if let ["P", who, on, star, pic, bio] =
                            line.split('|').collect::<Vec<_>>().as_slice()
                        {
                            ui.horizontal(|ui| {
                                icon(ui, pic);
                                ui.vertical(|ui| {
                                    ui.strong(format!(
                                        "{}  ·  {}",
                                        who,
                                        if *on == "1" { "Online" } else { "Offline" }
                                    ));
                                    ui.label(*bio);
                                });
                                if ui
                                    .add_enabled(
                                        self.rx.is_none(),
                                        egui::Button::new(if *star == "1" {
                                            "Unpin"
                                        } else {
                                            "Favorite"
                                        }),
                                    )
                                    .clicked()
                                {
                                    action = Some(("star", who.to_string()));
                                }
                            });
                        }
                    }
                });
            egui::ScrollArea::vertical()
                .id_salt("talk")
                .stick_to_bottom(true)
                .max_height(280.)
                .show(&mut cols[1], |ui| {
                    for line in self.content.lines() {
                        if let ["M", who, kind, msg] =
                            line.split('|').collect::<Vec<_>>().as_slice()
                        {
                            ui.colored_label(
                                crate::theme::BLUE,
                                format!(
                                    "{} {}",
                                    who,
                                    if *kind == "invite" {
                                        "· Play invite"
                                    } else {
                                        ""
                                    }
                                ),
                            );
                            ui.label(*msg);
                        }
                    }
                });
        });
        ui.horizontal_wrapped(|ui| {
            for face in [":)", ":D", "<3", ";)"] {
                if ui.button(face).clicked() && self.text.len() < 70 {
                    self.text.push_str(face);
                }
            }
            ui.add(
                egui::TextEdit::singleline(&mut self.text)
                    .char_limit(72)
                    .hint_text("Message or game + friend code"),
            );
            for (op, label) in [("say", "Send"), ("invite", "Invite")] {
                if ui
                    .add_enabled(
                        self.rx.is_none() && !self.text.trim().is_empty(),
                        egui::Button::new(label),
                    )
                    .clicked()
                {
                    action = Some((op, self.text.clone()));
                    self.sent = Some(self.text.clone());
                }
            }
        });
        ui.label(&self.status);
        ui.ctx().request_repaint_after(Duration::from_millis(200));
        if self.rx.is_none()
            && (action.is_some()
                || self
                    .last
                    .is_none_or(|t| t.elapsed() > Duration::from_secs(3)))
        {
            let (op, value) = action.unwrap_or(("poll", String::new()));
            let body = format!("{}|{}|{}|{}|{op}|{value}", p.id, p.nick, p.icon, p.bio);
            let addr = if self.remote.is_empty() {
                host.map(|ip| format!("{ip}:{}", key())).unwrap_or_default()
            } else {
                self.remote.clone()
            };
            let (tx, rx) = mpsc::channel();
            self.rx = Some(rx);
            self.last = Some(Instant::now());
            std::thread::spawn(move || {
                let _ = tx.send(request(&addr, body));
            });
        }
    }
}
fn request(addr: &str, body: String) -> Result<String, String> {
    let invalid = "Enter a valid LAN or Tailscale invitation.";
    let (ip, k) = addr.trim().split_once(':').ok_or(invalid)?;
    let ip = ip.parse::<std::net::Ipv4Addr>().map_err(|_| invalid)?;
    if !(ip.is_private()
        || ip.is_loopback()
        || ip.octets()[0] == 100 && (64..128).contains(&ip.octets()[1]))
        || k.len() != 32
        || Uuid::parse_str(k).is_err()
    {
        return Err(invalid.into());
    }
    let agent: ureq::Agent = ureq::Agent::config_builder()
        .max_redirects(0)
        .timeout_global(Some(Duration::from_secs(4)))
        .build()
        .into();
    let mut response = agent
        .post(format!("http://{ip}:8090/{k}/api/v1/friends"))
        .send(body.as_str())
        .map_err(|e| match e {
            ureq::Error::StatusCode(409) => "Nickname taken. Leave and choose another.",
            ureq::Error::StatusCode(400) => {
                "Use 2–16 letters, numbers, - or _ for the nickname. ASCII text only, without |."
            }
            _ => "Room unavailable. Check sharing and invitation.",
        })?;
    response
        .body_mut()
        .with_config()
        .limit(16384)
        .read_to_string()
        .map_err(|_| "Invalid response".into())
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn room_contract() {
        let mut r = Room::default();
        let a = Uuid::new_v4().simple();
        let b = Uuid::new_v4().simple();
        assert!(r
            .update(&format!("{a}|Mac|Star|Hello|invite|Mario Kart 123"))
            .is_ok());
        assert_eq!(r.update(&format!("{b}|MAC|Moon||poll|")), Err(409));
        let data = r.update(&format!("{b}|Wii|Moon||star|Mac")).unwrap();
        assert!(data.contains("P|Mac|1|1|Star|Hello"));
        assert!(data.contains("M|Mac|invite|Mario Kart 123"));
        assert!(!data.contains(&a.to_string()));
        assert!(r.update("bad").is_err());
    }
}

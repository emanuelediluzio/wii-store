//! Playing a game: fetch the Wii's saves, run Dolphin, send the saves home.
use crate::api::Server;
use crate::games::Game;
use crate::saves::{card_file, sync, Outcome};
use crate::settings::Settings;
use crate::{msg, Res};
use std::process::{Command, Stdio};
use std::sync::atomic::{AtomicBool, Ordering::Relaxed};
use std::sync::{Arc, Mutex};
use std::thread::sleep;
use std::time::{Duration, Instant};

/// The Wii only looks for orders every few minutes.
pub const WAKE_TIMEOUT: Duration = Duration::from_secs(20 * 60);

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Step {
    Wake,
    Fetch,
    Play,
    Save,
    SendHome,
}

#[derive(Clone, Debug, PartialEq)]
pub enum State {
    Running,
    Done,
    Skipped(String),
}

#[derive(Clone, Debug, PartialEq)]
pub enum End {
    Finished,
    Conflict,
    Cancelled,
    Failed(String),
}

/// Told when Dolphin starts (None) and when it closes (how long it ran).
pub type Hook = Arc<dyn Fn(&Game, Option<Duration>) + Send + Sync>;

#[derive(Default)]
pub struct Session {
    pub steps: Mutex<Vec<(Step, State)>>,
    pub end: Mutex<Option<End>>,
    /// Stop waiting for the Wii and use the saves already on the server.
    pub skip_wait: AtomicBool,
    pub cancel: AtomicBool,
    pub hook: Option<Hook>,
}

impl Session {
    fn start(&self, s: Step) {
        self.steps.lock().unwrap().push((s, State::Running));
    }
    fn set(&self, state: State) {
        if let Some(last) = self.steps.lock().unwrap().last_mut() {
            last.1 = state;
        }
    }

    pub fn run(&self, cfg: &Settings, game: &Game) {
        let end = match self.play(cfg, game) {
            Ok(end) => end,
            Err(e) => End::Failed(e),
        };
        *self.end.lock().unwrap() = Some(end);
    }

    /// Ok(false): did not answer in time, or the player did not want to wait.
    fn wait_for_wii(&self, srv: &Server) -> Res<bool> {
        let before = srv.status()?.wii_done();
        srv.wake(false)?;
        let start = Instant::now();
        while start.elapsed() < WAKE_TIMEOUT {
            for _ in 0..15 {
                if self.cancel.load(Relaxed) || self.skip_wait.load(Relaxed) {
                    return Ok(false);
                }
                sleep(Duration::from_millis(200));
            }
            // A dropped connection is not the end: try again.
            if srv.status().is_ok_and(|s| s.wii_done() > before) {
                return Ok(true);
            }
        }
        Ok(false)
    }

    fn play(&self, cfg: &Settings, game: &Game) -> Res<End> {
        let srv = Server::new(&cfg.server);
        let (user, title) = (&cfg.dolphin_user, game.save_title());
        if cfg.wake_first {
            self.start(Step::Wake);
            match self.wait_for_wii(&srv) {
                Ok(true) => self.set(State::Done),
                Ok(false) => self.set(State::Skipped(String::new())),
                Err(e) => self.set(State::Skipped(e)),
            }
        }
        if self.cancel.load(Relaxed) {
            return Ok(End::Cancelled);
        }

        self.start(Step::Fetch);
        if sync(&srv, &cfg.device, user, &title)? == Outcome::Conflict {
            return Ok(End::Conflict);
        }
        self.set(State::Done);

        self.start(Step::Play);
        let mut cmd = Command::new(cfg.dolphin_exe());
        cmd.arg("-u").arg(user).arg("-b");
        if game.gamecube {
            let card = card_file(user, &title)?;
            std::fs::create_dir_all(card.parent().unwrap()).map_err(msg)?;
            cmd.args(["-C", "Dolphin.Core.SlotA=1", "-C"]);
            cmd.arg(format!("Dolphin.Core.MemcardAPath={}", card.display()));
        }
        cmd.arg("-e").arg(&game.path).stdout(Stdio::null()).stderr(Stdio::null());
        let started = Instant::now();
        let mut child = cmd.spawn().map_err(|e| format!("Dolphin: {e}"))?;
        if let Some(hook) = &self.hook {
            hook(game, None);
        }
        let status = child.wait().map_err(msg)?;
        if let Some(hook) = &self.hook {
            hook(game, Some(started.elapsed()));
        }
        if !status.success() && started.elapsed() < Duration::from_secs(5) {
            return Err(format!("Dolphin closed at once ({status})"));
        }
        self.set(State::Done);

        self.start(Step::Save);
        let saved = sync(&srv, &cfg.device, user, &title)?;
        if saved == Outcome::Conflict {
            return Ok(End::Conflict);
        }
        self.set(State::Done);

        if saved == Outcome::Uploaded {
            self.start(Step::SendHome);
            match srv.wake(false) {
                Ok(()) => self.set(State::Done),
                Err(e) => self.set(State::Skipped(e)),
            }
        }
        Ok(End::Finished)
    }
}

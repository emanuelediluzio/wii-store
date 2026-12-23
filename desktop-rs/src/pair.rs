//! Pairing a Wii without copying config.ini: the Wii types this computer's address and a
//! six-digit code, and gets the server line back. Five wrong codes pick a new code.
use std::sync::Mutex;

static STATE: Mutex<Option<(String, u32)>> = Mutex::new(None);

fn fresh() -> String {
    format!("{:06}", uuid::Uuid::new_v4().as_u128() % 1_000_000)
}

/// The code shown in the app.
pub fn code() -> String {
    let mut s = STATE.lock().unwrap();
    s.get_or_insert_with(|| (fresh(), 0)).0.clone()
}

/// True when `guess` is the current code; wrong guesses count towards a new code.
pub fn check(guess: &str) -> bool {
    let mut s = STATE.lock().unwrap();
    let state = s.get_or_insert_with(|| (fresh(), 0));
    if guess == state.0 {
        state.1 = 0;
        return true;
    }
    state.1 += 1;
    if state.1 >= 5 {
        *state = (fresh(), 0);
    }
    false
}

#[cfg(test)]
mod tests {
    #[test]
    fn five_wrong_codes_rotate() {
        let first = super::code();
        assert!(super::check(&first));
        let wrong = if first == "000000" { "000001" } else { "000000" };
        for _ in 0..5 {
            assert!(!super::check(wrong));
        }
        assert_ne!(super::code(), first);
    }
}

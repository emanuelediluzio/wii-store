//! Everything the app does apart from drawing: disc headers, the save sync
//! protocol (same as sync/client.py) and a play session.
pub mod api;
pub mod games;
pub mod saves;
pub mod session;
pub mod settings;
pub mod ui;

pub type Res<T> = Result<T, String>;

/// Error -> message, for `map_err`.
pub fn msg<E: std::fmt::Display>(e: E) -> String {
    e.to_string()
}

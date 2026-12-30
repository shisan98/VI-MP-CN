//! Who may use the game client's test tools on this server: the native console (the key left of 1), its
//! `vimp-natives.run` file, the F8 console's test commands and the marks over other players.
//!
//! They call the game directly (make a car, move the player, show who is behind a wall), so a player gets them only
//! where the server says so. The client keeps them shut until it hears [`CONVAR`], and each player is told their own
//! value of it.

/// server.cfg: `on` for every player, `off` for nobody but [`ACE`]'s. Not set: also a game on the server's own PC.
/// To a client: `on`, `local` (only if the client itself connects to this PC) or `off`.
pub const CONVAR: &str = "vimp_dev_tools";
/// The access lists' object that allows a player whatever [`CONVAR`] says.
pub const ACE: &str = "vimp.dev_tools";

/// What a player is told. `said`: the convar as the owner wrote it; `may`: the access lists allow them [`ACE`];
/// `loopback`: they connect from the server's own PC. A tunnel (playit.gg, frp) makes every player look like that,
/// so `local` leaves the last word to the client, which knows the address it joined.
pub fn answer(said: Option<&str>, may: bool, loopback: bool) -> &'static str {
    if may {
        return "on";
    }
    match said.unwrap_or("").trim().to_ascii_lowercase().as_str() {
        "on" | "1" | "true" | "yes" => "on",
        "" if loopback => "local",
        _ => "off",
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn shut_for_players_unless_the_owner_opens_it() {
        assert_eq!(answer(None, false, false), "off");
        assert_eq!(answer(Some("off"), false, false), "off");
        assert_eq!(answer(Some(" ON "), false, false), "on");
        assert_eq!(answer(Some("yess"), false, true), "off"); // a typo opens nothing
    }

    #[test]
    fn the_owners_own_pc_and_the_access_lists() {
        assert_eq!(answer(None, false, true), "local");
        assert_eq!(answer(Some(""), false, true), "local");
        assert_eq!(answer(Some("off"), false, true), "off");
        assert_eq!(answer(None, true, false), "on");
        assert_eq!(answer(Some("off"), true, false), "on");
    }
}

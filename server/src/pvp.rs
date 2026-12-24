//! Player versus player damage: who may hurt whom, passive mode, teams and the chat commands that control them.
//!
//! The server owner picks one [`Rule`] for everybody. Under it, each player is active or passive. Going passive is
//! immediate but is refused for a while after hurting somebody, and leaving passive mode takes a delay, so neither can
//! be used to win a fight. The state of a player who disconnects while barred from going passive is kept until that
//! bar ends, so reconnecting does not lift it.
//!
//! Every method takes `now`, the milliseconds since the server started. Nothing here reads a clock.

use std::collections::{HashMap, VecDeque};

/// How long a player may not go passive after hurting somebody.
pub const PASSIVE_LOCK_MS: u64 = 120_000;
/// How long leaving passive mode takes.
pub const ACTIVATE_DELAY_MS: u64 = 30_000;
/// The highest team number. Teams start at 1; 0 means no team.
pub const MAX_TEAM: u8 = 8;

/// How many disconnected players are remembered at most.
const MAX_ABSENT: usize = 64;

const PVP_OFF: &str = "PvP is off on this server.";
const COMMANDS: &str = "Commands: /pvp on, /pvp status, /passive on, /passive off, /passive status, /team N.";

/// The PvP rule of the whole server.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Rule {
    /// Nobody can hurt anybody.
    Off = 0,
    /// New players start passive and have to ask for PvP.
    OptIn = 1,
    /// New players start active.
    #[default]
    On = 2,
    /// Like `On`, but members of the same team cannot hurt each other.
    Teams = 3,
}

impl Rule {
    /// Reads a rule as a server owner writes it.
    pub fn parse(text: &str) -> Option<Rule> {
        match text.trim().to_ascii_lowercase().as_str() {
            "off" | "0" | "false" => Some(Rule::Off),
            "opt-in" | "optin" => Some(Rule::OptIn),
            "on" | "1" | "true" => Some(Rule::On),
            "teams" => Some(Rule::Teams),
            _ => None,
        }
    }

    /// The canonical spelling, which [`Rule::parse`] reads back.
    pub fn name(self) -> &'static str {
        match self {
            Rule::Off => "off",
            Rule::OptIn => "opt-in",
            Rule::On => "on",
            Rule::Teams => "teams",
        }
    }

    /// The rule as it is sent on the wire.
    pub fn byte(self) -> u8 {
        self as u8
    }
}

/// Why a hit was not allowed.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Refusal {
    RuleOff,
    ShooterPassive,
    TargetPassive,
    SameTeam,
}

/// How many hits were refused, by reason.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct PvpStats {
    pub refused_rule_off: u64,
    /// The shooter or the target was passive.
    pub refused_passive: u64,
    pub refused_same_team: u64,
}

/// What to say in the chat after a command.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Reply {
    pub to_sender: String,
    /// Set only when the command changed something about the player.
    pub to_others: Option<String>,
}

impl Reply {
    fn private(text: impl Into<String>) -> Reply {
        Reply { to_sender: text.into(), to_others: None }
    }

    fn announced(to_sender: impl Into<String>, to_others: String) -> Reply {
        Reply { to_sender: to_sender.into(), to_others: Some(to_others) }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Mode {
    Active,
    Passive,
    /// Still passive, and active from the instant `at` on.
    Activating { at: u64 },
}

#[derive(Clone, Copy, Debug)]
struct Player {
    mode: Mode,
    /// The first instant at which the player may go passive again. 0 when they never hurt anybody.
    locked_until: u64,
    team: u8,
}

impl Player {
    fn new(rule: Rule) -> Player {
        let mode = if rule == Rule::OptIn { Mode::Passive } else { Mode::Active };
        Player { mode, locked_until: 0, team: 0 }
    }

    /// The mode at `now`, with a delay that ran out already counted as active.
    fn mode_at(&self, now: u64) -> Mode {
        match self.mode {
            Mode::Activating { at } if now >= at => Mode::Active,
            mode => mode,
        }
    }

    fn is_active(&self, now: u64) -> bool {
        self.mode_at(now) == Mode::Active
    }

    /// The milliseconds left of the bar on going passive, if it is still running.
    fn lock_left(&self, now: u64) -> Option<u64> {
        self.locked_until.checked_sub(now).filter(|&left| left > 0)
    }
}

/// The PvP state of a server.
#[derive(Debug, Default)]
pub struct Pvp {
    pub rule: Rule,
    pub stats: PvpStats,
    /// Connected players, and the absent ones that are still remembered.
    players: HashMap<String, Player>,
    /// The keys in `players` that are disconnected, the one who left longest ago first.
    absent: VecDeque<String>,
}

impl Pvp {
    pub fn new(rule: Rule) -> Pvp {
        Pvp { rule, ..Pvp::default() }
    }

    /// A player connected. They get their old state back if it is still remembered.
    pub fn join(&mut self, key: &str, now: u64) {
        let players = &mut self.players;
        // Expired state goes first, so that a player who comes back after their lock starts anew.
        self.absent.retain(|gone| {
            let locked = players.get(gone).is_some_and(|player| player.lock_left(now).is_some());
            if !locked {
                players.remove(gone);
            }
            locked && gone != key
        });
        let rule = self.rule;
        players.entry(key.to_owned()).or_insert_with(|| Player::new(rule));
    }

    /// A player disconnected.
    pub fn leave(&mut self, key: &str, now: u64) {
        if self.player(key).lock_left(now).is_none() {
            self.players.remove(key);
            self.absent.retain(|gone| gone != key);
            return;
        }
        if self.absent.iter().any(|gone| gone == key) {
            return;
        }
        self.absent.push_back(key.to_owned());
        while self.absent.len() > MAX_ABSENT {
            if let Some(oldest) = self.absent.pop_front() {
                self.players.remove(&oldest);
            }
        }
    }

    /// Decides on a hit, and counts it in [`Pvp::stats`] if it is refused.
    pub fn may_damage(&mut self, shooter: &str, target: &str, now: u64) -> Result<(), Refusal> {
        let verdict = self.judge(shooter, target, now);
        if let Err(refusal) = verdict {
            let counter = match refusal {
                Refusal::RuleOff => &mut self.stats.refused_rule_off,
                Refusal::ShooterPassive | Refusal::TargetPassive => &mut self.stats.refused_passive,
                Refusal::SameTeam => &mut self.stats.refused_same_team,
            };
            *counter += 1;
        }
        verdict
    }

    /// The answer [`Pvp::may_damage`] would give, without counting anything.
    pub fn could_damage(&mut self, shooter: &str, target: &str, now: u64) -> bool {
        self.judge(shooter, target, now).is_ok()
    }

    /// A hit of `shooter` was delivered: they may not go passive for a while.
    pub fn hurt_someone(&mut self, shooter: &str, now: u64) {
        let mut player = self.player(shooter);
        player.locked_until = now.saturating_add(PASSIVE_LOCK_MS);
        self.store(shooter, player);
    }

    /// Runs a chat line of the player `key`, shown to the others as `name`. `None` when it is not a command of ours.
    pub fn command(&mut self, key: &str, name: &str, text: &str, now: u64) -> Option<Reply> {
        let text = text.to_lowercase();
        let mut words = text.split_whitespace();
        let command = words.next()?;
        let argument = words.next();
        let reply = match (command, argument) {
            ("/pvp" | "/passive", Some("status")) => self.status(key, now),
            ("/passive", None | Some("on")) => self.go_passive(key, name, now),
            ("/pvp", None | Some("on")) | ("/passive", Some("off")) => self.go_active(key, name, now),
            ("/pvp" | "/passive", Some(_)) => Reply::private(COMMANDS),
            ("/team", number) => self.choose_team(key, name, number),
            _ => return None,
        };
        Some(reply)
    }

    /// The state of a player, or that of a new one if the key is unknown. Asking does not make the key known.
    fn player(&self, key: &str) -> Player {
        self.players.get(key).copied().unwrap_or_else(|| Player::new(self.rule))
    }

    fn store(&mut self, key: &str, player: Player) {
        self.players.insert(key.to_owned(), player);
    }

    fn judge(&self, shooter: &str, target: &str, now: u64) -> Result<(), Refusal> {
        if self.rule == Rule::Off {
            return Err(Refusal::RuleOff);
        }
        let (shooter, target) = (self.player(shooter), self.player(target));
        if !shooter.is_active(now) {
            Err(Refusal::ShooterPassive)
        } else if !target.is_active(now) {
            Err(Refusal::TargetPassive)
        } else if self.rule == Rule::Teams && shooter.team != 0 && shooter.team == target.team {
            Err(Refusal::SameTeam)
        } else {
            Ok(())
        }
    }

    fn status(&self, key: &str, now: u64) -> Reply {
        let mut text = format!("PvP rule: {}.", self.rule.name());
        if self.rule == Rule::Off {
            text.push_str(" Nobody can be hurt.");
            return Reply::private(text);
        }
        let player = self.player(key);
        text.push_str(&match player.mode_at(now) {
            Mode::Active => " PvP is on for you.".to_owned(),
            Mode::Passive => " You are passive.".to_owned(),
            Mode::Activating { at } => format!(" You are passive, PvP turns on in {} s.", seconds(at - now)),
        });
        if let Some(left) = player.lock_left(now) {
            text.push_str(&format!(" You hurt someone: you may go passive in {} s.", seconds(left)));
        }
        if self.rule == Rule::Teams {
            text.push_str(&match player.team {
                0 => " You are in no team.".to_owned(),
                team => format!(" You are in team {team}."),
            });
        }
        Reply::private(text)
    }

    fn go_passive(&mut self, key: &str, name: &str, now: u64) -> Reply {
        if self.rule == Rule::Off {
            return Reply::private(PVP_OFF);
        }
        let mut player = self.player(key);
        let reply = match (player.mode_at(now), player.lock_left(now)) {
            (Mode::Passive, _) => return Reply::private("You are already passive."),
            (Mode::Active, Some(left)) => {
                let left = seconds(left);
                return Reply::private(format!("You hurt someone recently: you may go passive in {left} s."));
            }
            (Mode::Active, None) => Reply::announced(
                "You are passive now: you cannot hurt players and they cannot hurt you.",
                format!("{name} is passive now."),
            ),
            (Mode::Activating { .. }, _) => {
                Reply::announced("Cancelled: you stay passive.", format!("{name} stays passive."))
            }
        };
        player.mode = Mode::Passive;
        self.store(key, player);
        reply
    }

    fn go_active(&mut self, key: &str, name: &str, now: u64) -> Reply {
        if self.rule == Rule::Off {
            return Reply::private(PVP_OFF);
        }
        let mut player = self.player(key);
        match player.mode_at(now) {
            Mode::Active => Reply::private("PvP is already on for you."),
            Mode::Activating { at } => {
                Reply::private(format!("PvP already turns on for you in {} s.", seconds(at - now)))
            }
            Mode::Passive => {
                player.mode = Mode::Activating { at: now.saturating_add(ACTIVATE_DELAY_MS) };
                self.store(key, player);
                let delay = seconds(ACTIVATE_DELAY_MS);
                Reply::announced(
                    format!("PvP turns on for you in {delay} s. Type /passive to cancel."),
                    format!("{name} leaves passive mode in {delay} s."),
                )
            }
        }
    }

    fn choose_team(&mut self, key: &str, name: &str, number: Option<&str>) -> Reply {
        if self.rule != Rule::Teams {
            return Reply::private("Teams are not in use on this server.");
        }
        let Some(team) = number.and_then(|n| n.parse::<u8>().ok()).filter(|&n| n <= MAX_TEAM) else {
            return Reply::private(format!("Use /team N, with N from 1 to {MAX_TEAM}, or /team 0 to leave your team."));
        };
        let mut player = self.player(key);
        let before = std::mem::replace(&mut player.team, team);
        if before == team {
            return Reply::private(match team {
                0 => "You are in no team.".to_owned(),
                _ => format!("You are already in team {team}."),
            });
        }
        self.store(key, player);
        if team == 0 {
            Reply::announced(format!("You left team {before}."), format!("{name} left team {before}."))
        } else {
            Reply::announced(format!("You joined team {team}."), format!("{name} joined team {team}."))
        }
    }
}

/// Whole seconds, rounded up, so that a countdown never says 0 while it is running.
fn seconds(ms: u64) -> u64 {
    ms.div_ceil(1000)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn run(pvp: &mut Pvp, key: &str, text: &str, now: u64) -> Reply {
        pvp.command(key, "Ann", text, now).expect("a command")
    }

    /// Runs a command that must not change anything, and gives its answer.
    fn private(pvp: &mut Pvp, key: &str, text: &str, now: u64) -> String {
        let reply = run(pvp, key, text, now);
        assert_eq!(reply.to_others, None, "{text}");
        reply.to_sender
    }

    /// Runs a command that must change the player, and gives its answer.
    fn public(pvp: &mut Pvp, key: &str, text: &str, now: u64) -> String {
        let reply = run(pvp, key, text, now);
        assert!(reply.to_others.expect("an announcement").contains("Ann"), "{text}");
        reply.to_sender
    }

    #[test]
    fn rules_are_parsed_named_and_numbered() {
        let table: [(Rule, &str, u8, &[&str]); 4] = [
            (Rule::Off, "off", 0, &["off", "0", "false", " OFF\t"]),
            (Rule::OptIn, "opt-in", 1, &["opt-in", "optin", "Opt-In"]),
            (Rule::On, "on", 2, &["on", "1", "true", "True "]),
            (Rule::Teams, "teams", 3, &["teams", " TEAMS "]),
        ];
        for (rule, name, byte, spellings) in table {
            assert_eq!((rule.name(), rule.byte()), (name, byte));
            for spelling in spellings {
                assert_eq!(Rule::parse(spelling), Some(rule), "{spelling:?}");
            }
        }
        for wrong in ["", " ", "2", "team", "opt in", "yes"] {
            assert_eq!(Rule::parse(wrong), None, "{wrong:?}");
        }
        assert_eq!(Rule::default(), Rule::On);
        assert_eq!(Pvp::default().rule, Rule::On);
    }

    #[test]
    fn new_players_follow_the_rule_of_the_moment() {
        let mut pvp = Pvp::new(Rule::On);
        pvp.join("a", 0);
        pvp.rule = Rule::OptIn;
        pvp.join("b", 0);
        assert_eq!(pvp.may_damage("b", "a", 0), Err(Refusal::ShooterPassive));
        assert_eq!(pvp.may_damage("a", "b", 0), Err(Refusal::TargetPassive));
        pvp.rule = Rule::On;
        assert_eq!(pvp.may_damage("a", "b", 0), Err(Refusal::TargetPassive));
        // Joining twice changes nothing.
        pvp.join("b", 1);
        assert_eq!(pvp.may_damage("a", "b", 1), Err(Refusal::TargetPassive));
    }

    #[test]
    fn unknown_keys_are_new_players_everywhere() {
        let mut pvp = Pvp::new(Rule::On);
        assert_eq!(pvp.may_damage("x", "y", 0), Ok(()));
        assert!(pvp.could_damage("x", "y", 0));
        pvp.leave("x", 0);
        pvp.hurt_someone("h", 0);
        assert!(private(&mut pvp, "h", "/passive", 0).contains("120 s"));
        public(&mut pvp, "c", "/passive", 0);
        assert!(!pvp.could_damage("x", "c", 0));
        pvp.rule = Rule::OptIn;
        assert_eq!(pvp.may_damage("x", "y", 0), Err(Refusal::ShooterPassive));
        assert!(private(&mut pvp, "z", "/pvp status", 0).contains("passive"));
    }

    #[test]
    fn refusals_have_an_order_and_are_counted() {
        let mut pvp = Pvp::new(Rule::Teams);
        for key in ["a", "b"] {
            pvp.join(key, 0);
            run(&mut pvp, key, "/team 3", 0);
        }
        assert_eq!(pvp.may_damage("a", "b", 0), Err(Refusal::SameTeam));
        run(&mut pvp, "b", "/passive", 0);
        assert_eq!(pvp.may_damage("a", "b", 0), Err(Refusal::TargetPassive));
        run(&mut pvp, "a", "/passive", 0);
        assert_eq!(pvp.may_damage("a", "b", 0), Err(Refusal::ShooterPassive));
        pvp.rule = Rule::Off;
        assert_eq!(pvp.may_damage("a", "b", 0), Err(Refusal::RuleOff));
        let counted = PvpStats { refused_rule_off: 1, refused_passive: 2, refused_same_team: 1 };
        assert_eq!(pvp.stats, counted);
        assert!(!pvp.could_damage("a", "b", 0));
        pvp.rule = Rule::On;
        assert_eq!(pvp.may_damage("c", "d", 0), Ok(()));
        assert_eq!(pvp.stats, counted);
    }

    #[test]
    fn only_a_shared_team_protects_and_only_on_a_teams_server() {
        let mut pvp = Pvp::new(Rule::Teams);
        assert!(pvp.could_damage("a", "b", 0), "no team is not a team");
        run(&mut pvp, "a", "/team 1", 0);
        assert!(pvp.could_damage("a", "b", 0));
        run(&mut pvp, "b", "/team 2", 0);
        assert!(pvp.could_damage("a", "b", 0));
        run(&mut pvp, "b", "/team 1", 0);
        assert!(!pvp.could_damage("a", "b", 0));
        pvp.rule = Rule::On;
        assert!(pvp.could_damage("a", "b", 0));
    }

    #[test]
    fn leaving_passive_takes_the_whole_delay() {
        let mut pvp = Pvp::new(Rule::OptIn);
        pvp.join("a", 0);
        assert!(public(&mut pvp, "a", "/pvp", 1_000).contains("30 s"));
        assert!(private(&mut pvp, "a", "/pvp", 1_001).contains("30 s"));
        assert!(private(&mut pvp, "a", "/passive off", 30_999).contains("1 s"));
        assert_eq!(pvp.may_damage("a", "a", 30_999), Err(Refusal::ShooterPassive));
        assert_eq!(pvp.may_damage("a", "a", 31_000), Ok(()));
        assert!(private(&mut pvp, "a", "/pvp on", 31_000).contains("already on"));
    }

    #[test]
    fn hurting_someone_bars_from_going_passive() {
        let mut pvp = Pvp::new(Rule::On);
        pvp.hurt_someone("a", 0);
        pvp.hurt_someone("a", 5_000);
        assert!(private(&mut pvp, "a", "/passive", 5_001).contains("120 s"));
        assert!(private(&mut pvp, "a", "/passive on", 124_999).contains(" 1 s"));
        assert!(pvp.could_damage("a", "b", 124_999));
        public(&mut pvp, "a", "/passive", 125_000);
        assert!(!pvp.could_damage("a", "b", 125_000));
        assert!(private(&mut pvp, "a", "/passive", 125_000).contains("already"));
    }

    #[test]
    fn a_wait_can_be_cancelled_even_with_a_lock() {
        let mut pvp = Pvp::new(Rule::OptIn);
        run(&mut pvp, "a", "/pvp", 0);
        pvp.hurt_someone("a", 10);
        public(&mut pvp, "a", "/passive", 20);
        assert!(private(&mut pvp, "a", "/passive", 21).contains("already"));
        assert_eq!(pvp.may_damage("a", "b", 40_000), Err(Refusal::ShooterPassive));
        // A wait that ran out can no longer be cancelled.
        run(&mut pvp, "a", "/pvp", 50_000);
        assert!(private(&mut pvp, "a", "/passive", 80_000).contains("41 s"));
    }

    #[test]
    fn reconnecting_keeps_everything_while_locked() {
        let mut pvp = Pvp::new(Rule::Teams);
        pvp.join("a", 0);
        run(&mut pvp, "a", "/team 4", 0);
        pvp.hurt_someone("a", 0);
        pvp.leave("a", 1_000);
        pvp.join("a", 119_999);
        assert!(pvp.absent.is_empty());
        let status = private(&mut pvp, "a", "/pvp status", 119_999);
        assert!(status.contains("team 4") && status.contains(" 1 s"), "{status}");
        // Back online, somebody else joining after the lock does not touch them.
        pvp.join("b", 200_000);
        assert!(private(&mut pvp, "a", "/pvp status", 200_000).contains("team 4"));
    }

    #[test]
    fn players_without_a_lock_come_back_as_new() {
        let mut pvp = Pvp::new(Rule::Teams);
        run(&mut pvp, "a", "/team 4", 0);
        pvp.leave("a", 0);
        assert!(pvp.players.is_empty());
        // The lock ends exactly when they leave.
        run(&mut pvp, "b", "/team 4", 0);
        pvp.hurt_someone("b", 0);
        pvp.leave("b", PASSIVE_LOCK_MS);
        assert!(pvp.players.is_empty());
        // The lock ends exactly when they come back.
        run(&mut pvp, "c", "/team 4", 0);
        pvp.hurt_someone("c", 0);
        pvp.leave("c", 1);
        pvp.join("c", PASSIVE_LOCK_MS);
        assert!(private(&mut pvp, "c", "/pvp status", PASSIVE_LOCK_MS).contains("no team"));
        assert!(pvp.absent.is_empty());
    }

    #[test]
    fn expired_absent_players_are_dropped_when_anyone_joins() {
        let mut pvp = Pvp::new(Rule::On);
        pvp.hurt_someone("a", 0);
        pvp.hurt_someone("b", 1);
        pvp.leave("a", 2);
        pvp.leave("b", 2);
        pvp.join("c", PASSIVE_LOCK_MS);
        assert!(!pvp.players.contains_key("a"));
        assert!(pvp.players.contains_key("b"));
        assert_eq!(pvp.absent, ["b"]);
    }

    #[test]
    fn at_most_64_absent_players_are_remembered() {
        let mut pvp = Pvp::new(Rule::On);
        pvp.join("online", 0);
        pvp.hurt_someone("online", 0);
        let key = |i: usize| format!("p{i}");
        for i in 0..MAX_ABSENT {
            pvp.hurt_someone(&key(i), 0);
            pvp.leave(&key(i), 1);
        }
        pvp.leave(&key(0), 2); // Leaving again neither duplicates them nor moves them back in the queue.
        assert_eq!((pvp.absent.len(), pvp.players.len()), (64, 65));
        // One who returned is no longer the oldest: the next one is dropped after they leave again.
        pvp.join(&key(0), 3);
        pvp.leave(&key(0), 4);
        assert!(pvp.players.contains_key(&key(1)));
        pvp.hurt_someone("late", 5);
        pvp.leave("late", 5);
        assert_eq!((pvp.absent.len(), pvp.players.len()), (64, 65));
        assert!(!pvp.players.contains_key(&key(1)));
        for kept in ["p0", "p2", "late", "online"] {
            assert!(pvp.players.contains_key(kept), "{kept}");
        }
    }

    #[test]
    fn leaving_again_after_the_lock_forgets_an_absent_player() {
        let mut pvp = Pvp::new(Rule::On);
        pvp.hurt_someone("a", 0);
        pvp.leave("a", 1);
        pvp.leave("a", PASSIVE_LOCK_MS);
        assert!(pvp.players.is_empty() && pvp.absent.is_empty());
    }

    #[test]
    fn other_chat_is_not_a_command() {
        let mut pvp = Pvp::new(Rule::On);
        for text in ["", "   ", "hello", "pvp", "/pvpx", "/teams 1", "say /pvp"] {
            assert_eq!(pvp.command("a", "Ann", text, 0), None, "{text:?}");
        }
    }

    #[test]
    fn case_blanks_and_extra_words_do_not_matter() {
        let mut pvp = Pvp::new(Rule::Teams);
        public(&mut pvp, "a", "  /PASSIVE  On please", 0);
        assert!(private(&mut pvp, "a", "/PvP Status now", 0).contains("passive"));
        public(&mut pvp, "a", "/Team 2 3", 0);
        assert!(private(&mut pvp, "a", "/passive status", 0).contains("team 2"));
    }

    #[test]
    fn the_name_is_announced_as_written() {
        let mut pvp = Pvp::new(Rule::On);
        let reply = pvp.command("k", "Big Bob", "/passive", 0).unwrap();
        assert!(reply.to_others.unwrap().starts_with("Big Bob "));
    }

    #[test]
    fn wrong_arguments_list_the_commands() {
        for rule in [Rule::Off, Rule::On] {
            let mut pvp = Pvp::new(rule);
            for text in ["/pvp off", "/pvp what", "/passive 1"] {
                assert_eq!(private(&mut pvp, "a", text, 0), COMMANDS);
            }
        }
    }

    #[test]
    fn with_the_rule_off_every_switch_says_so() {
        let mut pvp = Pvp::new(Rule::Teams);
        run(&mut pvp, "a", "/team 1", 0);
        pvp.hurt_someone("a", 0);
        pvp.rule = Rule::Off;
        for text in ["/pvp", "/pvp on", "/passive", "/passive on", "/passive off"] {
            assert_eq!(private(&mut pvp, "a", text, 0), PVP_OFF);
        }
        assert_eq!(private(&mut pvp, "a", "/pvp status", 0), "PvP rule: off. Nobody can be hurt.");
    }

    #[test]
    fn status_tells_only_what_applies() {
        let mut pvp = Pvp::new(Rule::OptIn);
        assert_eq!(private(&mut pvp, "a", "/pvp status", 0), "PvP rule: opt-in. You are passive.");
        run(&mut pvp, "a", "/pvp", 0);
        let waiting = private(&mut pvp, "a", "/passive status", 28_001);
        assert_eq!(waiting, "PvP rule: opt-in. You are passive, PvP turns on in 2 s.");
        assert_eq!(private(&mut pvp, "a", "/pvp status", 30_000), "PvP rule: opt-in. PvP is on for you.");
        pvp.hurt_someone("a", 30_000);
        assert!(private(&mut pvp, "a", "/pvp status", 30_000).ends_with("you may go passive in 120 s."));
        pvp.rule = Rule::Teams;
        let teams = private(&mut pvp, "a", "/pvp status", 150_000);
        assert_eq!(teams, "PvP rule: teams. PvP is on for you. You are in no team.");
    }

    #[test]
    fn teams_are_joined_and_left() {
        let mut pvp = Pvp::new(Rule::On);
        for text in ["/team", "/team 1", "/team x"] {
            assert!(private(&mut pvp, "a", text, 0).contains("not in use"));
        }
        pvp.rule = Rule::Teams;
        for text in ["/team", "/team x", "/team 9", "/team -1", "/team 256", "/team 1.5"] {
            assert!(private(&mut pvp, "a", text, 0).contains("1 to 8"), "{text}");
        }
        assert!(private(&mut pvp, "a", "/team 0", 0).contains("no team"));
        assert!(public(&mut pvp, "a", "/team 8", 0).contains("joined team 8"));
        assert!(private(&mut pvp, "a", "/team 8", 0).contains("already"));
        assert!(public(&mut pvp, "a", "/team 1", 0).contains("joined team 1"));
        assert!(public(&mut pvp, "a", "/team 0", 0).contains("left team 1"));
    }
}

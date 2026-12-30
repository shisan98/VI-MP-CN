//! playerConnecting with deferrals (FiveM): a player who sends HELLO is asked about before it joins.
//! Until the scripts answer it is "connecting": it has a temporary id, no ped and no slot, and its
//! client shows the text the scripts give it (CONNECTING), or a form (presentCard: CARD). Without scripts nobody is asked.
//!
//! The rules are FiveM's (ClientDeferral), written from its behaviour.

use std::collections::BTreeMap;
use std::net::SocketAddr;
use std::sync::Arc;

use vimp_proto::card::{self, AnswerIn, CardMsg};
use vimp_proto::Msg;

use crate::{Core, Kicked, LastSeen, ScriptIn, KICKED_MEMORY_MS, TIMEOUT_MS};

/// Ids from here on are those of players still connecting (FiveM's temporary source): no player or
/// entity ever has one.
pub const TEMP_IDS: u16 = 65_000;
/// Players connecting at once, and of them from one address: a HELLO past it waits for its turn.
pub const MAX_PENDING: usize = 32;
pub const MAX_PENDING_PER_IP: usize = 4;
/// The most time scripts have to decide (convar `vimp_deferral_timeout`, in seconds).
pub const DEFERRAL_TIMEOUT_MS: u64 = 120_000;
/// The least time a player has to fill in a card (presentCard), when `vimp_deferral_timeout` is shorter.
pub const CARD_TIMEOUT_MS: u64 = 300_000;
/// Answers to one card closer than this are not taken (the client says them again).
pub const ANSWER_EVERY_MS: u64 = 500;
/// FiveM's reason when a resource cancels the event and gives none.
pub const DEFAULT_REASON: &str = "Resource prevented connection.";

/// What the scripts say of a player who is connecting.
#[derive(Debug, Clone, PartialEq)]
pub enum Connect {
    /// Not decided yet: the text for its screen, and the card over it for a client that draws them.
    Wait(String, Option<Arc<Card>>),
    Allow,
    /// Not let in, with this reason.
    Deny(String),
}

/// An Adaptive Card a resource shows (presentCard).
#[derive(Debug, PartialEq)]
pub struct Card {
    /// A random number: only who was offered the card can ask for it or answer it.
    pub id: u32,
    pub json: String,
}

impl Card {
    /// None: too large, or no random number to be had.
    pub fn new(json: &str) -> Option<Card> {
        if json.is_empty() || json.len() > card::MAX_CARD {
            return None;
        }
        let r = crate::os_random()?;
        Some(Card { id: u32::from_le_bytes([r[0], r[1], r[2], r[3]]).max(1), json: json.to_string() })
    }
}

#[derive(Debug)]
struct Deferral {
    message: String,
    /// Its card, and its place among the cards of this connection.
    card: Option<(u64, Arc<Card>)>,
    done: bool,
}

/// One connection's deferrals, one per resource that deferred it.
#[derive(Debug, Default)]
pub struct Deferrals {
    by: BTreeMap<String, Deferral>,
    cards: u64,
    /// setKickReason: the reason if the event is canceled.
    kick_reason: Option<String>,
    rejected: Option<String>,
}

impl Deferrals {
    fn of(&mut self, resource: &str) -> &mut Deferral {
        self.by.entry(resource.to_string()).or_insert_with(|| Deferral { message: "Deferring connection...".into(), card: None, done: false })
    }

    pub fn defer(&mut self, resource: &str) {
        self.of(resource).done = false;
    }

    pub fn update(&mut self, resource: &str, message: &str) {
        let d = self.of(resource);
        d.message = message.to_string();
        d.card = None;
    }

    /// `text`: what a client that draws no cards shows (empty: what it showed before).
    pub fn present(&mut self, resource: &str, text: &str, card: Option<Card>) {
        self.cards += 1;
        let at = self.cards;
        let d = self.of(resource);
        if !text.is_empty() {
            d.message = text.to_string();
        }
        d.card = card.map(|c| (at, Arc::new(c)));
    }

    /// The resource whose card this is, while it waits for an answer.
    pub fn owner_of(&self, card: u32) -> Option<&str> {
        self.by.iter().find(|(_, d)| !d.done && d.card.as_ref().is_some_and(|(_, c)| c.id == card)).map(|(r, _)| r.as_str())
    }

    pub fn done(&mut self, resource: &str) {
        self.of(resource).done = true;
    }

    pub fn reject(&mut self, resource: &str, reason: &str) {
        self.of(resource).done = true;
        self.rejected.get_or_insert_with(|| reason.to_string());
    }

    pub fn set_kick_reason(&mut self, reason: &str) {
        self.kick_reason = Some(reason.to_string());
    }

    /// True if `resource` deferred and has not said `done`.
    pub fn waits_for(&self, resource: &str) -> bool {
        self.by.get(resource).is_some_and(|d| !d.done)
    }

    /// Where things stand: a refusal wins; with every deferral done (or none) the player joins; else
    /// the screen shows a line per resource still at work.
    pub fn state(&self) -> Connect {
        if let Some(r) = &self.rejected {
            return Connect::Deny(r.clone());
        }
        let lines: Vec<String> = self.by.iter().filter(|(_, d)| !d.done).map(|(r, d)| format!("{r}: {}", d.message)).collect();
        if lines.is_empty() {
            Connect::Allow
        } else {
            // One card at a time: the newest.
            let card = self.by.values().filter(|d| !d.done).filter_map(|d| d.card.as_ref()).max_by_key(|(at, _)| *at);
            Connect::Wait(lines.join("\n"), card.map(|(_, c)| c.clone()))
        }
    }

    /// The same, right after the playerConnecting handlers ran, which may have canceled the event.
    pub fn after_event(&self, canceled: bool) -> Connect {
        match canceled {
            true => Connect::Deny(self.rejected.clone().or_else(|| self.kick_reason.clone()).unwrap_or_else(|| DEFAULT_REASON.into())),
            false => self.state(),
        }
    }
}

/// A player who said HELLO and has not been let in yet.
#[derive(Debug)]
pub(crate) struct Pending {
    pub(crate) addr: SocketAddr,
    pub(crate) name: String,
    pub(crate) license: Option<String>,
    pub(crate) session: Option<u64>,
    /// The session numbers this address had before (see Player::replaced).
    pub(crate) replaced: Vec<u64>,
    /// Refused if nobody has decided by then.
    until: u64,
    seen: LastSeen,
    /// What its screen shows.
    message: String,
    card: Option<Arc<Card>>,
    /// How many times `card` changed.
    card_change: u16,
    /// It said HELLO_CARD.
    draws_cards: bool,
    answer: AnswerIn,
    /// When its last answer to the card was taken.
    answered: Option<u64>,
}

impl Core {
    /// From here on a new player is asked about (ScriptIn::Connecting) and joins only when
    /// `connecting` says Allow. Off: it joins with its HELLO.
    pub fn ask_before_joining(&mut self, ask: bool) {
        self.ask = ask;
    }

    pub fn connecting_count(&self) -> usize {
        self.pending.len()
    }

    pub(crate) fn pending_at(&self, addr: SocketAddr) -> Option<u16> {
        self.pending.iter().find(|(_, p)| p.addr == addr).map(|(&id, _)| id)
    }

    /// A HELLO from an address that is still connecting. True: it is dealt with. False: it is
    /// another start of the client, which takes the place of the one before; `replaced` gets what
    /// that one knew of earlier starts.
    pub(crate) fn hello_while_connecting(&mut self, id: u16, session: Option<u64>, replaced: &mut Vec<u64>, now: u64) -> bool {
        let Some(p) = self.pending.get_mut(&id) else { return false };
        if session == p.session {
            p.seen.touch(now);
            self.show_connecting(id);
            return true;
        }
        if session.is_some_and(|n| p.replaced.contains(&n)) {
            return true;
        }
        *replaced = std::mem::take(&mut p.replaced);
        replaced.extend(p.session);
        if replaced.len() > crate::REPLACED_KEPT {
            replaced.drain(..replaced.len() - crate::REPLACED_KEPT);
        }
        self.cancel_connecting(id, "started over");
        false
    }

    /// Keeps a new player waiting for the scripts. Past the limits its HELLO is not answered (it
    /// sends another in a second).
    pub(crate) fn hold(&mut self, from: SocketAddr, name: String, license: Option<String>, session: Option<u64>, replaced: Vec<u64>, now: u64) {
        let from_here = self.pending.values().filter(|p| p.addr.ip() == from.ip()).count();
        if self.pending.len() >= MAX_PENDING || from_here >= MAX_PENDING_PER_IP {
            return;
        }
        while self.pending.contains_key(&self.next_temp) || self.next_temp < TEMP_IDS {
            self.next_temp = self.next_temp.wrapping_add(1).max(TEMP_IDS);
        }
        let id = self.next_temp;
        self.next_temp = self.next_temp.wrapping_add(1).max(TEMP_IDS);
        self.log.push(format!("connecting: {name} ({id}) from {from}"));
        let discord_pass = self.hello_pass.take();
        let seen = LastSeen::new(now);
        // From the date, so that a client that waits through a restart of the server takes what the new one says as newer.
        let change = self.unix_time() as u16;
        self.script_in.push(ScriptIn::Connecting {
            id, name: name.clone(), endpoint: from.to_string(), license: license.clone(), discord_pass, last_seen: seen.clone(),
        });
        self.pending.insert(id, Pending {
            addr: from, name, license, session, replaced, until: now + self.deferral_timeout_ms, seen, message: String::new(),
            card: None, card_change: change, draws_cards: false, answer: AnswerIn::default(), answered: None,
        });
    }

    fn show_connecting(&mut self, id: u16) {
        let Some(p) = self.pending.get(&id) else { return };
        if !p.message.is_empty() {
            self.out.push((p.addr, Msg::connecting(p.session.unwrap_or(0), &p.message)));
        }
        self.offer_card(id);
    }

    /// Which card is on its screen, or that none is (a repeated one is for a lost one).
    fn offer_card(&mut self, id: u16) {
        let Some(p) = self.pending.get(&id) else { return };
        if p.draws_cards {
            let (card, size) = p.card.as_ref().map_or((0, 0), |c| (c.id, c.json.len() as u32));
            self.out.push((p.addr, CardMsg::Offer { card, size, change: p.card_change }.encode(p.session.unwrap_or(0))));
        }
    }

    /// A CARD from a connecting player.
    pub(crate) fn on_card(&mut self, id: u16, session: u64, m: CardMsg, now: u64) {
        let Some(p) = self.pending.get_mut(&id).filter(|p| p.session == Some(session)) else { return };
        match m {
            CardMsg::Hello => {
                p.draws_cards = true;
                self.offer_card(id);
            }
            CardMsg::Get { card, from, count } => {
                if let Some(c) = p.card.as_ref().filter(|c| c.id == card) {
                    for piece in card::pieces(card, &c.json, from, count) {
                        self.out.push((p.addr, piece.encode(session)));
                    }
                }
            }
            CardMsg::Answer { card, n, piece, pieces, data } => {
                if p.card.as_ref().is_none_or(|c| c.id != card) {
                    return;
                }
                if !p.answer.knows(n) && p.answered.is_some_and(|t| now.saturating_sub(t) < ANSWER_EVERY_MS) {
                    return;
                }
                let (have, whole) = p.answer.push(n, piece, pieces, data);
                if let Some(have) = have {
                    self.out.push((p.addr, CardMsg::Got { card, n, have }.encode(session)));
                }
                let Some(answer) = whole else { return };
                // The scripts have their time again to look at it; a second answer to the same card gives no more.
                if p.answered.is_none() {
                    p.until = now + self.deferral_timeout_ms;
                }
                p.answered = Some(now);
                if let Ok(json) = String::from_utf8(answer) {
                    self.script_in.push(ScriptIn::CardAnswer { id, card, json });
                }
            }
            CardMsg::Offer { .. } | CardMsg::Piece { .. } | CardMsg::Got { .. } => {}
        }
    }

    /// What the scripts decided about connecting player `id`.
    pub fn connecting(&mut self, id: u16, verdict: Connect) {
        match verdict {
            Connect::Wait(message, card) => {
                let (now, limit) = (self.now, self.deferral_timeout_ms);
                let Some(p) = self.pending.get_mut(&id) else { return };
                let new_card = p.card.as_ref().map(|c| c.id) != card.as_ref().map(|c| c.id);
                if new_card {
                    // The player's time to fill it in is not the scripts' time to decide.
                    p.until = now + if card.is_some() { limit.max(CARD_TIMEOUT_MS) } else { limit };
                    p.card = card;
                    p.card_change = p.card_change.wrapping_add(1);
                    p.answer = AnswerIn::default();
                    p.answered = None;
                }
                if new_card || p.message != message {
                    p.message = message;
                    self.show_connecting(id);
                }
            }
            Connect::Allow => {
                let Some(p) = self.pending.remove(&id) else { return };
                // A ban made while it waited counts too.
                if !self.refuse_banned(p.addr, &p.name, p.license.as_deref()) {
                    self.enter(p.addr, p.name, p.license, p.session, p.replaced, Some(id), self.now);
                }
                if !self.by_addr.contains_key(&p.addr) {
                    self.script_in.push(ScriptIn::ConnectingGone { id });
                }
            }
            Connect::Deny(reason) => {
                self.refuse_connecting(id, &reason);
            }
        }
    }

    /// REFUSE to a connecting player. False: no such one.
    pub(crate) fn refuse_connecting(&mut self, id: u16, reason: &str) -> bool {
        let Some(p) = self.pending.remove(&id) else { return false };
        let reason = if reason.trim().is_empty() { DEFAULT_REASON } else { reason.trim() };
        self.log.push(format!("refused {} ({}): {reason}", p.addr, p.name));
        // The short reason is all an older client reads: the start of the whole one.
        let refuse = Msg::refuse_with_text(&reason.replace('\n', " "), reason);
        self.out.push((p.addr, refuse.clone()));
        self.kicked.insert(p.addr, Kicked { session: p.session, refuse, until: self.now + KICKED_MEMORY_MS });
        self.script_in.push(ScriptIn::ConnectingGone { id });
        true
    }

    pub(crate) fn cancel_connecting(&mut self, id: u16, why: &str) {
        if let Some(p) = self.pending.remove(&id) {
            self.log.push(format!("gave up connecting: {} ({id}): {why}", p.name));
            self.script_in.push(ScriptIn::ConnectingGone { id });
        }
    }

    pub(crate) fn connecting_step(&mut self, now: u64) {
        let gone: Vec<u16> = self.pending.iter().filter(|(_, p)| p.seen.elapsed(now) > TIMEOUT_MS).map(|(&id, _)| id).collect();
        for id in gone {
            self.cancel_connecting(id, "timed out");
        }
        let late: Vec<u16> = self.pending.iter().filter(|(_, p)| now > p.until).map(|(&id, _)| id).collect();
        for id in late {
            self.refuse_connecting(id, "connection timed out");
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn every_deferral_must_be_done_and_one_refusal_wins() {
        let mut d = Deferrals::default();
        assert_eq!(d.after_event(false), Connect::Allow);
        d.defer("queue");
        d.defer("allowlist");
        d.update("queue", "you are number 2");
        assert_eq!(d.state(), Connect::Wait("allowlist: Deferring connection...\nqueue: you are number 2".into(), None));
        d.done("allowlist");
        assert!(d.waits_for("queue") && !d.waits_for("allowlist"));
        assert_eq!(d.state(), Connect::Wait("queue: you are number 2".into(), None));
        d.done("queue");
        assert_eq!(d.state(), Connect::Allow);
        d.reject("late", "not on the list");
        assert_eq!(d.state(), Connect::Deny("not on the list".into()));
    }

    #[test]
    fn the_newest_card_is_shown_until_its_resource_says_something_else() {
        let shown = |d: &Deferrals| match d.state() {
            Connect::Wait(text, card) => (text, card.map(|c| c.json.clone())),
            other => panic!("{other:?}"),
        };
        let mut d = Deferrals::default();
        d.defer("rules");
        d.defer("whitelist");
        d.present("whitelist", "Code?", Card::new("{1}"));
        d.present("rules", "", Card::new("{2}"));
        assert_eq!(shown(&d), ("rules: Deferring connection...\nwhitelist: Code?".into(), Some("{2}".into())));
        let Connect::Wait(_, Some(card)) = d.state() else { panic!() };
        assert_eq!(d.owner_of(card.id), Some("rules"));
        d.done("rules");
        assert_eq!(d.owner_of(card.id), None);
        assert_eq!(shown(&d).1, Some("{1}".into()));
        d.update("whitelist", "Checking...");
        assert_eq!(shown(&d), ("whitelist: Checking...".into(), None));
        assert_eq!(Card::new(&"x".repeat(card::MAX_CARD + 1)), None);
    }

    #[test]
    fn a_canceled_event_refuses_with_the_kick_reason() {
        let mut d = Deferrals::default();
        assert_eq!(d.after_event(true), Connect::Deny(DEFAULT_REASON.into()));
        d.set_kick_reason("bad name");
        assert_eq!(d.after_event(true), Connect::Deny("bad name".into()));
        assert_eq!(d.after_event(false), Connect::Allow);
    }
}

//! CARD: the Adaptive Card a resource shows a player who is not let in yet (`deferrals.presentCard`), and the
//! player's answer (docs/PROTOCOL.md, "Cards while waiting"). There is no reliable lane before WELCOME, so the client
//! asks for the pieces it is missing and repeats its answer until the server has said it has all of it.
//!
//! client/joincard.h is the client's half in C++.

use crate::{newer16, MAGIC};

/// The message type, both ways: u64 the session number of the HELLO, u8 what it is, then its fields.
pub const CARD: u8 = 27;

// Client to server.
/// "I draw cards", with each HELLO once a CONNECTING came. Without it the server sends no CARD.
const HELLO_CARD: u8 = 0;
/// u32 card, u16 first piece, u8 how many.
const GET: u8 = 1;
/// u32 card, u16 the answer's number (from 1), u8 piece, u8 pieces, then the piece.
const ANSWER: u8 = 2;
// Server to client.
/// u32 card (0: none is shown), u32 its size in bytes, u16 how many times what is shown has changed (one that comes
/// late, with a lower number, is ignored).
const OFFER: u8 = 3;
/// u32 card, u16 piece, then its bytes.
const PIECE: u8 = 4;
/// u32 card, u16 the answer's number, u16 the pieces the server has (bit = index).
const GOT: u8 = 5;

/// Bytes of a card or an answer in one datagram.
pub const PIECE_BYTES: usize = 1000;
/// The largest card (JSON, UTF-8): a logo as a data: URI fits.
pub const MAX_CARD: usize = 256 * 1024;
/// The largest answer (JSON, UTF-8): 16 pieces.
pub const MAX_ANSWER: usize = 16 * PIECE_BYTES;
/// The most pieces one GET asks for.
pub const MAX_GET: u8 = 16;
/// How long the client waits for what it asked for before it asks again.
pub const RETRY_MS: u64 = 250;

#[derive(Debug, Clone, PartialEq)]
pub enum CardMsg {
    Hello,
    Get { card: u32, from: u16, count: u8 },
    Answer { card: u32, n: u16, piece: u8, pieces: u8, data: Vec<u8> },
    Offer { card: u32, size: u32, change: u16 },
    Piece { card: u32, index: u16, data: Vec<u8> },
    Got { card: u32, n: u16, have: u16 },
}

impl CardMsg {
    pub fn encode(&self, session: u64) -> Vec<u8> {
        let mut b = MAGIC.to_vec();
        b.push(CARD);
        b.extend_from_slice(&session.to_le_bytes());
        match self {
            CardMsg::Hello => b.push(HELLO_CARD),
            CardMsg::Get { card, from, count } => {
                b.push(GET);
                b.extend_from_slice(&card.to_le_bytes());
                b.extend_from_slice(&from.to_le_bytes());
                b.push(*count);
            }
            CardMsg::Answer { card, n, piece, pieces, data } => {
                b.push(ANSWER);
                b.extend_from_slice(&card.to_le_bytes());
                b.extend_from_slice(&n.to_le_bytes());
                b.extend_from_slice(&[*piece, *pieces]);
                b.extend_from_slice(data);
            }
            CardMsg::Offer { card, size, change } => {
                b.push(OFFER);
                b.extend_from_slice(&card.to_le_bytes());
                b.extend_from_slice(&size.to_le_bytes());
                b.extend_from_slice(&change.to_le_bytes());
            }
            CardMsg::Piece { card, index, data } => {
                b.push(PIECE);
                b.extend_from_slice(&card.to_le_bytes());
                b.extend_from_slice(&index.to_le_bytes());
                b.extend_from_slice(data);
            }
            CardMsg::Got { card, n, have } => {
                b.push(GOT);
                b.extend_from_slice(&card.to_le_bytes());
                b.extend_from_slice(&n.to_le_bytes());
                b.extend_from_slice(&have.to_le_bytes());
            }
        }
        b
    }

    /// A CARD's session number and what it says; None: not a CARD, or not a whole one.
    pub fn decode(b: &[u8]) -> Option<(u64, CardMsg)> {
        if b.len() < 12 || b[..2] != MAGIC || b[2] != CARD {
            return None;
        }
        let session = u64::from_le_bytes(b[3..11].try_into().ok()?);
        let f = &b[12..];
        let u32_at = |at: usize| Some(u32::from_le_bytes(f.get(at..at + 4)?.try_into().ok()?));
        let u16_at = |at: usize| Some(u16::from_le_bytes(f.get(at..at + 2)?.try_into().ok()?));
        let rest = |at: usize| f.get(at..).filter(|d| !d.is_empty() && d.len() <= PIECE_BYTES).map(<[u8]>::to_vec);
        let m = match b[11] {
            HELLO_CARD => CardMsg::Hello,
            GET => CardMsg::Get { card: u32_at(0)?, from: u16_at(4)?, count: *f.get(6)? },
            ANSWER => CardMsg::Answer { card: u32_at(0)?, n: u16_at(4)?, piece: *f.get(6)?, pieces: *f.get(7)?, data: rest(8)? },
            OFFER => CardMsg::Offer { card: u32_at(0)?, size: u32_at(4)?, change: u16_at(8)? },
            PIECE => CardMsg::Piece { card: u32_at(0)?, index: u16_at(4)?, data: rest(6)? },
            GOT => CardMsg::Got { card: u32_at(0)?, n: u16_at(4)?, have: u16_at(6)? },
            _ => return None,
        };
        Some((session, m))
    }
}

/// The server's side of an answer: its pieces, until they are all here.
#[derive(Debug, Default)]
pub struct AnswerIn {
    n: u16,
    pieces: Vec<Option<Vec<u8>>>,
    /// The number of the last answer that was whole.
    done: u16,
}

impl AnswerIn {
    /// A piece came. What to tell the client it has (GOT's `have`; None: the piece makes no sense, or is of an answer
    /// before), and the whole answer when this was its last piece.
    pub fn push(&mut self, n: u16, piece: u8, pieces: u8, data: Vec<u8>) -> (Option<u16>, Option<Vec<u8>>) {
        let count = usize::from(pieces);
        if n == 0 || count == 0 || count * PIECE_BYTES > MAX_ANSWER || piece >= pieces {
            return (None, None);
        }
        // Every piece but the last is full, so that the pieces make one answer only.
        if piece + 1 < pieces && data.len() != PIECE_BYTES {
            return (None, None);
        }
        let all = (((1u32) << count) - 1) as u16;
        if n == self.done {
            return (Some(all), None); // our GOT was lost
        }
        if n < self.done || n < self.n {
            return (None, None);
        }
        if n > self.n || self.pieces.len() != count {
            self.n = n;
            self.pieces = vec![None; count];
        }
        self.pieces[usize::from(piece)].get_or_insert(data);
        let have = self.pieces.iter().enumerate().fold(0u16, |m, (i, p)| if p.is_some() { m | 1 << i } else { m });
        if have != all {
            return (Some(have), None);
        }
        self.done = n;
        (Some(all), Some(std::mem::take(&mut self.pieces).into_iter().flatten().flatten().collect()))
    }

    /// An answer newer than `n` was already whole, or `n` itself.
    pub fn knows(&self, n: u16) -> bool {
        n <= self.done
    }
}

/// The client's side: the card on its screen, and the answer on its way.
#[derive(Debug, Default)]
pub struct CardIn {
    /// The change number of the newest OFFER.
    change: Option<u16>,
    card: u32,
    size: usize,
    pieces: Vec<Option<Vec<u8>>>,
    asked: Option<(u64, u16)>,
    whole: Option<String>,
    n: u16,
    /// The pieces of the answer the server has not said it has, and when they last went.
    out: Vec<Option<Vec<u8>>>,
    sent: Option<u64>,
}

impl CardIn {
    /// The card to draw, once it is all here.
    pub fn card(&self) -> Option<&str> {
        self.whole.as_deref()
    }

    /// The answer went out and the server does not have all of it yet.
    pub fn answering(&self) -> bool {
        self.out.iter().any(Option::is_some)
    }

    pub fn on(&mut self, m: CardMsg) {
        match m {
            CardMsg::Offer { change, .. } if self.change.is_some_and(|c| c != change && !newer16(change, c)) => {}
            CardMsg::Offer { card, size, change } if card != self.card => {
                *self = CardIn { change: Some(change), ..CardIn::default() };
                if card != 0 && size > 0 && size as usize <= MAX_CARD {
                    self.card = card;
                    self.size = size as usize;
                    self.pieces = vec![None; self.size.div_ceil(PIECE_BYTES)];
                }
            }
            CardMsg::Piece { card, index, data } if card == self.card && self.whole.is_none() => {
                let at = usize::from(index);
                if at >= self.pieces.len() || data.len() != PIECE_BYTES.min(self.size - at * PIECE_BYTES) {
                    return;
                }
                self.pieces[at] = Some(data);
                if self.pieces.iter().all(Option::is_some) {
                    let all: Vec<u8> = std::mem::take(&mut self.pieces).into_iter().flatten().flatten().collect();
                    self.whole = Some(String::from_utf8_lossy(&all).into_owned());
                }
            }
            CardMsg::Got { card, n, have } if card == self.card && n == self.n => {
                for (i, p) in self.out.iter_mut().enumerate() {
                    if have & (1 << i) != 0 {
                        *p = None;
                    }
                }
            }
            _ => {}
        }
    }

    /// The player pressed a button: `json` goes to the server. False: there is no card, or it is too long.
    pub fn answer(&mut self, json: &str) -> bool {
        if self.whole.is_none() || json.is_empty() || json.len() > MAX_ANSWER {
            return false;
        }
        self.n += 1;
        self.out = json.as_bytes().chunks(PIECE_BYTES).map(|c| Some(c.to_vec())).collect();
        self.sent = None;
        true
    }

    /// What to send now.
    pub fn due(&mut self, now: u64) -> Vec<CardMsg> {
        let mut out = Vec::new();
        if let Some(from) = self.pieces.iter().position(Option::is_none) {
            // The next lot as soon as this one is in; the same again when it stays away.
            let next = self.asked.is_none_or(|(at, upto)| from >= usize::from(upto) || now.saturating_sub(at) >= RETRY_MS);
            if next {
                let upto = self.pieces.len().min(from + usize::from(MAX_GET));
                self.asked = Some((now, upto as u16));
                out.push(CardMsg::Get { card: self.card, from: from as u16, count: (upto - from) as u8 });
            }
        }
        if self.answering() && self.sent.is_none_or(|at| now.saturating_sub(at) >= RETRY_MS) {
            self.sent = Some(now);
            let pieces = self.out.len() as u8;
            for (i, p) in self.out.iter().enumerate() {
                if let Some(data) = p {
                    out.push(CardMsg::Answer { card: self.card, n: self.n, piece: i as u8, pieces, data: data.clone() });
                }
            }
        }
        out
    }
}

/// The server's answer to a GET: the pieces of `card` it asks for.
pub fn pieces(id: u32, card: &str, from: u16, count: u8) -> Vec<CardMsg> {
    card.as_bytes()
        .chunks(PIECE_BYTES)
        .enumerate()
        .skip(usize::from(from))
        .take(usize::from(count.min(MAX_GET)))
        .map(|(i, c)| CardMsg::Piece { card: id, index: i as u16, data: c.to_vec() })
        .collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn every_message_reads_back_and_a_cut_one_does_not() {
        for m in [
            CardMsg::Hello,
            CardMsg::Get { card: 7, from: 300, count: 16 },
            CardMsg::Answer { card: 7, n: 2, piece: 1, pieces: 3, data: vec![1, 2, 3] },
            CardMsg::Offer { card: 7, size: 70_000, change: 3 },
            CardMsg::Piece { card: 7, index: 260, data: vec![9; PIECE_BYTES] },
            CardMsg::Got { card: 7, n: 2, have: 5 },
        ] {
            let b = m.encode(99);
            assert_eq!(CardMsg::decode(&b), Some((99, m.clone())));
            for cut in 0..b.len().min(20) {
                let got = CardMsg::decode(&b[..cut]);
                assert!(got != Some((99, m.clone())), "{m:?} cut at {cut}");
            }
        }
        let long = CardMsg::Piece { card: 7, index: 0, data: vec![9; PIECE_BYTES + 1] }.encode(1);
        assert_eq!(CardMsg::decode(&long), None);
    }

    #[test]
    fn a_card_and_its_answer_cross_a_line_that_loses_half() {
        let card = format!("{{\"x\":\"{}\"}}", "ñ".repeat(20_000));
        let answer = format!("{{\"y\":\"{}\"}}", "a".repeat(5_300));
        let (mut cl, mut srv) = (CardIn::default(), AnswerIn::default());
        cl.on(CardMsg::Offer { card: 5, size: card.len() as u32, change: 1 });
        let (mut k, mut got) = (0u32, Vec::new());
        let mut lost = || {
            k = k.wrapping_mul(1_103_515_245).wrapping_add(12_345);
            (k >> 16) & 1 == 0
        };
        for t in 0..4_000u64 {
            let mut back = Vec::new();
            for m in cl.due(t * 10) {
                if lost() {
                    continue;
                }
                match m {
                    CardMsg::Get { card: id, from, count } => back.extend(pieces(id, &card, from, count)),
                    CardMsg::Answer { card: id, n, piece, pieces, data } => {
                        let (have, whole) = srv.push(n, piece, pieces, data);
                        back.extend(have.map(|have| CardMsg::Got { card: id, n, have }));
                        got.extend(whole);
                    }
                    _ => unreachable!(),
                }
            }
            for m in back {
                if !lost() {
                    cl.on(m);
                }
            }
            if cl.card() == Some(card.as_str()) && cl.n == 0 {
                assert!(cl.answer(&answer));
            }
        }
        assert_eq!(cl.card(), Some(card.as_str()));
        assert_eq!(got, vec![answer.into_bytes()], "once, whole");
        assert!(!cl.answering());
    }

    #[test]
    fn nonsense_changes_nothing() {
        let mut a = AnswerIn::default();
        assert_eq!(a.push(1, 0, 0, vec![1]), (None, None));
        assert_eq!(a.push(1, 0, 17, vec![1; PIECE_BYTES]), (None, None));
        assert_eq!(a.push(1, 2, 2, vec![1]), (None, None));
        assert_eq!(a.push(1, 0, 2, vec![1]), (None, None), "a short piece that is not the last");
        assert_eq!(a.push(2, 0, 1, vec![1]), (Some(1), Some(vec![1])));
        assert_eq!(a.push(2, 0, 1, vec![1]), (Some(1), None), "again: it has it");
        assert_eq!(a.push(1, 0, 1, vec![1]), (None, None), "an older one");
        let mut c = CardIn::default();
        c.on(CardMsg::Offer { card: 1, size: MAX_CARD as u32 + 1, change: 1 });
        assert!(c.due(0).is_empty() && !c.answer("{}"));
        c.on(CardMsg::Offer { card: 2, size: 3, change: 2 });
        c.on(CardMsg::Piece { card: 2, index: 0, data: vec![b'x'; 4] });
        c.on(CardMsg::Piece { card: 2, index: 9, data: vec![b'x'; 3] });
        assert_eq!(c.card(), None);
        c.on(CardMsg::Piece { card: 2, index: 0, data: b"{}\n".to_vec() });
        assert_eq!(c.card(), Some("{}\n"));
        c.on(CardMsg::Offer { card: 1, size: 9, change: 1 });
        assert_eq!(c.card(), Some("{}\n"), "one that came late");
        c.on(CardMsg::Offer { card: 0, size: 0, change: 3 });
        assert_eq!(c.card(), None);
    }
}

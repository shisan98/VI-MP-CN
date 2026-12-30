//! A simulated network for tests: datagrams between numbered nodes that may be lost, delayed,
//! reordered (by jitter), duplicated or held back and handed over in a burst, all from a seeded generator so a
//! failure repeats.

use std::collections::BTreeMap;

/// xorshift64*: small, no dependencies, the same sequence on every machine.
#[derive(Debug, Clone)]
pub struct Rng(u64);

impl Rng {
    pub fn new(seed: u64) -> Rng {
        Rng(seed.max(1))
    }
    pub fn next_u64(&mut self) -> u64 {
        let mut x = self.0;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        self.0 = x;
        x.wrapping_mul(0x2545_F491_4F6C_DD1D)
    }
    /// Uniform in [0, 1).
    pub fn f(&mut self) -> f64 {
        (self.next_u64() >> 11) as f64 / (1u64 << 53) as f64
    }
    pub fn chance(&mut self, p: f64) -> bool {
        self.f() < p
    }
}

/// How bad the network is.
#[derive(Debug, Clone, Copy)]
pub struct Conditions {
    pub loss: f64,
    pub duplicate: f64,
    pub delay_ms: u64,
    /// Up to this much more delay, at random: datagrams overtake each other.
    pub jitter_ms: u64,
}

impl Conditions {
    pub const PERFECT: Conditions = Conditions { loss: 0.0, duplicate: 0.0, delay_ms: 0, jitter_ms: 0 };
    pub fn bad(loss: f64) -> Conditions {
        Conditions { loss, duplicate: 0.05, delay_ms: 40, jitter_ms: 80 }
    }
}

#[derive(Debug)]
struct InFlight {
    at: u64,
    order: u64,
    from: usize,
    to: usize,
    bytes: Vec<u8>,
}

/// Datagrams in flight between nodes 0..n.
#[derive(Debug)]
pub struct SimNet {
    pub cond: Conditions,
    /// A node's own line, in place of `cond`, for what it sends and what it is sent. (Between two nodes that both
    /// have one, the sender's.)
    pub own: BTreeMap<usize, Conditions>,
    /// Stalls: (every, long). At every `every` ms the network stops for `long` ms; what would have come meanwhile
    /// comes all at once when it goes on.
    pub stall: Option<(u64, u64)>,
    rng: Rng,
    flight: Vec<InFlight>,
    order: u64,
    pub sent: u64,
    pub lost: u64,
}

impl SimNet {
    pub fn new(cond: Conditions, seed: u64) -> SimNet {
        SimNet { cond, own: BTreeMap::new(), stall: None, rng: Rng::new(seed), flight: Vec::new(), order: 0, sent: 0, lost: 0 }
    }

    pub fn send(&mut self, now: u64, from: usize, to: usize, bytes: Vec<u8>) {
        let cond = self.own.get(&from).or_else(|| self.own.get(&to)).copied().unwrap_or(self.cond);
        self.sent += 1;
        if self.rng.chance(cond.loss) {
            self.lost += 1;
            return;
        }
        let copies = if self.rng.chance(cond.duplicate) { 2 } else { 1 };
        for _ in 0..copies {
            let jitter = if cond.jitter_ms > 0 { self.rng.next_u64() % (cond.jitter_ms + 1) } else { 0 };
            let mut at = now + cond.delay_ms + jitter;
            if let Some((every, long)) = self.stall {
                let into = at % every.max(1);
                if into < long {
                    at += long - into;
                }
            }
            self.order += 1;
            self.flight.push(InFlight { at, order: self.order, from, to, bytes: bytes.clone() });
        }
    }

    /// The datagrams that have arrived by `now`, in arrival order: (from, to, bytes).
    pub fn deliver(&mut self, now: u64) -> Vec<(usize, usize, Vec<u8>)> {
        let mut due: Vec<InFlight> = Vec::new();
        let mut i = 0;
        while i < self.flight.len() {
            if self.flight[i].at <= now {
                due.push(self.flight.swap_remove(i));
            } else {
                i += 1;
            }
        }
        due.sort_by_key(|d| (d.at, d.order));
        due.into_iter().map(|d| (d.from, d.to, d.bytes)).collect()
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{Item, Msg, RelRecv, RelSend};

    /// A node with a line of its own is alone on it, and what a stall holds back comes at its end, in order.
    #[test]
    fn a_line_of_its_own_and_a_stall() {
        let mut net = SimNet::new(Conditions::PERFECT, 1);
        net.own.insert(2, Conditions { loss: 1.0, ..Conditions::PERFECT });
        net.stall = Some((1_000, 300));
        for now in [990, 1_010, 1_200] {
            for to in [1, 2] {
                net.send(now, 0, to, vec![(now / 10) as u8]);
            }
            net.send(now, 2, 0, vec![0]);
        }
        let got = |net: &mut SimNet, now| net.deliver(now).into_iter().map(|(f, t, b)| (f, t, b[0])).collect::<Vec<_>>();
        assert_eq!(got(&mut net, 990), [(0, 1, 99)]);
        assert_eq!(got(&mut net, 1_299), []);
        assert_eq!(got(&mut net, 1_300), [(0, 1, 101), (0, 1, 120)]);
        assert_eq!((net.sent, net.lost), (9, 6));
    }

    /// One reliable channel, node 0 to node 1, over a bad network: every item arrives exactly
    /// once and in order, and the acks (over the same bad network) let the sender forget them.
    fn channel(loss: f64, seed: u64) -> (u64, u64) {
        let mut net = SimNet::new(Conditions::bad(loss), seed);
        let (mut tx, mut rx) = (RelSend::default(), RelRecv::default());
        let mut got = Vec::new();
        let total = 500u16;
        let mut pushed = 0u16;
        let mut now = 0u64;
        while now < 120_000 && (got.len() < total as usize || tx.unacked() > 0) {
            // A burst of items now and then, as nodes and events would come.
            if pushed < total && now % 30 == 0 {
                for _ in 0..3.min(total - pushed) {
                    pushed += 1;
                    tx.push(Item::Event { net: 1, t: now as u32, event: 1, data: pushed.to_le_bytes().to_vec() });
                }
            }
            for m in tx.due(now, 64) {
                net.send(now, 0, 1, m.encode());
            }
            for (_, to, b) in net.deliver(now) {
                match (to, Msg::decode(&b).unwrap()) {
                    (1, Msg::Rel { seq, item }) => got.extend(rx.on_rel(seq, item)),
                    (0, Msg::Ack { upto, mask }) => tx.on_ack(upto, mask),
                    _ => unreachable!(),
                }
            }
            if now % 50 == 0 {
                if let Some(a) = rx.take_ack() {
                    net.send(now, 1, 0, a.encode());
                }
            }
            now += 10;
        }
        let order: Vec<u16> = got
            .iter()
            .map(|it| match it {
                Item::Event { data, .. } => u16::from_le_bytes([data[0], data[1]]),
                _ => unreachable!(),
            })
            .collect();
        assert_eq!(order, (1..=total).collect::<Vec<_>>(), "loss {loss}, seed {seed}");
        assert_eq!(tx.unacked(), 0, "loss {loss}: acked in the end");
        (now, tx.resent)
    }

    #[test]
    fn reliable_items_arrive_once_and_in_order_with_10_percent_loss() {
        for seed in 1..=5 {
            let (ms, _) = channel(0.10, seed);
            assert!(ms < 30_000, "took {ms} ms");
        }
    }

    #[test]
    fn reliable_items_arrive_once_and_in_order_with_30_percent_loss() {
        for seed in 1..=5 {
            let (ms, resent) = channel(0.30, seed);
            assert!(ms < 60_000, "took {ms} ms");
            assert!(resent > 0);
        }
    }

    #[test]
    fn the_network_is_repeatable() {
        let run = |seed| {
            let mut n = SimNet::new(Conditions::bad(0.3), seed);
            for i in 0..100u64 {
                n.send(i, 0, 1, vec![i as u8]);
            }
            n.deliver(10_000).into_iter().map(|d| d.2[0]).collect::<Vec<_>>()
        };
        assert_eq!(run(7), run(7));
        assert_ne!(run(7), run(8));
    }
}

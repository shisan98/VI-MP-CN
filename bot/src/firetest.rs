//! `--scenario fire`: a player burns and is put out (W2). `--scenario indoors`: a player goes in and out of an interior
//! (F16). Measured with bots over the network, no game.
//!
//! Each round is a player who burns, or is in, for 3 s, one who watches, and one who comes meanwhile. The player's game
//! tells it as client/grime.h does (NODE_GRIME, at least 0.5 s after the last one) or client/indoors.h (NODE_INDOORS,
//! once it has been in the same room for 0.3 s).

use std::net::SocketAddr;
use std::time::{Duration, Instant};

use crate::ramtest::Bot;
use vimp_proto::{appearance, grime, indoors, Pose, GRIME_ON_FIRE, GRIME_TELLS_FIRE, NODE_APPEARANCE, NODE_GRIME, NODE_INDOORS};

const BURN_MS: u64 = 3_000;
const SEND_MS: u64 = 500;
const SETTLE_MS: u64 = 300;

/// What the player's game says, on and off.
#[derive(Clone)]
pub struct What {
    name: &'static str,
    seen: &'static str,
    node: u8,
    on: Vec<u8>,
    off: Vec<u8>,
    /// How long their game waits before it tells.
    settle: u64,
}

pub fn fire() -> What {
    let (on, off) = (grime(0, GRIME_TELLS_FIRE | GRIME_ON_FIRE), grime(0, GRIME_TELLS_FIRE));
    What { name: "fire", seen: "burning", node: NODE_GRIME, on, off, settle: 0 }
}

pub fn inside() -> What {
    What { name: "indoors", seen: "in the room", node: NODE_INDOORS, on: indoors(0x1234_5678), off: indoors(0), settle: SETTLE_MS }
}

/// ms until the watcher saw the fire, and saw it out. The late one must see it too.
fn round(i: usize, ping: u64, server: SocketAddr, ped: u64, what: &What) -> Result<(u64, u64), String> {
    let start = Instant::now();
    let name = |n: &str| format!("{}{i}{n}", what.name);
    let mut b: Vec<Bot> = ["burns", "watcher"].iter().map(|n| Bot::new(&name(n), server, ping / 2)).collect();
    let y = if what.node == NODE_GRIME { 80_000.0 } else { 90_000.0 } + 1_000.0 * i as f32;
    let (mut dressed, mut next_pose, mut burns_at) = (0, 0, None);
    let (mut sent, mut sent_at) = (None, 0);
    let (mut lit, mut late_lit, mut out) = (None, false, None);
    loop {
        let now = start.elapsed().as_millis() as u64;
        for x in &mut b {
            x.pump(now);
            if let Some(why) = &x.cl.refused {
                return Err(format!("refused: {why}"));
            }
        }
        if now > 20_000 {
            return Err(format!("took more than 20 s (seen {}: {lit:?}, by the late one: {late_lit})", what.seen));
        }
        std::thread::sleep(Duration::from_millis(4));
        let ids: Vec<u16> = b.iter().map_while(|x| x.cl.id).collect();
        while dressed < ids.len() {
            b[dressed].cl.set_node(ids[dressed], NODE_APPEARANCE, appearance(ped, 0));
            dressed += 1;
        }
        if now >= next_pose {
            next_pose = now + 50;
            for (k, id) in ids.iter().enumerate() {
                b[k].cl.send_move(*id, Pose { pos: [4.0 * k as f32, y, 20.0], ..Pose::default() }, now);
            }
        }
        if ids.len() < 2 {
            continue;
        }
        let fire = |x: &Bot| x.cl.remotes.get(&ids[0]).and_then(|r| r.nodes.get(&what.node)).map(|n| n.1 == what.on);
        if burns_at.is_none() && fire(&b[1]) == Some(false) {
            burns_at = Some(now + 700);
        }
        let burning = burns_at.is_some_and(|t| now >= t + what.settle && now < t + what.settle + BURN_MS);
        if sent != Some(burning) && (sent.is_none() || now >= sent_at + SEND_MS) {
            (sent, sent_at) = (Some(burning), now);
            b[0].cl.set_node(ids[0], what.node, if burning { what.on.clone() } else { what.off.clone() });
        }
        let Some(t) = burns_at else { continue };
        if b.len() == 2 && now >= t + 500 {
            b.push(Bot::new(&name("late"), server, ping / 2));
            continue;
        }
        if lit.is_none() && fire(&b[1]) == Some(true) {
            lit = Some(now - t);
        }
        late_lit |= b.len() > 2 && fire(&b[2]) == Some(true);
        if out.is_none() && now > t + BURN_MS && fire(&b[1]) == Some(false) {
            out = Some(now - t - BURN_MS);
        }
        if let (Some(lit), Some(gone), Some(false)) = (lit, out, b.get(2).and_then(fire)) {
            for x in &mut b {
                let bye = x.cl.bye();
                let _ = x.sock.send_to(&bye, server);
            }
            return if late_lit { Ok((lit, gone)) } else { Err("who came meanwhile did not see it".into()) };
        }
    }
}

/// Runs the rounds at once; the exit code.
pub fn run(server: SocketAddr, ped: u64, what: What) -> i32 {
    let rounds: Vec<_> = [0u64, 40, 100, 200]
        .into_iter()
        .enumerate()
        .map(|(i, ping)| {
            let what = what.clone();
            (ping, std::thread::spawn(move || round(i, ping, server, ped, &what)))
        })
        .collect();
    let mut bad = 0;
    for (ping, t) in rounds {
        let r = t.join().unwrap_or_else(|_| Err("the round stopped".into()));
        let ok = matches!(r, Ok((lit, out)) if lit.max(out) < what.settle + 2 * ping + 200);
        bad += i32::from(!ok);
        match r {
            Ok((lit, out)) => println!(
                "{}: ping {ping:>3} ms: seen {} after {lit} ms, by who came later too, and out after {out} ms{}",
                what.name,
                what.seen,
                if ok { "" } else { ": FAILED" }
            ),
            Err(e) => println!("{}: ping {ping:>3} ms: FAILED: {e}", what.name),
        }
    }
    println!("{}: {}", what.name, if bad == 0 { "ok".into() } else { format!("{bad} rounds FAILED") });
    i32::from(bad != 0)
}

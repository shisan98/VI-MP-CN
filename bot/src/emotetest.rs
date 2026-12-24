//! `--scenario emote`: an animation a resource plays on its player (L9), measured with bots over the network, no game.
//!
//! Each round: one plays a clip of 4 s, then one that lasts until it is stopped. One watches: how long after its start it
//! hears of it, and how far apart the two put its start on their clocks (what is left of it is counted from there). A third joins during the
//! second and must be told of it; both must hear that it ended.

use std::net::SocketAddr;
use std::time::{Duration, Instant};

use crate::ramtest::Bot;
use vimp_proto::{appearance, emote, read_emote, Pose, NODE_APPEARANCE, NODE_EMOTE};

const CLIP_MS: u32 = 4_000;
const FIRST: (u32, u32) = (0x1111, 0x2222);
const HELD: (u32, u32) = (0x1111, 0x3333);

#[derive(Default, Debug)]
struct Got {
    heard: u64,
    /// How long ago it began for the watcher less for the player, ms.
    apart: i64,
    late: u64,
    ended: u64,
}

fn round(i: usize, ping: u64, server: SocketAddr, ped: u64) -> Result<Got, String> {
    let start = Instant::now();
    let bot = |n: &str| Bot::new(&format!("emote{i}{n}"), server, ping / 2);
    let mut b: Vec<Bot> = vec![bot("one"), bot("two")];
    let mut dressed = [false; 3];
    let y = 120_000.0 + 1_000.0 * i as f32;
    let (mut next_pose, mut go) = (0, None);
    let (mut first, mut held, mut joined, mut over) = (None, None, None, None);
    let mut got = Got::default();
    loop {
        let now = start.elapsed().as_millis() as u64;
        for (k, x) in b.iter_mut().enumerate() {
            x.pump(now);
            if let Some(why) = &x.cl.refused {
                return Err(format!("refused: {why}"));
            }
            if let (Some(id), false) = (x.cl.id, dressed[k]) {
                dressed[k] = true;
                x.cl.set_node(id, NODE_APPEARANCE, appearance(ped, 0));
            }
            if let (Some(id), true) = (x.cl.id, now >= next_pose) {
                x.cl.send_move(id, Pose { pos: [k as f32, y, 20.0], ..Pose::default() }, now);
            }
        }
        if now >= next_pose {
            next_pose = now + 33;
        }
        if now > 25_000 {
            return Err(format!("took more than 25 s ({got:?})"));
        }
        std::thread::sleep(Duration::from_millis(2));
        let (Some(me), Some(_)) = (b[0].cl.id, b[1].cl.id) else { continue };
        let go = *go.get_or_insert(now + 3_000);
        let sees = |x: &Bot| x.cl.remotes.get(&me).and_then(|r| r.nodes.get(&NODE_EMOTE)).map(|n| read_emote(&n.1));
        let play = |x: &mut Bot, c: (u32, u32), ms: u32| {
            let at = x.cl.server_now(now).unwrap_or(0);
            x.cl.set_node(me, NODE_EMOTE, emote(Some((c.0, c.1, at, ms))));
        };
        if first.is_none() && now >= go {
            first = Some(now);
            play(&mut b[0], FIRST, CLIP_MS);
        }
        let Some(t) = first else { continue };
        if got.heard == 0 {
            if let Some(Some((d, c, at, ms))) = sees(&b[1]) {
                if (d, c, ms) != (FIRST.0, FIRST.1, CLIP_MS) {
                    return Err("another clip came".into());
                }
                got.heard = now - t;
                got.apart = i64::from(b[1].cl.server_now(now).unwrap_or(0).wrapping_sub(at) as i32) - (now - t) as i64;
            }
        }
        // Its end is told as client/emote.h does: 300 ms after the game stops playing it, and then the next one begins.
        if held.is_none() && now >= t + u64::from(CLIP_MS) + 300 {
            b[0].cl.set_node(me, NODE_EMOTE, emote(None));
            held = Some(now + 500);
        }
        let Some(h) = held else { continue };
        if joined.is_none() && now >= h {
            if sees(&b[1]) != Some(None) {
                return Err("the watcher was not told in half a second that the first was over".into());
            }
            play(&mut b[0], HELD, 0);
            b.push(bot("late"));
            joined = Some(now);
        }
        if let (Some(j), 0) = (joined, got.late) {
            if let Some(Some((d, c, _, 0))) = b.get(2).and_then(sees) {
                if (d, c) == HELD {
                    got.late = now - j;
                    b[0].cl.set_node(me, NODE_EMOTE, emote(None));
                    over = Some(now);
                }
            }
        }
        if let Some(o) = over {
            if sees(&b[1]) == Some(None) && sees(&b[2]) == Some(None) {
                got.ended = now - o;
                for x in &mut b {
                    let bye = x.cl.bye();
                    let _ = x.sock.send_to(&bye, server);
                }
                return Ok(got);
            }
        }
    }
}

/// Runs the rounds at once; the exit code.
pub fn run(server: SocketAddr, ped: u64) -> i32 {
    let rounds: Vec<_> = [0u64, 40, 100, 200]
        .into_iter()
        .enumerate()
        .map(|(i, ping)| (ping, std::thread::spawn(move || round(i, ping, server, ped))))
        .collect();
    let mut bad = 0;
    for (ping, t) in rounds {
        let r = t.join().unwrap_or_else(|_| Err("the round stopped".into()));
        let ok = matches!(&r, Ok(g) if g.heard < 300 + 2 * ping && g.apart.abs() < 60 && g.ended < 300 + 2 * ping);
        bad += i32::from(!ok);
        match r {
            Ok(g) => println!(
                "emote: ping {ping:>3} ms: heard {} ms after it began, when it began told to {} ms; one who joined during another was told {} ms after; its end reached both in {} ms{}",
                g.heard, g.apart.abs(), g.late, g.ended, if ok { "" } else { ": FAILED" }
            ),
            Err(e) => println!("emote: ping {ping:>3} ms: FAILED: {e}"),
        }
    }
    println!("emote: {}", if bad == 0 { "ok".into() } else { format!("{bad} rounds FAILED") });
    i32::from(bad != 0)
}

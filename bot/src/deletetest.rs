//! `--scenario delete`: a server script deletes vehicles (DeleteEntity), measured with bots over the network, no game.
//! The server runs `--cfg testdata/delete/server.cfg`: at most 3 vehicles a player, and /wipe takes them away.
//!
//! One makes 6 vehicles at once; another stands by. Both must be left with the same 3. Then the first says /wipe: both
//! must be left with none, though its game goes on sending them for a while, as an older client does.

use std::net::SocketAddr;
use std::time::{Duration, Instant};

use crate::ramtest::Bot;
use vimp_proto::{appearance, blob, Pose, ENTITY_VEHICLE, NODE_APPEARANCE};

const MADE: u16 = 6;
const KEPT: usize = 3;

/// ms until both had the same 3, and until both had none.
fn round(i: usize, ping: u64, server: SocketAddr, model: u64, ped: u64) -> Result<[u64; 2], String> {
    let start = Instant::now();
    let mut b: Vec<Bot> = ["maker", "other"].iter().map(|n| Bot::new(&format!("del{i}{n}"), server, ping / 2)).collect();
    let y = 160_000.0 + 1_000.0 * i as f32;
    let pose = |x: f32| Pose { pos: [x, y, 20.0], ..Pose::default() };
    let (mut said, mut next_pose, mut made, mut left, mut wiped, mut none) = (false, 0, None, None, None, None);
    let mut cars: Vec<u16> = Vec::new();
    loop {
        let now = start.elapsed().as_millis() as u64;
        for x in &mut b {
            x.pump(now);
            if let Some(why) = &x.cl.refused {
                return Err(format!("refused: {why}"));
            }
        }
        if now > 25_000 {
            return Err(format!("took more than 25 s: the maker has {}, the other sees {}", b[0].cl.mine.len(), b[1].cl.remotes.len()));
        }
        std::thread::sleep(Duration::from_millis(2));
        let (Some(maker), Some(other)) = (b[0].cl.id, b[1].cl.id) else { continue };
        if !said {
            said = true;
            for (x, id) in b.iter_mut().zip([maker, other]) {
                x.cl.set_node(id, NODE_APPEARANCE, appearance(ped, 0));
                x.cl.hello_vehicles();
            }
        }
        if now >= next_pose {
            next_pose = now + 33;
            b[0].cl.send_move(maker, pose(0.0), now);
            b[1].cl.send_move(other, pose(2.0), now);
            for (k, &car) in cars.iter().enumerate() {
                b[0].cl.send_vehicle_move(car, pose(5.0 + 4.0 * k as f32), now);
            }
        }
        // Every one it ever had goes on being sent.
        for net in b[0].cl.mine.values().copied().collect::<Vec<_>>() {
            if !cars.contains(&net) {
                cars.push(net);
                b[0].cl.set_node(net, NODE_APPEARANCE, appearance(model, 0));
            }
        }
        let mut mine: Vec<u16> = b[0].cl.mine.values().copied().collect();
        let mut seen: Vec<u16> = b[1].cl.remotes.keys().copied().filter(|n| cars.contains(n)).collect();
        mine.sort_unstable();
        seen.sort_unstable();
        if made.is_none() && b[1].cl.remotes.contains_key(&maker) && now > 2_000 {
            made = Some(now);
            for local in 1..=MADE {
                b[0].cl.claim(local, ENTITY_VEHICLE);
            }
        }
        let Some(m) = made else { continue };
        // The other three can come and go between two looks. That these stay the ones is checked for 2 s below.
        if left.is_none() && mine.len() == KEPT && seen == mine {
            left = Some(now);
        }
        let Some(l) = left else { continue };
        if wiped.is_none() {
            if mine.len() != KEPT || seen != mine {
                return Err(format!("not the same 3 for both: {mine:?} {seen:?}"));
            }
            if now >= l + 2_000 {
                wiped = Some(now);
                b[0].cl.send_blob(blob::KIND_CHAT, b"/wipe");
            }
        }
        let Some(w) = wiped else { continue };
        if mine.is_empty() && seen.is_empty() {
            none.get_or_insert(now);
        } else if none.is_some() {
            return Err("a deleted vehicle came back".into());
        }
        if let Some(n) = none.filter(|n| now >= n + 2_000) {
            for x in &mut b {
                let bye = x.cl.bye();
                let _ = x.sock.send_to(&bye, server);
            }
            return Ok([l - m, n - w]);
        }
    }
}

/// Runs the rounds at once; the exit code.
pub fn run(server: SocketAddr, model: u64, ped: u64) -> i32 {
    let rounds: Vec<_> = [0u64, 40, 100, 200]
        .into_iter()
        .enumerate()
        .map(|(i, ping)| (ping, std::thread::spawn(move || round(i, ping, server, model, ped))))
        .collect();
    let mut bad = 0;
    for (ping, t) in rounds {
        match t.join().unwrap_or_else(|_| Err("the round stopped".into())) {
            Ok([three, none]) => println!("delete: ping {ping:>3} ms: 6 made, the same 3 left for both after {three} ms; all deleted for both {none} ms after /wipe, and none came back"),
            Err(e) => {
                bad += 1;
                println!("delete: ping {ping:>3} ms: FAILED: {e}");
            }
        }
    }
    println!("delete: {}", if bad == 0 { "ok".into() } else { format!("{bad} rounds FAILED") });
    i32::from(bad != 0)
}

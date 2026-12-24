//! `--scenario fuel`: the petrol in a car's tank (D18), measured with bots over the network, no game.
//!
//! Each round: one drives a car that burns 5 % of its tank a second and says so as client/fuel.h does, one watches. After
//! 5 s the driver gets out and the second takes the wheel: it must start with what was left. It drives on for 3 s. A third
//! who joins then must be told too.

use std::net::SocketAddr;
use std::time::{Duration, Instant};

use crate::ramtest::Bot;
use vimp_proto::{appearance, fuel, read_fuel, vehicle, Pose, ENTITY_VEHICLE, F_VEHICLE, NODE_APPEARANCE, NODE_FUEL, NODE_VEHICLE};

const START: f32 = 0.8;
const BURNS: f32 = 0.05; // of a tank, a second
const FIRST_MS: u64 = 5_000;
const THEN_MS: u64 = 3_000;

struct Got {
    /// The furthest the watcher's copy was from the tank, of a tank.
    apart: f32,
    /// ... and what the next driver started with, less what was left.
    start_off: f32,
    late_off: f32,
    nodes: u32,
}

fn round(i: usize, ping: u64, server: SocketAddr, model: u64, ped: u64) -> Result<Got, String> {
    let start = Instant::now();
    let bot = |n: &str| Bot::new(&format!("fuel{i}{n}"), server, ping / 2);
    let mut b: Vec<Bot> = vec![bot("one"), bot("two")];
    let y = 110_000.0 + 1_000.0 * i as f32;
    let (mut car, mut claimed, mut next_pose, mut go) = (None, vec![false; 3], 0, 0);
    let (mut tank, mut said, mut said_at, mut last) = (START, -1.0f32, 0u64, 0u64);
    let mut got = Got { apart: 0.0, start_off: f32::NAN, late_off: f32::NAN, nodes: 0 };
    let (mut out, mut asked, mut second, mut late) = (false, false, None, None);
    loop {
        let now = start.elapsed().as_millis() as u64;
        for x in &mut b {
            x.pump(now);
            if let Some(why) = &x.cl.refused {
                return Err(format!("refused: {why}"));
            }
        }
        if now > 30_000 {
            return Err(format!("took more than 30 s (second driver {second:?}, late one {late:?})"));
        }
        std::thread::sleep(Duration::from_millis(4));
        for (k, x) in b.iter_mut().enumerate() {
            if let (Some(id), false) = (x.cl.id, claimed[k]) {
                claimed[k] = true;
                x.cl.set_node(id, NODE_APPEARANCE, appearance(ped, 0));
                x.cl.hello_vehicles();
                if k == 0 {
                    x.cl.claim(1, ENTITY_VEHICLE);
                }
            }
        }
        let Some(net) = car else {
            if let (Some(&n), Some(id), Some(_)) = (b[0].cl.mine.get(&1), b[0].cl.id, b[1].cl.id) {
                b[0].cl.set_node(n, NODE_APPEARANCE, appearance(model, 0));
                b[0].cl.request_seat(n, -1, true);
                b[0].cl.set_node(id, NODE_VEHICLE, vehicle(n, -1));
                car = Some(n);
                go = now + 2_500;
            }
            continue;
        };
        if now >= next_pose {
            next_pose = now + 33;
            for x in &mut b {
                let Some(id) = x.cl.id else { continue };
                x.cl.send_move(id, Pose { pos: [0.0, y, 20.0], ..Pose::default() }, now);
                if x.cl.driving.contains_key(&net) || x.cl.mine.values().any(|m| *m == net) {
                    x.cl.send_vehicle_move(net, Pose { pos: [2.0, y, 20.0], flags: F_VEHICLE, ..Pose::default() }, now);
                }
            }
        }
        let knows = |x: &Bot| x.cl.remotes.get(&net).and_then(|r| r.nodes.get(&NODE_FUEL)).and_then(|n| read_fuel(&n.1));
        // Who has it burns petrol and says so, looking once a second.
        let burning = (now >= go && now < go + FIRST_MS) || second.is_some_and(|t| now < t + THEN_MS);
        if burning {
            tank -= BURNS * now.saturating_sub(last.max(go)) as f32 / 1000.0;
        }
        last = now;
        let driver = usize::from(second.is_some());
        let mut say = |b: &mut Vec<Bot>, tank: f32| {
            if (tank - said).abs() >= 0.01 {
                said = tank;
                got.nodes += 1;
                b[driver].cl.set_node_after(net, NODE_FUEL, fuel(tank));
            }
        };
        if now >= said_at + 1_000 && (burning || now < go) {
            said_at = now;
            say(&mut b, tank);
        }
        // Who had it until now is sent it as anyone else's a moment after the hand-over.
        if burning && now > second.unwrap_or(go) + 500 + ping {
            if let Some(v) = knows(&b[1 - driver]) {
                got.apart = got.apart.max((v - tank).abs());
            } else {
                return Err("the other was never told how full it is".into());
            }
        }
        if !out && now >= go + FIRST_MS {
            out = true;
            say(&mut b, tank); // the look after the engine stopped
            let id = b[0].cl.id.unwrap_or(0);
            b[0].cl.request_seat(net, -1, false);
            b[0].cl.set_node(id, NODE_VEHICLE, vehicle(0, 0));
        }
        if out && !asked && now > go + FIRST_MS + 1_000 {
            asked = true;
            let id = b[1].cl.id.unwrap_or(0);
            // Its copy's tank is what it was told last: what it drives on with.
            got.start_off = knows(&b[1]).map_or(1.0, |v| (v - tank).abs());
            b[1].cl.request_seat(net, -1, true);
            b[1].cl.set_node(id, NODE_VEHICLE, vehicle(net, -1));
        }
        if asked && second.is_none() && b[1].cl.driving.contains_key(&net) {
            second = Some(now);
        }
        if let Some(t) = second {
            if now >= t + THEN_MS && late.is_none() {
                late = Some(now);
                say(&mut b, tank);
                b.push(bot("late"));
            }
        }
        if let (Some(t), Some(v)) = (late, b.get(2).and_then(knows)) {
            if now > t + 1_500 {
                got.late_off = (v - tank).abs();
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
pub fn run(server: SocketAddr, model: u64, ped: u64) -> i32 {
    let rounds: Vec<_> = [0u64, 40, 100, 200]
        .into_iter()
        .enumerate()
        .map(|(i, ping)| (ping, std::thread::spawn(move || round(i, ping, server, model, ped))))
        .collect();
    let mut bad = 0;
    for (ping, t) in rounds {
        let r = t.join().unwrap_or_else(|_| Err("the round stopped".into()));
        // A look a second, and the way there.
        let most = BURNS * (1.0 + ping as f32 / 1000.0 + 0.15);
        let ok = matches!(&r, Ok(g) if g.apart <= most && g.start_off < 0.001 && g.late_off < 0.001);
        bad += i32::from(!ok);
        match r {
            Ok(g) => println!(
                "fuel: ping {ping:>3} ms, burning {:.0} % a second: the other's copy was at most {:.1} % of a tank off; the next driver started {:.2} % off, one who joined later {:.2} %; {} messages in {} s{}",
                BURNS * 100.0, g.apart * 100.0, g.start_off * 100.0, g.late_off * 100.0, g.nodes, (FIRST_MS + THEN_MS) / 1000,
                if ok { "" } else { ": FAILED" }
            ),
            Err(e) => println!("fuel: ping {ping:>3} ms: FAILED: {e}"),
        }
    }
    println!("fuel: {}", if bad == 0 { "ok".into() } else { format!("{bad} rounds FAILED") });
    i32::from(bad != 0)
}

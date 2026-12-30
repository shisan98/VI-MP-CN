//! `--scenario objects`: a loose object of the map that a player knocks away (W6, X7), measured with bots over the
//! network, no game.
//!
//! Each round is a group of its own with its own ping: one knocks a cone 10 m away in 2 s, told ten times a second as
//! client/moved.h does; one stands near and, for half a second, says it moves the same cone elsewhere (their game has
//! it hit by the copy of the first one's car); an older game; and one that comes later.

use std::net::SocketAddr;
use std::time::{Duration, Instant};

use crate::ramtest::Bot;
use vimp_proto::blob::{self, Door, ObjMoved};
use vimp_proto::{appearance, Pose, NODE_APPEARANCE};

const KNOWS: u8 = blob::OBJECTS_TRUE_BROKEN | blob::OBJECTS_MOVES | blob::OBJECTS_DOORS;
const WAY_M: f32 = 10.0;
const WAY_MS: u64 = 2_000;

struct Group {
    bots: Vec<Bot>,
    y: f32,
    start: Instant,
    next_pose: u64,
    ped: u64,
}

impl Group {
    /// This group's cone as bot `b` has it: the other rounds' are told too, once at rest.
    fn has(&self, b: usize) -> Option<ObjMoved> {
        let home = self.cone(0.0, true).home;
        let of = |x: &(u8, Vec<u8>)| (x.0 == blob::KIND_OBJ_MOVED).then(|| blob::read_obj_moved(&x.1)).flatten();
        self.bots[b].cl.blobs.iter().rev().filter_map(of).find(|m| m.home == home)
    }
}

impl Group {
    fn ms(&self) -> u64 {
        self.start.elapsed().as_millis() as u64
    }

    fn pump(&mut self) {
        let now = self.ms();
        for b in &mut self.bots {
            b.pump(now);
        }
        if now >= self.next_pose {
            self.next_pose = now + 50;
            for (i, b) in self.bots.iter_mut().enumerate() {
                if let Some(id) = b.cl.id {
                    b.cl.send_move(id, Pose { pos: [5.0 * i as f32, self.y, 20.0], ..Pose::default() }, now);
                }
            }
        }
        std::thread::sleep(Duration::from_millis(4));
    }

    fn until(&mut self, what: &str, ok: impl Fn(&Group) -> bool) -> Result<u64, String> {
        let from = self.ms();
        while !ok(self) {
            if let Some(why) = self.bots.iter().find_map(|b| b.cl.refused.as_ref()) {
                return Err(format!("refused: {why}"));
            }
            if self.ms() > from + 10_000 {
                return Err(format!("{what}: not in 10 s"));
            }
            self.pump();
        }
        Ok(self.ms() - from)
    }

    fn add(&mut self, name: &str, server: SocketAddr, ping: u64, flags: u8) -> Result<(), String> {
        self.bots.push(Bot::new(name, server, ping / 2));
        self.until("welcome", |g| g.bots.last().is_some_and(|b| b.cl.id.is_some()))?;
        let ped = self.ped;
        let cl = &mut self.bots.last_mut().unwrap().cl;
        cl.set_node(cl.id.unwrap(), NODE_APPEARANCE, appearance(ped, 0));
        cl.send_blob(blob::KIND_HELLO_OBJECTS, &[flags]);
        self.until("the server's HELLO_OBJECTS", |g| g.bots.last().unwrap().cl.blobs.iter().any(|b| b.0 == blob::KIND_HELLO_OBJECTS))?;
        Ok(())
    }

    /// The door as bot `b` was told last.
    fn door(&self, b: usize) -> Option<Door> {
        self.bots[b].cl.blobs.iter().rev().find(|x| x.0 == blob::KIND_DOOR).and_then(|x| blob::read_door(&x.1))
    }

    fn cone(&self, dx: f32, rest: bool) -> ObjMoved {
        let home = [3.0, self.y + 3.0, 20.0];
        ObjMoved { model: 0xC0E, home, rest, pos: [home[0] + dx, home[1], home[2]], rot: [0.0, 0.1 * dx, 0.0] }
    }
}

/// How far behind the one near had it, when it was at rest there, and when the one who came later had it.
fn round(i: usize, ping: u64, server: SocketAddr, ped: u64) -> Result<(f32, u64, u64), String> {
    let mut g = Group { bots: Vec::new(), y: 200_000.0 + 1000.0 * i as f32, start: Instant::now(), next_pose: 0, ped };
    g.add(&format!("obj{i}mover"), server, ping, KNOWS)?;
    g.add(&format!("obj{i}near"), server, ping, KNOWS)?;
    g.add(&format!("obj{i}old"), server, ping, blob::OBJECTS_TRUE_BROKEN)?;
    if !g.bots[0].cl.blobs.iter().any(|b| b.0 == blob::KIND_HELLO_OBJECTS && b.1.first().is_some_and(|f| f & blob::OBJECTS_MOVES != 0)) {
        return Err("the server does not pass on moved objects".into());
    }
    let settle = g.ms() + 500;
    g.until("poses", |g| g.ms() > settle)?;

    let (from, mut next, mut next_other, mut worst) = (g.ms(), 0, 500 + ping, 0.0f32);
    loop {
        let t = g.ms() - from;
        if t >= WAY_MS {
            break;
        }
        let dx = WAY_M * t as f32 / WAY_MS as f32;
        if t >= next {
            next += 100;
            let m = g.cone(dx, false);
            g.bots[0].cl.send_blob(blob::KIND_OBJ_MOVED, &blob::obj_moved(&m));
        }
        if t >= next_other && t < 1_000 + ping {
            next_other += 100;
            let m = g.cone(-3.0, false);
            g.bots[1].cl.send_blob(blob::KIND_OBJ_MOVED, &blob::obj_moved(&m));
        }
        if let Some(m) = g.has(1) {
            if m.pos[0] < m.home[0] {
                return Err("the other's word was passed on".into());
            }
            worst = worst.max(g.cone(dx, false).pos[0] - m.pos[0]);
        }
        g.pump();
    }
    let end = g.cone(WAY_M, true);
    g.bots[0].cl.send_blob(blob::KIND_OBJ_MOVED, &blob::obj_moved(&end));
    let rest = g.until("its rest at the one near", |g| g.has(1) == Some(end))?;
    // W7: a door it leaves open; the one who comes later finds it so, and hears of it when it is shut.
    if !g.bots[0].cl.blobs.iter().any(|b| b.0 == blob::KIND_HELLO_OBJECTS && b.1.first().is_some_and(|f| f & blob::OBJECTS_DOORS != 0)) {
        return Err("the server does not pass on doors".into());
    }
    let mut door = Door { id: 0xD00_0000 + i as u64, pos: end.home, rest: true, ratio: 0.7 };
    g.bots[0].cl.send_blob(blob::KIND_DOOR, &blob::door(&door));
    g.until("the open door at the one near", |g| g.door(1) == Some(door))?;
    g.add(&format!("obj{i}late"), server, ping, KNOWS)?;
    g.until("the open door at the one who came later", |g| g.door(3) == Some(door))?;
    door.ratio = 0.0;
    g.bots[0].cl.send_blob(blob::KIND_DOOR, &blob::door(&door));
    g.until("the shut door at both", |g| g.door(1) == Some(door) && g.door(3) == Some(door))?;
    let late = g.until("its place at the one who came later", |g| g.has(3) == Some(end))?;
    if g.bots[2].cl.blobs.iter().any(|b| b.0 == blob::KIND_OBJ_MOVED || b.0 == blob::KIND_DOOR) {
        return Err("the older game was sent a message it does not know".into());
    }
    for b in &mut g.bots {
        let bye = b.cl.bye();
        let _ = b.sock.send_to(&bye, server);
    }
    Ok((worst, rest, late))
}

/// Runs the rounds at once; the exit code.
pub fn run(server: SocketAddr, ped: u64) -> i32 {
    let rounds: Vec<_> =
        [0u64, 40, 100, 200].into_iter().enumerate().map(|(i, ping)| (ping, std::thread::spawn(move || round(i, ping, server, ped)))).collect();
    let mut bad = 0;
    for (ping, t) in rounds {
        let r = t.join().unwrap_or_else(|_| Err("the round stopped".into()));
        // Told every 100 ms, at 5 m/s: 0.5 m, and what the way takes.
        let ok = matches!(r, Ok((worst, rest, _)) if worst < 1.0 + 0.0075 * ping as f32 && rest < 150 + 2 * ping);
        bad += i32::from(!ok);
        match r {
            Ok((worst, rest, late)) => println!(
                "objects: ping {ping:>3} ms: a cone knocked away at 5 m/s was {worst:.1} m behind at most in the other game and at rest in its place after {rest} ms; who came later had it {late} ms after the server's answer; another game's word meanwhile changed nothing{}",
                if ok { "" } else { ": FAILED" }
            ),
            Err(e) => println!("objects: ping {ping:>3} ms: FAILED: {e}"),
        }
    }
    println!("objects: {}", if bad == 0 { "ok".into() } else { format!("{bad} rounds FAILED") });
    i32::from(bad != 0)
}

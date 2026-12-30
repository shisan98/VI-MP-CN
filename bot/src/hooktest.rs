//! `--scenario hook --for <player> --car-model <a tow truck's>`: what a game shows of another player's tow truck with a
//! car on its hook (V13), with one game. The bot drives the truck in a circle near the player for `--drive` seconds
//! with a car behind it, nose up, then stands for 10 s, gets out and leaves both there for 60 s (take the wheel: the car must
//! stay on the hook), and says what the truck's next driver tells.

use std::net::SocketAddr;
use std::time::{Duration, Instant};

use crate::ramtest::Bot;
use crate::scenario;
use vimp_proto::{appearance, read_tow, tow, vehicle, Pose, ENTITY_VEHICLE, F_VEHICLE, NODE_APPEARANCE, NODE_TOW, NODE_VEHICLE, TOW_HOOK};

const HITCH_M: f32 = 7.0;
const RADIUS: f32 = 14.0;
/// The hooked car's nose, radians up.
const NOSE_UP: f32 = 0.2;
const TOWED: u64 = 0xAB8A_9425_D879_B1C4;

/// The truck's pose after `s` metres of the circle that starts at `c` heading north; `back`: that far behind it.
fn on_circle(c: [f32; 3], s: f32, back: f32, v: f32, pitch: f32) -> Pose {
    let a = (s - back) / RADIUS;
    Pose {
        pos: [c[0] - RADIUS + RADIUS * a.cos(), c[1] + RADIUS * a.sin(), c[2] + if pitch > 0.0 { 0.4 } else { 0.0 }],
        heading: a.rem_euclid(std::f32::consts::TAU),
        vel: [-v * a.sin(), v * a.cos(), 0.0],
        flags: F_VEHICLE,
        rot: [pitch, 0.0],
        spin: Some([0.0, 0.0, v / RADIUS]),
    }
}

pub fn run(server: SocketAddr, target: &str, truck_model: u64, ped: u64, speed: f32, drive_s: u64, wait_s: u64) -> i32 {
    let start = Instant::now();
    let say = |m: String| println!("hook: {:.1} s {m}", start.elapsed().as_secs_f32());
    let mut b = Bot::new("bothook", server, 0);
    let (mut next, mut c, mut cars, mut told) = (0u64, None::<[f32; 3]>, None::<(u16, u16, u64)>, None);
    let (mut claimed, mut driving, mut out, mut had) = (false, false, false, 0u64);
    loop {
        std::thread::sleep(Duration::from_millis(4));
        let now = start.elapsed().as_millis() as u64;
        b.pump(now);
        if let Some(why) = &b.cl.refused {
            say(format!("FAIL refused: {why}"));
            return 1;
        }
        let Some(me) = b.cl.id else { continue };
        let Some(c) = c else {
            if now > wait_s * 1000 {
                say(format!("FAIL no player named {target} in {wait_s} s"));
                return 1;
            }
            if let Some((_, p)) = scenario::find(&b.cl, target) {
                // The circle's nearest point is 8 m east of the player.
                c = Some([p.pos[0] + 8.0 + 2.0 * RADIUS, p.pos[1], p.pos[2]]);
                b.cl.set_node(me, NODE_APPEARANCE, appearance(ped, 0));
                b.cl.hello_vehicles();
            }
            continue;
        };
        if !claimed {
            claimed = true;
            b.cl.claim(1, ENTITY_VEHICLE);
            b.cl.claim(2, ENTITY_VEHICLE);
        }
        let Some((truck, car, t0)) = cars else {
            if let (Some(&t), Some(&r)) = (b.cl.mine.get(&1), b.cl.mine.get(&2)) {
                b.cl.set_node(t, NODE_APPEARANCE, appearance(truck_model, 0));
                b.cl.set_node(r, NODE_APPEARANCE, appearance(TOWED, 0));
                b.cl.set_node(t, NODE_TOW, tow(r, TOW_HOOK));
                b.cl.request_seat(t, -1, true);
                b.cl.set_node(me, NODE_VEHICLE, vehicle(t, -1));
                say(format!("truck {t} (0x{truck_model:016X}) with car {r} on its hook at {:.1} {:.1} {:.1}: stands 8 s", c[0], c[1], c[2]));
                cars = Some((t, r, now + 8_000));
            }
            continue;
        };
        let t = now.saturating_sub(t0);
        let moving = t > 0 && t < drive_s * 1000;
        if moving && !driving {
            driving = true;
            say(format!("drives {drive_s} s in a circle at {speed:.0} m/s"));
        }
        let s = speed * t.min(drive_s * 1000) as f32 / 1000.0;
        let v = if moving { speed } else { 0.0 };
        if now >= next {
            next = now + 50;
            let truck_at = on_circle(c, s, 0.0, v, 0.0);
            let stand = Pose { pos: [truck_at.pos[0] + 5.0, truck_at.pos[1], truck_at.pos[2]], ..Pose::default() };
            b.cl.send_move(me, if out { stand } else { truck_at }, now);
            for (n, back, pitch) in [(truck, 0.0, 0.0), (car, HITCH_M, NOSE_UP)] {
                // Ours until the server says it is another's.
                if b.cl.owners.get(&n).is_none_or(|o| o.0 == me) {
                    b.cl.send_vehicle_move(n, on_circle(c, s, back, v, pitch), now);
                }
            }
        }
        if !out && t > (drive_s + 10) * 1000 {
            out = true;
            b.cl.set_node(me, NODE_VEHICLE, vehicle(0, 0));
            b.cl.request_seat(truck, -1, false);
            let at = on_circle(c, s, 0.0, 0.0, 0.0).pos;
            say(format!("stood 10 s, out of it: take the wheel of truck {truck} at {:.1} {:.1} {:.1} within 60 s", at[0], at[1], at[2]));
        }
        let owner = |n: u16| b.cl.owners.get(&n).map_or(me, |o| o.0);
        let tows = b.cl.remotes.get(&truck).and_then(|e| e.nodes.get(&NODE_TOW)).and_then(|n| read_tow(&n.1));
        let line = (owner(truck), owner(car), tows);
        if told != Some(line) {
            told = Some(line);
            say(format!("truck {truck} is #{}'s, car {car} is #{}'s; its next driver says it tows {:?}", line.0, line.1, line.2));
        }
        if out && line.0 != me && line.1 == line.0 {
            had = had.max(now);
        }
        if t > (drive_s + 70) * 1000 {
            let bye = b.cl.bye();
            let _ = b.sock.send_to(&bye, server);
            println!("hook: done; {}", if had > 0 { "the next driver got truck and car" } else { "nobody took both" });
            return 0;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_car_is_behind_the_truck_and_both_face_the_way_they_go() {
        for s in [0.0, 10.0, 40.0, 200.0] {
            let (t, r) = (on_circle([0.0; 3], s, 0.0, 5.0, 0.0), on_circle([0.0; 3], s, HITCH_M, 5.0, NOSE_UP));
            let d = [t.pos[0] - r.pos[0], t.pos[1] - r.pos[1]];
            assert!((d[0].hypot(d[1]) - HITCH_M).abs() < 0.2);
            // Heading 0 is north, counter-clockwise.
            for p in [t, r] {
                let f = [-p.heading.sin(), p.heading.cos()];
                assert!((f[0] * p.vel[0] + f[1] * p.vel[1] - 5.0).abs() < 0.01);
                assert!(f[0] * d[0] + f[1] * d[1] > 0.8 * HITCH_M);
            }
        }
    }
}

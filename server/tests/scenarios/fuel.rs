//! D18: how full a car's tank is reaches everyone who sees it, who comes later and who drives it next.
use super::{at, Conditions, World};
use vimp_proto::{fuel, read_fuel, Pose, ENTITY_VEHICLE, F_VEHICLE, NODE_FUEL};

#[test]
fn the_next_driver_gets_the_petrol_that_was_left() {
    for seed in 1..=6 {
        let mut w = World::new(Conditions::bad(0.30), seed);
        let (a, b) = (w.add("A"), w.add("B"));
        for i in [a, b] {
            w.cl[i].hello_vehicles();
        }
        w.cl[a].claim(1, ENTITY_VEHICLE);
        let stand = |w: &mut World, car: Option<u16>, ms| {
            w.run(ms, |w| {
                for i in 0..w.cl.len() {
                    w.walk(i, at(1.0 + i as f32));
                    let Some(net) = car else { continue };
                    if w.cl[i].driving.contains_key(&net) || w.cl[i].mine.values().any(|n| *n == net) {
                        let now = w.now;
                        w.cl[i].send_vehicle_move(net, Pose { pos: [0.0; 3], flags: F_VEHICLE, ..Pose::default() }, now);
                    }
                }
            });
        };
        stand(&mut w, None, 3_000);
        let car = w.cl[a].mine[&1];
        w.cl[a].request_seat(car, -1, true);
        for left in [0.9, 0.7, 0.4] {
            w.cl[a].set_node(car, NODE_FUEL, fuel(left));
            stand(&mut w, Some(car), 1_000);
        }
        stand(&mut w, Some(car), 3_000);
        let has = |w: &World, i: usize| w.cl[i].remotes.get(&car).and_then(|r| r.nodes.get(&NODE_FUEL)).and_then(|n| read_fuel(&n.1));
        let near = |v: Option<f32>, want: f32| v.is_some_and(|v| (v - want).abs() < 0.0001);
        assert!(near(has(&w, b), 0.4), "seed {seed}: {:?}", has(&w, b));
        // Who joins now is told too.
        let late = w.add("Late");
        w.cl[late].hello_vehicles();
        stand(&mut w, Some(car), 4_000);
        assert!(near(has(&w, late), 0.4), "seed {seed}: {:?}", has(&w, late));
        // B drives it on; A, who had it, hears of it from B, and what A still says of it no longer counts.
        w.cl[a].request_seat(car, -1, false);
        stand(&mut w, Some(car), 3_000);
        w.cl[b].request_seat(car, -1, true);
        stand(&mut w, Some(car), 4_000);
        assert!(w.cl[b].driving.contains_key(&car), "seed {seed}: B drives it");
        w.cl[b].set_node_after(car, NODE_FUEL, fuel(0.3));
        w.cl[a].set_node(car, NODE_FUEL, fuel(1.0));
        stand(&mut w, Some(car), 3_000);
        assert!(near(has(&w, a), 0.3) && near(has(&w, late), 0.3), "seed {seed}: {:?} {:?}", has(&w, a), has(&w, late));
    }
}

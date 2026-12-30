//! V13: a trailer goes with the truck: no one who touches it gets it while the truck has a driver, and it passes to who
//! takes the wheel next.
use super::{at, Conditions, World};
use vimp_proto::{blob, read_tow, tow, Pose, ENTITY_VEHICLE, F_VEHICLE, NODE_TOW, TOW_HOOK, TOW_TRAILER};

#[test]
fn a_trailer_goes_with_who_drives_the_truck() {
    goes_with_the_truck(TOW_TRAILER);
}

/// The same for a car on a tow truck's hook: how it is held reaches the others too, and who comes later.
#[test]
fn a_car_on_the_hook_goes_with_who_drives_the_tow_truck() {
    goes_with_the_truck(TOW_HOOK);
}

fn goes_with_the_truck(how: u8) {
    for seed in 1..=6 {
        let mut w = World::new(Conditions::bad(0.30), seed);
        let (a, b, seer) = (w.add("A"), w.add("B"), w.add("Seer"));
        for i in [a, b, seer] {
            w.cl[i].hello_vehicles();
        }
        w.cl[a].claim(1, ENTITY_VEHICLE);
        w.cl[a].claim(2, ENTITY_VEHICLE);
        let car = |x: f32| Pose { pos: [x, 0.0, 0.0], flags: F_VEHICLE, ..Pose::default() };
        // Everyone stands by; who has the truck and the trailer keeps saying where they are.
        let stand = |w: &mut World, cars: Option<(u16, u16)>, ms| {
            w.run(ms, |w| {
                for i in 0..w.cl.len() {
                    w.walk(i, at(1.0 + i as f32));
                    for (net, x) in cars.iter().flat_map(|c| [(c.0, 0.0), (c.1, -8.0)]) {
                        if w.cl[i].driving.contains_key(&net) || w.cl[i].mine.values().any(|n| *n == net) {
                            let now = w.now;
                            w.cl[i].send_vehicle_move(net, car(x), now);
                        }
                    }
                }
            });
        };
        stand(&mut w, None, 3_000);
        let (truck, trailer) = (w.cl[a].mine[&1], w.cl[a].mine[&2]);
        let cars = Some((truck, trailer));
        stand(&mut w, cars, 1_000);
        w.cl[a].request_seat(truck, -1, true);
        w.cl[a].set_node(truck, NODE_TOW, tow(trailer, how));
        stand(&mut w, cars, 4_000);
        // B walks into the trailer: it stays A's.
        w.cl[b].send_blob(blob::KIND_PUSH, &blob::push(trailer));
        stand(&mut w, cars, 3_000);
        assert!(!w.cl[b].driving.contains_key(&trailer), "seed {seed}: taken off the hitch");
        let says = |w: &World, i: usize| w.cl[i].remotes[&truck].nodes.get(&NODE_TOW).and_then(|n| read_tow(&n.1));
        assert_eq!((says(&w, b), says(&w, seer)), (Some((trailer, how)), Some((trailer, how))), "seed {seed}");
        // A gets out, B takes the wheel and asks for the trailer once a second, as tow.h does.
        w.cl[a].request_seat(truck, -1, false);
        stand(&mut w, cars, 3_000);
        w.cl[b].request_seat(truck, -1, true);
        for _ in 0..6 {
            stand(&mut w, cars, 1_000);
            if !w.cl[b].driving.contains_key(&trailer) {
                w.cl[b].send_blob(blob::KIND_PUSH, &blob::push(trailer));
            }
        }
        assert!(w.cl[b].driving.contains_key(&truck) && w.cl[b].driving.contains_key(&trailer), "seed {seed}: B has both");
        assert_eq!(says(&w, seer), Some((trailer, how)), "seed {seed}: and it still tows it");
        w.cl[b].set_node_after(truck, NODE_TOW, tow(0, TOW_TRAILER));
        stand(&mut w, cars, 2_000);
        assert_eq!(says(&w, seer), Some((0, TOW_TRAILER)), "seed {seed}: unhooked by its new driver");
    }
}

//! F17, X6: a player who stands on a moving vehicle says on which and where (NODE_RIDE); the server passes it on.
use super::{at, Conditions, World};
use vimp_proto::{ride, read_ride, ENTITY_VEHICLE, NODE_RIDE};

#[test]
fn where_a_player_rides_reaches_everyone_and_who_comes_later() {
    for seed in 1..=6 {
        let mut w = World::new(Conditions::bad(0.30), seed);
        let (driver, rider, seer) = (w.add("Driver"), w.add("Rider"), w.add("Seer"));
        w.cl[driver].claim(1, ENTITY_VEHICLE);
        let stand = |w: &mut World, ms| {
            w.run(ms, |w| {
                for i in 0..w.cl.len() {
                    w.walk(i, at(5.0 * i as f32));
                }
            });
        };
        stand(&mut w, 3_000);
        let (car, id) = (w.cl[driver].mine[&1], w.id(rider));
        let there = |w: &World, i: usize| w.cl[i].remotes[&id].nodes.get(&NODE_RIDE).and_then(|n| read_ride(&n.1));
        assert_eq!(there(&w, seer), None);
        // It walks along the bed: the last spot is the one that stays, whatever is lost.
        for i in 0..=10 {
            w.cl[rider].set_node(id, NODE_RIDE, ride(car, [0.0, -2.0 + 0.1 * i as f32, 1.2], 0.5));
            stand(&mut w, 200);
        }
        stand(&mut w, 3_000);
        let last = Some((car, [0.0, -2.0 + 0.1 * 10.0, 1.2], 0.5));
        let late = w.add("Late");
        stand(&mut w, 3_000);
        assert_eq!((there(&w, driver), there(&w, seer), there(&w, late)), (last, last, last), "seed {seed}");
        w.cl[rider].set_node(id, NODE_RIDE, ride(0, [0.0; 3], 0.0));
        stand(&mut w, 3_000);
        let off = Some((0, [0.0; 3], 0.0));
        assert_eq!((there(&w, seer), there(&w, late)), (off, off), "seed {seed}: off it");
    }
}

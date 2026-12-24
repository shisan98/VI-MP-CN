//! A script deletes a vehicle (DeleteEntity): away for who sees it and for its owner, whose later poses bring nothing back.
use super::{at, Conditions, World};
use vimp_proto::{appearance, ENTITY_VEHICLE, NODE_APPEARANCE};

#[test]
fn a_vehicle_a_script_deletes_is_gone_for_all() {
    for seed in 1..=8 {
        let mut w = World::new(Conditions::bad(0.30), seed);
        let (a, b) = (w.add("A"), w.add("B"));
        w.cl[a].hello_vehicles();
        w.cl[b].hello_vehicles();
        for local in [1, 2] {
            w.cl[a].claim(local, ENTITY_VEHICLE);
        }
        let drive = |w: &mut World, cars: &[u16], ms| {
            w.run(ms, |w| {
                (0..2).for_each(|i| w.walk(i, at(1.0 + i as f32)));
                let l = w.local(a);
                cars.iter().for_each(|&c| w.cl[a].send_vehicle_move(c, at(5.0), l));
            })
        };
        drive(&mut w, &[], 2_000);
        let cars = [w.cl[a].mine[&1], w.cl[a].mine[&2]];
        cars.iter().for_each(|&c| w.cl[a].set_node(c, NODE_APPEARANCE, appearance(1, 0)));
        drive(&mut w, &cars, 3_000);
        assert!(cars.iter().all(|c| w.cl[b].remotes.contains_key(c)), "seed {seed}");
        let generation = w.core.entity_view(cars[0]).unwrap().generation;
        let player = w.id(a);
        assert!(!w.core.delete_entity(cars[0], generation + 1), "another one has its number");
        assert!(!w.core.delete_entity(player, w.core.entity_view(player).unwrap().generation), "a player");
        w.core.take_script_in();
        assert!(w.core.delete_entity(cars[0], generation));
        let gone: Vec<_> = w.core.take_script_in().into_iter().filter_map(|i| match i {
            vimp_server::ScriptIn::EntityRemoved { net, reason, .. } => Some((net, reason)),
            _ => None,
        }).collect();
        assert_eq!(gone, vec![(cars[0], "deleted")], "the scripts hear why");
        assert!(!w.core.delete_entity(cars[0], generation), "gone already");
        drive(&mut w, &cars, 4_000);  // its game goes on sending it, as an older one does
        assert!(!w.cl[b].remotes.contains_key(&cars[0]) && w.cl[b].remotes.contains_key(&cars[1]), "seed {seed}");
        assert_eq!(w.cl[a].mine.values().copied().collect::<Vec<_>>(), [cars[1]], "seed {seed}: its owner is told");
        assert!(w.core.entity_view(cars[0]).is_none());
    }
}

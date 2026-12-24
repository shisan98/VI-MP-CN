//! I5: a player who watches another (VimpSpectate) is shown what is around them, however far, and keeps their own place.
use super::{at, Conditions, World};
use vimp_proto::blob::{self, Prop};
use vimp_proto::Pose;

#[test]
fn who_watches_a_player_far_away_sees_what_is_around_them() {
    for (seed, grid_min) in [(1, 0), (2, 1), (3, 0), (4, 1)] {
        let mut w = World::new(Conditions::bad(0.30), seed);
        if grid_min == 1 {
            w.core.grid_min = 1; // as with many entities
        }
        let (admin, friend, star, near_star) = (w.add("Admin"), w.add("Friend"), w.add("Star"), w.add("NearStar"));
        let place = [0.0, 10.0, 5_000.0, 5_020.0];
        let stand = |w: &mut World, ms| {
            w.run(ms, |w| {
                for i in 0..w.cl.len() {
                    let moving = if i == 2 { 5.0 * (w.now % 10_000) as f32 / 1000.0 } else { 0.0 };
                    w.walk(i, Pose { pos: [place[i] + moving, 0.0, 0.0], ..at(0.0) });
                }
            });
        };
        for i in 0..4 {
            w.cl[i].send_blob(blob::KIND_HELLO_PROPS, &[]);
        }
        stand(&mut w, 3_000);
        let ids: Vec<u16> = (0..4).map(|i| w.id(i)).collect();
        let sees = |w: &World, i: usize, j: usize| w.cl[i].remotes.contains_key(&ids[j]);
        let prop = Prop { id: 1, flags: 0, model: 0xABC, pos: [5_010.0, 0.0, 0.0], rot: [0.0; 3], held: None };
        w.cl[near_star].send_blob(blob::KIND_PROP_SET, &blob::prop_set(&prop));
        stand(&mut w, 2_000);
        let props = |w: &World, kind: u8| w.cl[0].blobs.iter().filter(|b| b.0 == kind).count();
        assert!(sees(&w, admin, friend) && !sees(&w, admin, star) && props(&w, blob::KIND_PROP_SET) == 0, "seed {seed}");
        assert!(!w.core.spectate(ids[admin], Some(ids[admin])) && !w.core.spectate(ids[admin], Some(999)) && !w.core.spectate(999, None));

        assert!(w.core.spectate(ids[admin], Some(ids[star])));
        stand(&mut w, 3_000);
        assert!(sees(&w, admin, star) && sees(&w, admin, near_star), "seed {seed}: what is around them");
        assert!(sees(&w, admin, friend), "seed {seed}: and their own place");
        assert_eq!(props(&w, blob::KIND_PROP_SET), 1, "seed {seed}");
        assert!(!sees(&w, star, admin), "seed {seed}: who is watched is not shown them");
        // At full rate, not the few poses a second of someone 5 km away.
        let t = |w: &World, i: usize| w.cl[i].remotes[&ids[star]].timeline.last_t().unwrap();
        let mut last = [t(&w, admin), t(&w, near_star)];
        let mut poses = [0; 2];
        for _ in 0..1_000 {
            stand(&mut w, 10);
            for (k, i) in [admin, near_star].into_iter().enumerate() {
                if t(&w, i) != last[k] {
                    last[k] = t(&w, i);
                    poses[k] += 1;
                }
            }
        }
        println!("seed {seed}: in 10 s the watcher got {} new poses, one who stands there {}", poses[0], poses[1]);
        assert!(poses[0] * 10 >= poses[1] * 8, "seed {seed}: {poses:?}");
        // Another routing bucket is another world.
        w.core.set_player_routing_bucket(ids[star], 5);
        stand(&mut w, 2_000);
        assert!(!sees(&w, admin, star), "seed {seed}");
        w.core.set_player_routing_bucket(ids[star], 0);
        stand(&mut w, 2_000);
        assert!(sees(&w, admin, star), "seed {seed}");

        assert!(w.core.spectate(ids[admin], None));
        stand(&mut w, 3_000);
        assert!(!sees(&w, admin, star) && !sees(&w, admin, near_star) && sees(&w, admin, friend), "seed {seed}: as before");
        // The one they watch leaves: it ends by itself.
        w.core.spectate(ids[admin], Some(ids[star]));
        w.core.kick(ids[star], "bye");
        w.dead[star] = true;
        stand(&mut w, 1_000);
        assert_eq!(w.core.spectated(ids[admin]), None, "seed {seed}");
        stand(&mut w, 2_000);
        assert!(!sees(&w, admin, near_star), "seed {seed}");
    }
}

//! K7: the game's trains: everyone near gets those of the lowest id, over a bad network.
use super::{at, Conditions, World};
use vimp_proto::blob::{self, Train};

fn train(x: f32) -> Train {
    Train { slot: 2, model: 0x0102_0304_0506_0708, cars: 4, pos: [x, 0.0, 0.0], heading: 1.0, speed: 12.0 }
}

/// Whose trains client `i` has been told in the last messages, newest first.
fn told(w: &World, i: usize) -> Vec<(u16, f32)> {
    let b = w.cl[i].blobs.iter().rev().filter(|b| b.0 == blob::KIND_TRAINS);
    b.map(|b| (u16::from_le_bytes([b.1[0], b.1[1]]), blob::read_trains(&b.1[2..]).unwrap().1[0].pos[0])).collect()
}

#[test]
fn everyone_near_gets_the_trains_of_the_lowest_id() {
    for seed in 1..=6 {
        let mut w = World::new(Conditions::bad(0.30), seed);
        w.core.cfg.worldsync = true;
        let i: Vec<usize> = ["A", "B", "C", "Far", "Old"].iter().map(|n| w.add(n)).collect();
        for k in 0..4 {
            w.cl[i[k]].send_blob(blob::KIND_HELLO_TRAINS, &[]);
        }
        // B is near A, C near B only: C gets B's, and B's game has put its own where A's are.
        let mut xs = [0.0, 1000.0, 2200.0, 20_000.0, 10.0];
        let go = |w: &mut World, xs: [f32; 5], ms: u64| {
            for c in &mut w.cl {
                c.blobs.retain(|b| b.0 != blob::KIND_TRAINS);
            }
            let mut next = 0;
            w.run(ms, |w| {
                let tell = w.now >= next;
                for (k, x) in xs.iter().enumerate() {
                    w.walk(k, at(*x));
                    if tell && k < 4 {
                        w.cl[k].send_blob(blob::KIND_TRAINS, &blob::trains(1, &[train(k as f32)]));
                    }
                }
                if tell {
                    next = w.now + 250;
                }
            });
        };
        go(&mut w, xs, 3_000);
        go(&mut w, xs, 3_000);
        let ids: Vec<u16> = i.iter().map(|k| w.id(*k)).collect();
        assert!(ids.windows(2).all(|p| p[0] < p[1]), "{ids:?}");
        assert!(w.cl[i[0]].blobs.iter().any(|b| b.0 == blob::KIND_HELLO_TRAINS), "seed {seed}: the server says so");
        assert!(told(&w, i[0]).is_empty() && told(&w, i[3]).is_empty() && told(&w, i[4]).is_empty(), "seed {seed}");
        assert_eq!((told(&w, i[1])[0], told(&w, i[2])[0]), ((ids[0], 0.0), (ids[1], 1.0)), "seed {seed}");
        assert!(told(&w, i[1]).len() >= 8, "seed {seed}: {}", told(&w, i[1]).len());
        // C comes to A too, and B goes to another routing bucket.
        xs[2] = 300.0;
        w.core.set_player_routing_bucket(ids[1], 7);
        go(&mut w, xs, 4_000);
        go(&mut w, xs, 2_000);
        assert!(told(&w, i[1]).is_empty() && told(&w, i[2]).iter().all(|t| t.0 == ids[0]), "seed {seed}");
        // A leaves: C's are its own game's.
        w.dead[i[0]] = true;
        w.core.drop_player(ids[0], "gone");
        go(&mut w, xs, 1_000);
        go(&mut w, xs, 2_000);
        assert!(told(&w, i[2]).is_empty(), "seed {seed}");
    }
}

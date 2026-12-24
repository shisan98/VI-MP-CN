//! C17: a stun gun that took no health is told as a HIT of 1 with its hash: it comes once, with its weapon, to its victim.
use super::{at, Conditions, World};
use vimp_proto::blob::{self, hit, read_hurt};

#[test]
fn a_stun_reaches_its_victim_once_and_no_one_else() {
    let gun = 0x1234_5678u64;
    for seed in 1..=6 {
        let mut w = World::new(Conditions::bad(0.30), seed);
        let (shooter, victim, seer) = (w.add("Shooter"), w.add("Victim"), w.add("Seer"));
        for i in [shooter, victim, seer] {
            w.cl[i].send_blob(blob::KIND_HELLO_COMBAT, &[]);
        }
        let stand = |w: &mut World, ms| {
            w.run(ms, |w| {
                for i in 0..w.cl.len() {
                    w.walk(i, at(5.0 * i as f32));
                }
            });
        };
        stand(&mut w, 3_000);
        let (from, to) = (w.id(shooter), w.id(victim));
        w.cl[shooter].send_blob(blob::KIND_HIT, &hit(to, 1, gun));
        stand(&mut w, 4_000);
        let hurts = |w: &World, i: usize| -> Vec<_> { w.cl[i].blobs.iter().filter(|b| b.0 == blob::KIND_HURT).map(|b| read_hurt(&b.1)).collect() };
        assert_eq!(hurts(&w, victim), [Some((from, 1, gun))], "seed {seed}");
        assert!(hurts(&w, seer).is_empty() && hurts(&w, shooter).is_empty(), "seed {seed}");
    }
}

//! X8: who is told of an explosion is told whether it may harm them, as a hit of the same player would.
use super::{at, Conditions, World};
use vimp_proto::blob;
use vimp_proto::{explosion, read_explosion, EVENT_EXPLOSION, EXPLOSION_HARMS};

/// The flags `i` was told with, one for each explosion.
fn told(w: &World, i: usize) -> Vec<u8> {
    w.cl[i].events.iter().filter(|e| e.2 == EVENT_EXPLOSION).filter_map(|e| read_explosion(&e.3)).map(|e| e.2).collect()
}

fn stand(w: &mut World, ms: u64) {
    w.run(ms, |w| {
        for i in 0..w.cl.len() {
            w.walk(i, at(5.0 * i as f32));
        }
    });
}

#[test]
fn an_explosion_says_whom_it_may_harm() {
    for seed in 1..=4 {
        let mut w = World::new(Conditions::bad(0.30), seed);
        let (thrower, active, passive) = (w.add("Thrower"), w.add("Active"), w.add("Passive"));
        w.core.pvp.rule = vimp_server::pvp::Rule::On;
        stand(&mut w, 2_000);
        let (id, quiet) = (w.id(thrower), w.id(passive));
        w.core.pvp_command(quiet, "/passive");
        let boom = |w: &mut World, x: f32, flags: u8| {
            let l = w.local(thrower);
            w.cl[thrower].event(id, EVENT_EXPLOSION, explosion([x, 0.0, 0.0], 0, flags), l);
            stand(w, 3_000);
        };
        boom(&mut w, 10.0, 1);
        assert_eq!((told(&w, active), told(&w, passive)), (vec![1 | EXPLOSION_HARMS], vec![1]), "seed {seed}");
        // It is not the game's to say.
        boom(&mut w, 30.0, EXPLOSION_HARMS);
        assert_eq!((told(&w, active)[1], told(&w, passive)[1]), (EXPLOSION_HARMS, 0), "seed {seed}");
        // Scripts judge each hit: the server cannot say it may.
        w.core.damage_judged = true;
        boom(&mut w, 50.0, 0);
        assert_eq!(told(&w, active)[2], 0, "seed {seed}");
        w.core.damage_judged = false;
        w.core.pvp.rule = vimp_server::pvp::Rule::Off;
        boom(&mut w, 70.0, 0);
        assert_eq!(told(&w, active)[3], 0, "seed {seed}: PvP off");
    }
}

/// The client throws its player when the HURT comes after the explosion (client/blast.h): never the other way round.
#[test]
fn the_hurt_of_an_explosion_comes_after_it() {
    for seed in 1..=12 {
        let mut w = World::new(Conditions::bad(0.30), seed);
        let (thrower, hit) = (w.add("Thrower"), w.add("Hit"));
        w.core.pvp.rule = vimp_server::pvp::Rule::On;
        for i in 0..2 {
            w.cl[i].send_blob(blob::KIND_HELLO_COMBAT, &[]);
        }
        stand(&mut w, 2_000);
        let (id, to, l) = (w.id(thrower), w.id(hit), w.local(thrower));
        w.cl[thrower].event(id, EVENT_EXPLOSION, explosion([4.0, 0.0, 0.0], 0, 0), l);
        stand(&mut w, 200);
        w.cl[thrower].send_blob(blob::KIND_HIT, &blob::hit(to, 60, 1));
        let (mut boom, mut hurt) = (None, None);
        let start = w.now;
        while w.now < start + 4_000 {
            stand(&mut w, 10);
            if boom.is_none() && !told(&w, hit).is_empty() {
                boom = Some(w.now);
            }
            if hurt.is_none() && w.cl[hit].blobs.iter().any(|b| b.0 == blob::KIND_HURT) {
                hurt = Some(w.now);
            }
        }
        let (boom, hurt) = (boom.expect("told"), hurt.expect("hurt"));
        println!("seed {seed}: the hurt came {} ms after the explosion", hurt - boom);
        assert!(boom <= hurt && hurt - boom < 1_000, "seed {seed}: {boom} {hurt}");
    }
}

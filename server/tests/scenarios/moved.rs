//! W6, X7: a loose object of the map that a player moves, through the server over a bad network.
use super::{at, Conditions, World};
use vimp_proto::blob::{self, ObjMoved};
use vimp_proto::client::Client;

const KNOWS: u8 = blob::OBJECTS_TRUE_BROKEN | blob::OBJECTS_MOVES;

fn cone(x: f32, rest: bool) -> ObjMoved {
    ObjMoved { model: 0xC0E, home: [5.0, 0.0, 0.0], rest, pos: [x, 0.0, 0.0], rot: [0.0, 1.5, 0.0] }
}

/// The cone as client `c` has it: what it was told last, None once they were all put back.
fn has(c: &Client) -> Option<ObjMoved> {
    c.blobs.iter().rev().find(|b| b.0 == blob::KIND_OBJ_MOVED).and_then(|b| blob::read_obj_moved(&b.1))
}

fn stand(w: &mut World, xs: &[f32], ms: u64) {
    w.run(ms, |w| {
        for (i, x) in xs.iter().enumerate() {
            w.walk(i, at(*x));
        }
    });
}

fn join(w: &mut World, name: &str, flags: u8) -> usize {
    let i = w.add(name);
    w.cl[i].send_blob(blob::KIND_HELLO_OBJECTS, &[flags]);
    i
}

#[test]
fn an_object_a_player_moves_is_there_for_everyone() {
    for seed in 1..=6 {
        let mut w = World::new(Conditions::bad(0.30), seed);
        let a = join(&mut w, "Mover", KNOWS);
        let b = join(&mut w, "Near", KNOWS);
        let far = join(&mut w, "Far", KNOWS);
        let old = join(&mut w, "Old", blob::OBJECTS_TRUE_BROKEN);
        let mut xs = vec![0.0, 10.0, 5_000.0, 10.0];
        stand(&mut w, &xs, 3_000);
        w.cl[a].send_blob(blob::KIND_OBJ_MOVED, &blob::obj_moved(&cone(6.0, false)));
        stand(&mut w, &xs, 1_000);
        // B's game has it moving too, by its own doing: A's word holds.
        w.cl[a].send_blob(blob::KIND_OBJ_MOVED, &blob::obj_moved(&cone(7.0, false)));
        w.cl[b].send_blob(blob::KIND_OBJ_MOVED, &blob::obj_moved(&cone(2.0, false)));
        stand(&mut w, &xs, 300);
        w.cl[a].send_blob(blob::KIND_OBJ_MOVED, &blob::obj_moved(&cone(8.0, true)));
        stand(&mut w, &xs, 3_000);
        assert_eq!((has(&w.cl[b]), has(&w.cl[far])), (Some(cone(8.0, true)), Some(cone(8.0, true))), "seed {seed}");
        assert!(!w.cl[old].blobs.iter().any(|x| x.0 == blob::KIND_OBJ_MOVED), "seed {seed}: an older game is not told");
        assert!(!w.cl[far].blobs.iter().any(|x| x.0 == blob::KIND_OBJ_MOVED && !blob::read_obj_moved(&x.1).unwrap().rest), "seed {seed}: from afar only its end");
        let late = join(&mut w, "Late", KNOWS);
        xs.push(10.0);
        stand(&mut w, &xs, 3_000);
        assert_eq!(has(&w.cl[late]), Some(cone(8.0, true)), "seed {seed}: who comes later");
        // Another routing bucket is another world, with its own.
        let idb = w.id(b);
        w.core.set_player_routing_bucket(idb, 7);
        stand(&mut w, &xs, 2_000);
        assert_eq!(has(&w.cl[b]), None, "seed {seed}: put back");
        w.core.set_player_routing_bucket(idb, 0);
        stand(&mut w, &xs, 2_000);
        assert_eq!(has(&w.cl[b]), Some(cone(8.0, true)), "seed {seed}: and as it is here");
        // Its mover leaves in the middle of it.
        w.cl[a].send_blob(blob::KIND_OBJ_MOVED, &blob::obj_moved(&cone(9.0, false)));
        stand(&mut w, &xs, 1_000);
        let ida = w.id(a);
        w.core.kick(ida, "bye");
        w.dead[a] = true;
        stand(&mut w, &xs, 2_000);
        assert_eq!(has(&w.cl[b]), Some(cone(9.0, true)), "seed {seed}: it rests where it was");
    }
}

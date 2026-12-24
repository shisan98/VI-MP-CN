//! L9: an animation a resource plays on its player reaches who sees them and who comes later, and its end does too.
use super::{at, Conditions, World};
use vimp_proto::{emote, read_emote, NODE_EMOTE};

#[test]
fn an_emote_and_its_end_reach_everyone() {
    for seed in 1..=6 {
        let mut w = World::new(Conditions::bad(0.30), seed);
        let (a, b) = (w.add("A"), w.add("B"));
        let stand = |w: &mut World, ms| w.run(ms, |w| (0..w.cl.len()).for_each(|i| w.walk(i, at(1.0 + i as f32))));
        stand(&mut w, 3_000);
        let id = w.cl[a].id.unwrap();
        let sees = |w: &World, i: usize| w.cl[i].remotes[&id].nodes.get(&NODE_EMOTE).map(|n| read_emote(&n.1));
        let dance = (0x1234, 0x5678, 3_000, 0);
        w.cl[a].set_node(id, NODE_EMOTE, emote(Some(dance)));
        stand(&mut w, 2_000);
        assert_eq!(sees(&w, b), Some(Some(dance)), "seed {seed}");
        let late = w.add("Late");
        stand(&mut w, 4_000);
        assert_eq!(sees(&w, late), Some(Some(dance)), "seed {seed}: who comes later");
        w.cl[a].set_node(id, NODE_EMOTE, emote(None));
        stand(&mut w, 2_000);
        assert_eq!((sees(&w, b), sees(&w, late)), (Some(None), Some(None)), "seed {seed}: over");
    }
}

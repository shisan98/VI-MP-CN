//! --copy-look <player>: the bots dress as that player does, model and clothes. The first wears what the player wears
//! now, the second what they wore before that, and so on: change your look a few times and see them all side by side.
//! What travels is what the player's own game sent, so a bot's copy shows how the others see that player.
use std::collections::BTreeMap;

use vimp_proto::{client::Client, NODE_APPEARANCE, NODE_OUTFIT, NODE_OUTFIT_REF};

/// The nodes that make a look: the model, the three parts of the clothes and the outfit assets.
const NODES: [u8; 5] = [NODE_APPEARANCE, NODE_OUTFIT, NODE_OUTFIT + 1, NODE_OUTFIT + 2, NODE_OUTFIT_REF];
/// The model comes first and its clothes about a second later: a look is taken once it has not changed for this long.
const SETTLE_MS: u64 = 2500;

type Look = BTreeMap<u8, Vec<u8>>;

#[derive(Default)]
pub struct Looks {
    /// The newest first.
    seen: Vec<Look>,
    pending: Look,
    since: u64,
}

impl Looks {
    /// What the player's nodes are now. True when a look was taken.
    pub fn watch(&mut self, nodes: &BTreeMap<u8, (u16, Vec<u8>)>, keep: usize, now: u64) -> bool {
        let look: Look = NODES.iter().filter_map(|n| Some((*n, nodes.get(n)?.1.clone()))).collect();
        if look != self.pending {
            self.pending = look;
            self.since = now;
            return false;
        }
        if !look.contains_key(&NODE_APPEARANCE) || now.saturating_sub(self.since) < SETTLE_MS || self.seen.first() == Some(&look) {
            return false;
        }
        self.seen.insert(0, look);
        self.seen.truncate(keep.max(1));
        true
    }

    /// Bot `i` puts on its look; a bot past the looks seen so far wears the oldest. `net`: the bot's own id.
    pub fn wear(&self, cl: &mut Client, net: u16, i: usize) {
        let Some(look) = self.seen.get(i).or(self.seen.last()) else { return };
        for (node, data) in look {
            cl.set_node(net, *node, data.clone());
        }
    }

    pub fn len(&self) -> usize {
        self.seen.len()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn nodes(model: u8, clothes: Option<u8>) -> BTreeMap<u8, (u16, Vec<u8>)> {
        let mut n = BTreeMap::from([(NODE_APPEARANCE, (1, vec![model])), (99, (1, vec![7]))]);
        if let Some(c) = clothes {
            n.insert(NODE_OUTFIT, (1, vec![c]));
        }
        n
    }

    #[test]
    fn a_look_is_taken_whole_and_the_old_ones_stay() {
        let mut l = Looks::default();
        assert!(!l.watch(&nodes(1, None), 2, 0));
        assert!(!l.watch(&nodes(1, Some(1)), 2, 1000), "the clothes come after the model");
        assert!(!l.watch(&nodes(1, Some(1)), 2, 3000), "not settled yet");
        assert!(l.watch(&nodes(1, Some(1)), 2, 3500));
        assert!(!l.watch(&nodes(1, Some(1)), 2, 9000), "the same look is not taken twice");
        assert_eq!(l.seen[0], Look::from([(NODE_APPEARANCE, vec![1]), (NODE_OUTFIT, vec![1])]), "nothing but the look");
        for (m, at) in [(2, 10_000), (3, 20_000)] {
            l.watch(&nodes(m, Some(m)), 2, at);
            assert!(l.watch(&nodes(m, Some(m)), 2, at + SETTLE_MS));
        }
        assert_eq!(l.seen.iter().map(|s| s[&NODE_APPEARANCE][0]).collect::<Vec<_>>(), [3, 2], "the newest first, no more than asked");
    }
}

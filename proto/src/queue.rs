//! The items waiting for their first transmission on a reliable, ordered channel.
//!
//! The queue is first in, first out, with one exception: a `Node` item is the versioned state of a part of an entity,
//! so when a newer version arrives while an older one still waits, it takes over the waiting one's place. An item
//! that changes the entity itself is a barrier: no state queued after it may move ahead of it.
//!
//! Waiting tickets are always consecutive, which turns a ticket into a position with one subtraction. The two lookup
//! tables hold tickets of waiting items only, so they never outgrow the queue.

use std::collections::{HashMap, VecDeque};

use crate::{newer16, Item};

/// Room for this many items is kept when the queue drains; anything beyond it, left by a burst, is given back.
const IDLE_CAPACITY: usize = 1024;

/// Items not sent yet, oldest first, with superseded state already dropped.
#[derive(Debug, Default)]
pub(crate) struct SendQueue {
    waiting: VecDeque<Item>,
    /// Ticket of the last item popped (0 before the first); the front item holds the next one.
    last_popped: u32,
    /// Ticket of the most recently queued waiting `Node` of each entity and node.
    latest_node: HashMap<(u16, u8), u32>,
    /// Ticket of the most recently queued waiting change of each entity.
    latest_change: HashMap<u16, u32>,
}

impl SendQueue {
    /// Queues `item`. Returns its ticket, and whether it took the place of an older version that was waiting.
    pub(crate) fn push(&mut self, item: Item) -> (u32, bool) {
        if let Some(ticket) = self.replaceable_by(&item) {
            let position = self.position(ticket);
            self.waiting[position] = item;
            return (ticket, true);
        }

        // The cast wraps just as tickets do.
        let ticket = self.last_popped.wrapping_add(self.waiting.len() as u32).wrapping_add(1);
        if let Item::Node { net, node, .. } = item {
            self.latest_node.insert((net, node), ticket);
        } else if let Some(net) = changed_entity(&item) {
            self.latest_change.insert(net, ticket);
        }
        self.waiting.push_back(item);
        (ticket, false)
    }

    /// Takes out the oldest item.
    pub(crate) fn pop(&mut self) -> Option<Item> {
        let item = self.waiting.pop_front()?;
        self.last_popped = self.last_popped.wrapping_add(1);

        // Forget the item, unless the table already points at a later one.
        let ticket = self.last_popped;
        if let Item::Node { net, node, .. } = item {
            if self.latest_node.get(&(net, node)) == Some(&ticket) {
                self.latest_node.remove(&(net, node));
            }
        } else if let Some(net) = changed_entity(&item) {
            if self.latest_change.get(&net) == Some(&ticket) {
                self.latest_change.remove(&net);
            }
        }

        if self.waiting.is_empty() {
            self.release_excess();
        }
        Some(item)
    }

    /// The most recently queued state still waiting for this node of this entity.
    pub(crate) fn newest(&self, net: u16, node: u8) -> Option<&Item> {
        let ticket = *self.latest_node.get(&(net, node))?;
        self.waiting.get(self.position(ticket))
    }

    /// Everything waiting, oldest first. Only the data of an item may be changed.
    pub(crate) fn iter_mut(&mut self) -> impl Iterator<Item = &mut Item> {
        self.waiting.iter_mut()
    }

    /// How many items wait.
    pub(crate) fn len(&self) -> usize {
        self.waiting.len()
    }

    /// Whether nothing waits.
    pub(crate) fn is_empty(&self) -> bool {
        self.waiting.is_empty()
    }

    /// The ticket of the waiting item that `item` makes worthless, if it may take its place.
    fn replaceable_by(&self, item: &Item) -> Option<u32> {
        let Item::Node { net, node, version, .. } = item else { return None };
        let ticket = *self.latest_node.get(&(*net, *node))?;
        let position = self.position(ticket);
        let Item::Node { version: queued, .. } = self.waiting.get(position)? else { return None };
        let changed_since = self.latest_change.get(net).is_some_and(|&change| self.position(change) > position);
        (newer16(*version, *queued) && !changed_since).then_some(ticket)
    }

    /// Where the item holding `ticket` stands, counted from the front. Only meaningful for a waiting item.
    fn position(&self, ticket: u32) -> usize {
        ticket.wrapping_sub(self.last_popped).wrapping_sub(1) as usize
    }

    /// Hands back memory a burst left behind. The cost is covered by the pushes that made the tables grow.
    fn release_excess(&mut self) {
        // A hash table rounds its capacity up, so the threshold leaves room for not shrinking over and over.
        if self.waiting.capacity() > 2 * IDLE_CAPACITY {
            self.waiting.shrink_to(IDLE_CAPACITY);
        }
        if self.latest_node.capacity() > 2 * IDLE_CAPACITY {
            self.latest_node.shrink_to(IDLE_CAPACITY);
        }
        if self.latest_change.capacity() > 2 * IDLE_CAPACITY {
            self.latest_change.shrink_to(IDLE_CAPACITY);
        }
    }
}

/// The entity that `item` creates, resets or removes, if it does any of that.
fn changed_entity(item: &Item) -> Option<u16> {
    match item {
        Item::Entity { net, .. } | Item::PlayerBaseline { net, .. } | Item::Gone { net } => Some(*net),
        _ => None,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn state(net: u16, node: u8, version: u16) -> Item {
        Item::Node { net, node, version, data: version.to_le_bytes().to_vec() }
    }

    fn entity(net: u16) -> Item {
        Item::Entity { net, owner: 1, kind: 2, local: 3 }
    }

    fn event(net: u16, t: u32) -> Item {
        Item::Event { net, t, event: 4, data: vec![5] }
    }

    /// A queue whose next ticket is `next`.
    fn starting_at(next: u32) -> SendQueue {
        SendQueue { last_popped: next.wrapping_sub(1), ..SendQueue::default() }
    }

    fn drain(queue: &mut SendQueue) -> Vec<Item> {
        std::iter::from_fn(|| queue.pop()).collect()
    }

    #[test]
    fn empty_queue() {
        let mut queue = SendQueue::default();
        assert!(queue.is_empty());
        assert_eq!(queue.len(), 0);
        assert_eq!(queue.pop(), None);
        assert_eq!(queue.newest(1, 1), None);
        assert_eq!(queue.push(entity(1)), (1, false), "popping nothing uses no ticket");
    }

    #[test]
    fn other_kinds_are_never_merged() {
        let items = [
            entity(1),
            Item::PlayerBaseline { net: 1, t: 0, pose: Default::default() },
            Item::Gone { net: 1 },
            event(1, 9),
            Item::Claim { local: 1, kind: 2 },
            Item::Blob { kind: 1, more: true, data: vec![1] },
        ];
        let mut queue = SendQueue::default();
        let twice: Vec<Item> = items.iter().flat_map(|item| [item.clone(), item.clone()]).collect();
        for (i, item) in twice.iter().enumerate() {
            assert_eq!(queue.push(item.clone()), (i as u32 + 1, false));
        }
        assert_eq!(queue.len(), twice.len());
        assert_eq!(drain(&mut queue), twice);
    }

    #[test]
    fn newer_state_takes_the_place_and_ticket() {
        let mut queue = SendQueue::default();
        queue.push(event(1, 1));
        assert_eq!(queue.push(state(1, 1, 5)), (2, false));
        queue.push(event(1, 2));
        assert_eq!(queue.push(state(1, 1, 6)), (2, true));
        assert_eq!(queue.push(state(1, 1, 9)), (2, true));
        assert_eq!(queue.newest(1, 1), Some(&state(1, 1, 9)));
        assert_eq!(queue.push(event(1, 3)), (4, false), "a replacement uses no ticket");
        assert_eq!(drain(&mut queue), [event(1, 1), state(1, 1, 9), event(1, 2), event(1, 3)]);
    }

    #[test]
    fn versions_wrap() {
        let mut queue = SendQueue::default();
        queue.push(state(1, 1, u16::MAX));
        assert_eq!(queue.push(state(1, 1, 0)), (1, true));
        assert_eq!(queue.push(state(1, 1, u16::MAX)), (2, false));
    }

    #[test]
    fn same_or_older_state_goes_to_the_end_and_becomes_newest() {
        let mut queue = SendQueue::default();
        queue.push(state(1, 1, 5));
        assert_eq!(queue.push(state(1, 1, 5)), (2, false));
        assert_eq!(queue.push(state(1, 1, 3)), (3, false));
        assert_eq!(queue.newest(1, 1), Some(&state(1, 1, 3)));
        // Judged against the 3 at the end, not the 5 at the front.
        assert_eq!(queue.push(state(1, 1, 4)), (3, true));
        // Popping an earlier one does not lose track of the latest.
        queue.pop();
        assert_eq!(queue.newest(1, 1), Some(&state(1, 1, 4)));
        assert_eq!(drain(&mut queue), [state(1, 1, 5), state(1, 1, 4)]);
    }

    #[test]
    fn entities_and_nodes_are_independent() {
        let mut queue = SendQueue::default();
        queue.push(state(1, 1, 1));
        assert_eq!(queue.push(state(1, 2, 2)), (2, false));
        assert_eq!(queue.push(state(2, 1, 2)), (3, false));
        assert_eq!(queue.push(state(1, 1, 2)), (1, true));
        assert_eq!(queue.newest(2, 2), None);
    }

    #[test]
    fn no_replacement_across_a_change_of_the_entity() {
        for change in [entity(1), Item::PlayerBaseline { net: 1, t: 0, pose: Default::default() }, Item::Gone { net: 1 }] {
            let mut queue = SendQueue::default();
            queue.push(state(1, 1, 1));
            queue.push(change.clone());
            assert_eq!(queue.push(state(1, 1, 2)), (3, false));
            // Behind the change, replacing is fine again.
            assert_eq!(queue.push(state(1, 1, 3)), (3, true));
            assert_eq!(drain(&mut queue), [state(1, 1, 1), change, state(1, 1, 3)]);
        }
    }

    #[test]
    fn unrelated_items_do_not_block_replacement() {
        let mut queue = SendQueue::default();
        queue.push(entity(1));
        queue.push(state(1, 1, 1));
        queue.push(entity(2));
        queue.push(Item::Gone { net: 3 });
        queue.push(event(1, 1));
        queue.push(Item::Claim { local: 1, kind: 1 });
        assert_eq!(queue.push(state(1, 1, 2)), (2, true));
    }

    #[test]
    fn popped_state_is_out_of_reach() {
        let mut queue = SendQueue::default();
        queue.push(state(1, 1, 1));
        assert_eq!(queue.pop(), Some(state(1, 1, 1)));
        assert_eq!(queue.newest(1, 1), None);
        assert_eq!(queue.push(state(1, 1, 2)), (2, false));
    }

    #[test]
    fn tickets_wrap() {
        let mut queue = starting_at(u32::MAX);
        assert_eq!(queue.push(state(1, 1, 1)), (u32::MAX, false));
        assert_eq!(queue.push(state(2, 1, 1)), (0, false));
        assert_eq!(queue.push(entity(2)), (1, false));
        assert_eq!(queue.push(state(1, 1, 2)), (u32::MAX, true));
        assert_eq!(queue.push(state(2, 1, 2)), (2, false), "the change after the wrap still counts");
        queue.push(entity(1));
        assert_eq!(queue.push(state(1, 1, 3)), (4, false), "a change across the wrap counts too");
        assert_eq!(queue.len(), 6);
    }

    #[test]
    fn a_drained_queue_remembers_nothing() {
        let mut queue = SendQueue::default();
        for net in 0..20_000 {
            queue.push(entity(net));
            queue.push(state(net, 1, 1));
        }
        drain(&mut queue);
        assert!(queue.latest_node.is_empty() && queue.latest_change.is_empty());
        assert!(queue.waiting.capacity() <= 2 * IDLE_CAPACITY);
        assert!(queue.latest_node.capacity() <= 2 * IDLE_CAPACITY);
        assert!(queue.latest_change.capacity() <= 2 * IDLE_CAPACITY);
    }

    /// The same rules, by scanning a plain list.
    struct Model {
        items: Vec<(u32, Item)>,
        next: u32,
    }

    impl Model {
        fn push(&mut self, item: Item) -> (u32, bool) {
            if let Item::Node { net, node, version, .. } = item {
                for (ticket, queued) in self.items.iter_mut().rev() {
                    match queued {
                        Item::Entity { net: n, .. } | Item::PlayerBaseline { net: n, .. } | Item::Gone { net: n }
                            if *n == net =>
                        {
                            break;
                        }
                        Item::Node { net: n, node: k, version: v, .. } if (*n, *k) == (net, node) => {
                            if !newer16(version, *v) {
                                break;
                            }
                            *queued = item;
                            return (*ticket, true);
                        }
                        _ => {}
                    }
                }
            }
            let ticket = self.next;
            self.next = ticket.wrapping_add(1);
            self.items.push((ticket, item));
            (ticket, false)
        }

        fn pop(&mut self) -> Option<Item> {
            (!self.items.is_empty()).then(|| self.items.remove(0).1)
        }

        fn newest(&self, net: u16, node: u8) -> Option<&Item> {
            let wanted = |item: &&Item| matches!(item, Item::Node { net: n, node: k, .. } if (*n, *k) == (net, node));
            self.items.iter().rev().map(|(_, item)| item).find(wanted)
        }
    }

    /// SplitMix64.
    struct Rng(u64);

    impl Rng {
        fn below(&mut self, limit: u64) -> u64 {
            self.0 = self.0.wrapping_add(0x9E37_79B9_7F4A_7C15);
            let mut z = self.0;
            z = (z ^ (z >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
            z = (z ^ (z >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
            (z ^ (z >> 31)) % limit
        }

        fn item(&mut self, clock: &mut u16) -> Item {
            let net = self.below(4) as u16;
            match self.below(20) {
                0 => entity(net),
                1 => Item::PlayerBaseline { net, t: 0, pose: Default::default() },
                2 => Item::Gone { net },
                3 => event(net, self.below(100) as u32),
                4 => Item::Claim { local: net, kind: 1 },
                5 => Item::Blob { kind: 1, more: self.below(2) == 0, data: vec![net as u8] },
                _ => {
                    // Mostly rising by large steps, to cross the version wrap often, sometimes stale.
                    *clock = clock.wrapping_add(self.below(900) as u16);
                    state(net, self.below(3) as u8, clock.wrapping_sub(self.below(1500) as u16))
                }
            }
        }
    }

    #[test]
    fn matches_the_model() {
        for seed in 0..40 {
            for first in [1, u32::MAX - 60] {
                let mut rng = Rng(seed);
                let mut clock = 0;
                let mut queue = starting_at(first);
                let mut model = Model { items: Vec::new(), next: first };
                for step in 0..4000 {
                    // Alternate between filling up and draining.
                    let pushes = if step / 250 % 2 == 0 { 7 } else { 2 };
                    if rng.below(10) < pushes {
                        let item = rng.item(&mut clock);
                        assert_eq!(queue.push(item.clone()), model.push(item), "seed {seed}, step {step}");
                    } else {
                        assert_eq!(queue.pop(), model.pop(), "seed {seed}, step {step}");
                    }
                    assert_eq!(queue.len(), model.items.len());
                    assert_eq!(queue.is_empty(), model.items.is_empty());
                    assert!(queue.latest_node.len() + queue.latest_change.len() <= queue.len());
                    let (net, node) = (rng.below(4) as u16, rng.below(3) as u8);
                    assert_eq!(queue.newest(net, node), model.newest(net, node), "seed {seed}, step {step}");
                }
                assert!(model.next.wrapping_sub(first) > 60, "the run is long enough to cross the ticket wrap");
                while let Some(item) = model.pop() {
                    assert_eq!(queue.pop(), Some(item));
                }
                assert_eq!(queue.pop(), None);
            }
        }
    }
}

//! Session-local vehicle equipment. The owner submits full snapshots, including
//! linked definitions. The server never attempts to expand or name a preset.

use super::{vehicle_snapshot::{Sync, BURST, RATE}, Core, Entity, Player, ScriptIn};
use std::collections::BTreeMap;
use vimp_proto::{blob, ENTITY_VEHICLE};

pub(super) struct Snapshot {
    pub(super) revision: u32,
    pub(super) parts: blob::Equipment,
}

/// How long a server script's request waits for an owner that can fit it, and is sent again to the next owner.
const ASK_MS: u64 = 10_000;
const MAX_ASKS: usize = 256;

/// Parts a server script asked for (`fit_vehicle_parts`). Only the owner's game can fit them, so they are not in the
/// vehicle's equipment until its owner reports them.
pub(super) struct Ask {
    net: u16,
    items: Vec<u32>,
    emptied: Vec<u32>,
    until: u64,
    /// The owner and epoch it went to.
    sent: Option<(u16, u16)>,
}

impl Player {
    pub(super) fn hello_tuning(&mut self, id: u16, entities: &BTreeMap<u16, Entity>) {
        super::push_blob(&mut self.tx, blob::KIND_HELLO_TUNING, &[]);
        self.tuning = Some(Sync::new(self, id, entities, |e| e.tuning.is_some()));
    }

    pub(super) fn queue_tuning(&mut self, net: u16) {
        if let Some(sync) = &mut self.tuning {
            sync.pending.insert(net);
        }
    }
}

impl Core {
    /// Asks the vehicle's owner to fit `items` and empty the slots `emptied`; the rest stays. False: not a vehicle, or
    /// a list that makes no sense.
    pub fn fit_vehicle_parts(&mut self, net: u16, items: Vec<u32>, emptied: Vec<u32>) -> bool {
        if !blob::valid_tuning_ask(&items, &emptied) || !self.entities.get(&net).is_some_and(|e| e.kind == ENTITY_VEHICLE) {
            return false;
        }
        if self.tuning_asks.len() >= MAX_ASKS {
            self.tuning_asks.remove(0);
        }
        self.tuning_asks.push(Ask { net, items, emptied, until: self.now + ASK_MS, sent: None });
        true
    }

    /// Every step: what was asked goes to the owner there is now, in order, once per owner.
    pub(super) fn step_tuning_asks(&mut self) {
        if self.tuning_asks.is_empty() {
            return;
        }
        let now = self.now;
        let (entities, players) = (&self.entities, &mut self.players);
        self.tuning_asks.retain_mut(|ask| {
            let Some(e) = entities.get(&ask.net).filter(|_| now < ask.until) else { return false };
            let to = (e.owner, e.epoch);
            if ask.sent != Some(to) {
                if let Some(p) = players.get_mut(&e.owner).filter(|p| p.tuning.is_some() && p.bucket == e.bucket) {
                    super::push_blob(&mut p.tx, blob::KIND_TUNING_ASK, &blob::tuning_ask(ask.net, e.epoch, &ask.items, &ask.emptied));
                    ask.sent = Some(to);
                }
            }
            true
        });
    }

    pub(super) fn on_tuning(&mut self, id: u16, body: &[u8]) {
        let Some(p) = self.players.get_mut(&id) else { return };
        let Some(sync) = &mut p.tuning else { return };
        if !sync.writes.take(self.now, RATE, BURST) {
            return;
        }
        let Some((net, epoch, revision, parts)) = blob::read_tuning(body) else { return };
        let Some((_, player)) = self.entities.get(&id).and_then(|e| e.pose) else { return };
        let Some(e) = self.entities.get_mut(&net) else { return };
        if !e.accepts_snapshot(id, p, player, epoch, parts.model) {
            return;
        }
        let current = e.tuning.as_ref().map_or(0, |s| s.revision);
        if revision != current.wrapping_add(1).max(1) {
            // Recover a missed echo or handover without publishing a stale copy to observers.
            if current != 0 {
                p.queue_tuning(net);
            }
            return;
        }
        // Done: a later owner is not asked again.
        self.tuning_asks.retain(|a| a.net != net || a.items.is_empty() || !a.items.iter().all(|x| parts.installed.contains(x)));
        self.script_in.push(ScriptIn::VehicleParts { net, parts: parts.installed.to_vec() });
        e.tuning = Some(Box::new(Snapshot { revision, parts }));
        p.queue_tuning(net);
        for viewer in self.seers_of(net) {
            if let Some(peer) = self.players.get_mut(&viewer) {
                peer.queue_tuning(net);
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{Config, OWNER_REACH};
    use vimp_proto::{appearance, Item, Msg, Pose, ENTITY_VEHICLE, NODE_APPEARANCE, VERSION};

    fn input(kind: u8, data: Vec<u8>) -> Item {
        Item::Blob { kind, more: false, data }
    }

    fn setup() -> (Core, u16, u16, u16) {
        let mut core = Core::new(Config::default());
        for port in [1, 2] {
            let hello = Msg::Hello { version: VERSION, name: format!("P{port}") };
            core.on_datagram(([127, 0, 0, 1], port).into(), &hello.encode(), 0);
        }
        let ids = core.player_ids();
        let (a, b) = (ids[0], ids[1]);
        core.on_item(a, Item::Claim { local: 1, kind: ENTITY_VEHICLE });
        let (&net, _) = core.entities.iter().find(|(_, e)| e.kind == ENTITY_VEHICLE).unwrap();
        core.on_item(a, Item::Node { net, node: NODE_APPEARANCE, version: 1, data: appearance(7, 0) });
        for e in core.entities.values_mut() {
            e.pose = Some((0, Pose::default()));
        }
        (core, a, b, net)
    }

    fn hello(core: &mut Core, id: u16) {
        core.on_item(id, input(blob::KIND_HELLO_VEHICLES, vec![]));
        core.on_item(id, input(blob::KIND_HELLO_TUNING, vec![]));
    }

    fn proposal(net: u16, epoch: u16, revision: u32, model: u64) -> Item {
        let parts = blob::Equipment { model, kit: 0, preset: 0, installed: Box::new([12, revision + 100, 8]) };
        input(blob::KIND_TUNING, blob::tuning(net, epoch, revision, &parts))
    }

    #[test]
    fn tuning_requires_capability_owner_reach_epoch_model_and_sequence() {
        let (mut core, a, b, net) = setup();
        let first = proposal(net, 0, 1, 7);
        core.on_item(a, input(blob::KIND_HELLO_TUNING, vec![]));
        core.on_item(a, input(blob::KIND_HELLO_VEHICLES, vec![]));
        core.on_item(a, input(blob::KIND_HELLO_TUNING, vec![1]));
        core.on_item(a, first.clone());
        assert!(core.players[&a].tuning.is_none() && core.entities[&net].tuning.is_none());
        hello(&mut core, a);
        hello(&mut core, b);
        core.on_item(b, first.clone());
        core.on_item(a, proposal(net, 1, 1, 7));
        core.on_item(a, proposal(net, 0, 2, 7));
        core.on_item(a, proposal(a, 0, 1, 7));
        core.on_item(a, proposal(net, 0, 1, 9));
        core.set_entity_routing_bucket(net, 1);
        core.on_item(a, first.clone());
        core.set_entity_routing_bucket(net, 0);
        core.entities.get_mut(&net).unwrap().pose.as_mut().unwrap().1.pos[0] = OWNER_REACH + 1.0;
        core.on_item(a, first.clone());
        assert!(core.entities[&net].tuning.is_none() && core.entities[&a].tuning.is_none());
        core.entities.get_mut(&net).unwrap().pose = Some((0, Pose::default()));
        core.on_item(a, first.clone());
        core.step(0);
        assert_eq!(core.entities[&net].tuning.as_ref().unwrap().parts.installed.as_ref(), [12, 101, 8]);
        core.on_item(a, first);
        assert!(core.players[&a].tuning.as_ref().unwrap().pending.contains(&net));
        assert!(core.players[&b].tuning.as_ref().unwrap().pending.is_empty());
        core.hand_over(net, b, blob::OWNER_DRIVER);
        core.on_item(a, proposal(net, 1, 2, 7));
        core.on_item(b, proposal(net, 0, 2, 7));
        assert_eq!(core.entities[&net].tuning.as_ref().unwrap().revision, 1);
        core.on_item(b, proposal(net, 1, 2, 7));
        assert_eq!(core.entities[&net].tuning.as_ref().unwrap().revision, 2);
        core.entities.get_mut(&net).unwrap().tuning.as_mut().unwrap().revision = u32::MAX;
        core.on_item(b, proposal(net, 1, 1, 7));
        assert_eq!(core.entities[&net].tuning.as_ref().unwrap().revision, 1);
        core.on_item(b, Item::Node { net, node: NODE_APPEARANCE, version: 2, data: appearance(7, 44) });
        assert!(core.entities[&net].tuning.is_some());
        core.on_item(b, Item::Node { net, node: NODE_APPEARANCE, version: 3, data: appearance(8, 0) });
        assert!(core.entities[&net].tuning.is_none());
    }

    #[test]
    fn a_server_script_asks_the_owner_there_is_until_it_reports_the_parts() {
        let (mut core, a, b, net) = setup();
        let asks = |core: &mut Core, id: u16| {
            core.players.get_mut(&id).unwrap().tx.due(core.now, 64).into_iter().filter_map(|m| match m {
                Msg::Rel { item: Item::Blob { kind: blob::KIND_TUNING_ASK, data, .. }, .. } => Some(data),
                _ => None,
            }).collect::<Vec<_>>()
        };
        assert!(!core.fit_vehicle_parts(a, vec![12], vec![]), "a player");
        assert!(!core.fit_vehicle_parts(net, vec![], vec![]), "nothing asked");
        assert!(core.fit_vehicle_parts(net, vec![101, 8], vec![9]));
        core.now = 0;
        core.step_tuning_asks();
        assert!(asks(&mut core, a).is_empty(), "its owner cannot fit parts yet");
        hello(&mut core, a);
        hello(&mut core, b);
        core.now = 50;
        core.step_tuning_asks();
        assert_eq!(asks(&mut core, a), [blob::tuning_ask(net, 0, &[101, 8], &[9])]);
        core.now = 100;
        core.step_tuning_asks();
        core.hand_over(net, b, blob::OWNER_DRIVER);
        core.now = 150;
        core.step_tuning_asks();
        assert_eq!(asks(&mut core, b), [blob::tuning_ask(net, 1, &[101, 8], &[9])], "the next owner is asked");
        core.on_item(b, proposal(net, 1, 1, 7)); // 12, 101 and 8
        assert!(core.tuning_asks.is_empty());
        assert!(core.script_in.iter().any(|s| matches!(s, ScriptIn::VehicleParts { net: n, parts } if *n == net && parts == &[12, 101, 8])));
        assert!(core.fit_vehicle_parts(net, vec![], vec![9]));
        core.now = 200;
        core.step_tuning_asks();
        core.now = 200 + ASK_MS;
        core.step_tuning_asks();
        assert!(core.tuning_asks.is_empty(), "it does not wait for ever");
    }

    #[test]
    fn tuning_throttles_coalesces_and_forgets_congested_entities() {
        let (mut core, a, b, net) = setup();
        hello(&mut core, a);
        hello(&mut core, b);
        core.step(0);
        let viewer = core.players.get_mut(&b).unwrap();
        viewer.tx.bulk_bps = 1;
        viewer.tx.push_bulk(blob::split(blob::KIND_FILE, &[1; 8000]));
        for revision in 1..=BURST as u32 + 1 {
            core.on_item(a, proposal(net, 0, revision, 7));
        }
        assert_eq!(core.entities[&net].tuning.as_ref().unwrap().revision, BURST as u32);
        core.step(150);
        core.on_item(a, proposal(net, 0, BURST as u32 + 1, 7));
        assert_eq!(core.entities[&net].tuning.as_ref().unwrap().revision, BURST as u32 + 1);
        let pending = |core: &Core| core.players[&b].tuning.as_ref().unwrap().pending.len();
        assert_eq!(pending(&core), 1);
        core.set_player_routing_bucket(b, 5);
        core.step(200);
        assert_eq!(pending(&core), 0);
        core.set_player_routing_bucket(b, 0);
        core.step(250);
        assert_eq!(pending(&core), 1);
        core.remove_entity(net, crate::removal::DELETED);
        assert_eq!(pending(&core), 0);
    }
}

//! Vehicle plates use the entity's reliable NODE history. The owner proposes one revision at a
//! time. A server assignment pins the text until another server assignment or entity removal.
//! A blank plate goes only to clients that said HELLO_BLANK_PLATES. The others keep the last text they were sent.

use super::{Core, Entity, Player};
use std::collections::BTreeMap;
use vimp_proto::{blob, read_plate, Item, Plate, ENTITY_VEHICLE, NODE_PLATE};

#[derive(Clone, Copy, PartialEq, Eq)]
pub(super) enum PlateSync {
    Legacy,
    Waiting,
    Ready,
}

impl Player {
    pub(super) fn hello_plates(&mut self, id: u16, entities: &BTreeMap<u16, Entity>) {
        // NODEs can overtake a blob queued behind a bulk transfer. Wait to queue the answer and
        // snapshot together so a late HELLO_PLATES still precedes every plate on this lane.
        if self.tx.bulk_waiting() != 0 {
            self.plates = PlateSync::Waiting;
            return;
        }
        self.plates = PlateSync::Ready;
        // First, so the client knows it may report a blank plate before it reports any.
        if self.blank_plates {
            super::push_blob(&mut self.tx, blob::KIND_HELLO_BLANK_PLATES, &[]);
        }
        super::push_blob(&mut self.tx, blob::KIND_HELLO_PLATES, &[]);
        self.replay_plates(id, entities);
    }

    /// Answered with HELLO_PLATES, or at once when that was answered already.
    pub(super) fn hello_blank_plates(&mut self, id: u16, entities: &BTreeMap<u16, Entity>) {
        self.blank_plates = true;
        if self.plates == PlateSync::Ready {
            super::push_blob(&mut self.tx, blob::KIND_HELLO_BLANK_PLATES, &[]);
            self.replay_plates(id, entities);
        }
    }

    /// Whether this client negotiated what this NODE_PLATE holds.
    pub(super) fn takes_plate(&self, data: &[u8]) -> bool {
        self.plates == PlateSync::Ready && (self.blank_plates || read_plate(data).is_some_and(|plate| !plate.is_blank()))
    }

    pub(super) fn replay_plates(&mut self, id: u16, entities: &BTreeMap<u16, Entity>) {
        if self.plates != PlateSync::Ready {
            return;
        }
        for (&net, e) in entities {
            if e.owner == id || self.sees.contains(&net) {
                self.send_plate(net, e);
            }
        }
    }

    pub(super) fn send_plate(&mut self, net: u16, e: &Entity) {
        if self.bucket != e.bucket {
            return;
        }
        if let Some((version, data)) = e.nodes.get(&NODE_PLATE).filter(|(_, data)| self.takes_plate(data)) {
            self.tx.push(Item::Node { net, node: NODE_PLATE, version: *version, data: data.clone() });
        }
    }
}

impl Entity {
    fn next_plate_version(&self) -> u16 {
        self.nodes.get(&NODE_PLATE).map_or(1, |(v, _)| v.wrapping_add(1))
    }
}

impl Core {
    /// Assign a server-controlled plate to this vehicle, including before its first MOVE.
    pub fn set_vehicle_plate(&mut self, net: u16, text: &str) -> bool {
        let Some(e) = self.entities.get_mut(&net).filter(|e| e.kind == ENTITY_VEHICLE) else { return false };
        let Some(plate) = Plate::pinned(text) else { return false };
        let data = plate.encode();
        if e.nodes.get(&NODE_PLATE).is_none_or(|(_, old)| *old != data) {
            e.nodes.insert(NODE_PLATE, (e.next_plate_version(), data));
            self.publish_plate(net);
        }
        true
    }

    /// Called only for an owner that passed the ordinary NODE flood limits.
    pub(super) fn on_plate(&mut self, id: u16, net: u16, version: u16, data: Vec<u8>) {
        let Some(e) = self.entities.get_mut(&net) else { return };
        let Some(p) = self.players.get_mut(&id) else { return };
        if !p.takes_plate(&data) || p.bucket != e.bucket || e.kind != ENTITY_VEHICLE {
            return;
        }
        if read_plate(&data).is_none_or(|plate| plate.pinned) {
            return;
        }
        let pinned = e.nodes.get(&NODE_PLATE).and_then(|(_, d)| read_plate(d)).is_some_and(|plate| plate.pinned);
        if pinned || version != e.next_plate_version() {
            // A handover or a server assignment can race an owner proposal. Correct only its sender.
            p.send_plate(net, e);
            return;
        }
        e.nodes.insert(NODE_PLATE, (version, data));
        self.publish_plate(net);
    }

    pub(super) fn publish_plate(&mut self, net: u16) {
        let e = &self.entities[&net];
        if !e.nodes.contains_key(&NODE_PLATE) {
            return;
        }
        // Owners are outside their own scope. Echo the accepted revision to them too.
        if let Some(owner) = self.players.get_mut(&e.owner) {
            owner.send_plate(net, e);
        }
        if let Some(seers) = self.seers.get(&net) {
            for id in seers {
                if let Some(p) = self.players.get_mut(id).filter(|p| p.sees.contains(&net)) {
                    p.send_plate(net, e);
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::Config;
    use vimp_proto::{Msg, VERSION};

    fn setup() -> (Core, u16, u16, u16) {
        let mut core = Core::new(Config::default());
        for port in [1, 2] {
            let hello = Msg::Hello { version: VERSION, name: format!("P{port}") };
            core.on_datagram(([127, 0, 0, 1], port).into(), &hello.encode(), 0);
        }
        let ids = core.player_ids();
        core.on_item(ids[0], Item::Claim { local: 1, kind: ENTITY_VEHICLE });
        let (&car, _) = core.entities.iter().find(|(_, e)| e.kind == ENTITY_VEHICLE).unwrap();
        (core, ids[0], ids[1], car)
    }

    fn hello() -> Item {
        Item::Blob { kind: blob::KIND_HELLO_PLATES, more: false, data: vec![] }
    }

    fn plate(net: u16, version: u16, data: &[u8]) -> Item {
        Item::Node { net, node: NODE_PLATE, version, data: data.to_vec() }
    }

    fn plate_message(msg: Msg) -> Option<Item> {
        match msg {
            Msg::Rel { item: item @ Item::Node { node: NODE_PLATE, .. }, .. }
            | Msg::Rel { item: item @ Item::Blob { kind: blob::KIND_HELLO_PLATES | blob::KIND_HELLO_BLANK_PLATES, .. }, .. } => Some(item),
            _ => None,
        }
    }

    fn collect(core: &mut Core, id: u16) -> Vec<Item> {
        core.players.get_mut(&id).unwrap().tx.due(core.now, 64).into_iter().filter_map(plate_message).collect()
    }

    #[test]
    fn plates_require_a_negotiated_owner_vehicle_bucket_and_exact_revision() {
        let (mut core, a, b, car) = setup();
        let first = plate(car, 1, b"\0A  1");
        core.on_item(a, Item::Blob { kind: blob::KIND_HELLO_PLATES, more: false, data: vec![1] });
        core.on_item(a, first.clone());
        assert_eq!(core.entity_view(car).unwrap().plate, None);
        assert!(collect(&mut core, a).is_empty());
        core.on_item(a, hello());
        core.on_item(a, hello());
        core.on_item(b, hello());
        core.on_item(b, first.clone());
        core.on_item(a, plate(a, 1, b"\0PLAYER"));
        assert!(!core.set_vehicle_plate(a, "PLAYER"));
        assert_eq!(core.entity_view(a).unwrap().plate, None);
        for data in [&[][..], b"\x01PIN", b"\x02X", b"\0", b"\0a", b"\0 A", b"\0A\0", b"\0A ", b"\x00123456789"] {
            core.on_item(a, plate(car, 1, data));
        }
        core.on_item(a, plate(car, 2, b"\0SKIP"));
        core.set_player_routing_bucket(a, 8);
        core.on_item(a, first.clone());
        assert_eq!(core.entity_view(car).unwrap().plate, None);
        core.set_player_routing_bucket(a, 0);
        core.on_item(a, first.clone());
        assert_eq!(collect(&mut core, a), [hello(), first.clone()]);
        assert_eq!(collect(&mut core, b), [hello()]);
        for version in [0, 1, 3, 32_000] {
            core.on_item(a, plate(car, version, b"\0STALE"));
            assert_eq!(collect(&mut core, a), [first.clone()]);
        }
        assert_eq!(core.entity_view(car).unwrap().plate.unwrap().text(), "A  1");
        core.entities.get_mut(&car).unwrap().nodes.get_mut(&NODE_PLATE).unwrap().0 = u16::MAX;
        let wrapped = plate(car, 0, b"\0B");
        core.on_item(a, wrapped.clone());
        assert_eq!(collect(&mut core, a), [wrapped]);
    }

    #[test]
    fn server_plate_can_precede_the_first_move_and_stays_with_one_vehicle_lifetime() {
        let (mut core, a, _, car) = setup();
        let generation = core.entity_view(car).unwrap().generation;
        assert!(!core.set_vehicle_plate(car, "INVALID-"));
        assert!(core.set_vehicle_plate(car, "abc 1"));
        assert!(collect(&mut core, a).is_empty());
        core.on_item(a, hello());
        let pin = plate(car, 1, b"\x01ABC 1");
        assert_eq!(collect(&mut core, a), [hello(), pin.clone()]);
        core.on_item(a, plate(car, 2, b"\0REPLACE"));
        assert_eq!(collect(&mut core, a), [pin]);
        core.set_entity_routing_bucket(car, 7);
        assert!(core.set_vehicle_plate(car, "new"));
        assert!(collect(&mut core, a).is_empty());
        core.set_entity_routing_bucket(car, 0);
        assert_eq!(collect(&mut core, a), [plate(car, 2, b"\x01NEW")]);
        core.on_item(a, Item::Gone { net: car });
        assert!(!core.set_vehicle_plate(car, "GONE"));
        // Exercise id reuse without waiting for 65,000 claims, nor for the id to rest.
        core.next_id = car - 1;
        core.given_back.clear();
        core.on_item(a, Item::Claim { local: 2, kind: ENTITY_VEHICLE });
        let fresh = core.entity_view(car).unwrap();
        assert_ne!(fresh.generation, generation);
        assert_eq!(fresh.plate, None);
    }

    #[test]
    fn plate_updates_recheck_buckets_between_scope_ticks_and_pins_survive_handover() {
        let (mut core, a, b, car) = setup();
        core.on_item(b, hello());
        core.on_item(b, Item::Blob { kind: blob::KIND_HELLO_VEHICLES, more: false, data: vec![] });
        core.entities.get_mut(&car).unwrap().pose = Some((1, vimp_proto::Pose::default()));
        core.step(50);
        assert!(core.players[&b].sees.contains(&car));
        core.set_player_routing_bucket(b, 5);
        assert!(core.set_vehicle_plate(car, "fixed"));
        assert!(collect(&mut core, b).is_empty());
        core.set_player_routing_bucket(b, 0);
        let fixed = plate(car, 1, b"\x01FIXED");
        assert_eq!(collect(&mut core, b), [fixed.clone()]);
        core.hand_over(car, b, blob::OWNER_DRIVER);
        assert_eq!(collect(&mut core, b), [fixed.clone()]);
        core.on_item(b, plate(car, 2, b"\0OTHER"));
        assert_eq!(collect(&mut core, b), [fixed]);
        assert!(collect(&mut core, a).is_empty(), "the original owner never negotiated plates");
    }

    #[test]
    fn a_blank_plate_reaches_only_clients_that_negotiated_it() {
        let blank_hello = || Item::Blob { kind: blob::KIND_HELLO_BLANK_PLATES, more: false, data: vec![] };
        let (mut core, a, b, car) = setup();
        core.on_item(a, hello());
        core.on_item(b, blank_hello());
        assert!(collect(&mut core, b).is_empty(), "answered together with HELLO_PLATES");
        core.on_item(b, hello());
        assert_eq!(collect(&mut core, b), [blank_hello(), hello()]);
        core.on_item(a, plate(car, 1, b"\0"));
        assert_eq!(core.entity_view(car).unwrap().plate, None, "not from a client that did not say it");
        core.on_item(a, plate(car, 1, b"\0A"));
        assert_eq!(collect(&mut core, a), [hello(), plate(car, 1, b"\0A")]);
        // The older owner is not sent the blank, and cannot write over it.
        assert!(core.set_vehicle_plate(car, ""));
        core.on_item(a, plate(car, 2, b"\0B"));
        assert!(collect(&mut core, a).is_empty());
        assert_eq!(core.entity_view(car).unwrap().plate.unwrap().text(), "");
        core.hand_over(car, b, blob::OWNER_DRIVER);
        assert_eq!(collect(&mut core, b), [plate(car, 2, b"\x01")]);
        core.on_item(b, plate(car, 3, b"\0B"));
        assert_eq!(collect(&mut core, b), [plate(car, 2, b"\x01")], "pinned like any other text");
        // Text again reaches both.
        assert!(core.set_vehicle_plate(car, "back"));
        assert_eq!(collect(&mut core, b), [plate(car, 3, b"\x01BACK")]);
        core.hand_over(car, a, blob::OWNER_DRIVER);
        assert_eq!(collect(&mut core, a), [plate(car, 3, b"\x01BACK")]);
        // A client that says it late gets the blank then.
        assert!(core.set_vehicle_plate(car, ""));
        assert!(collect(&mut core, a).is_empty());
        core.on_item(a, blank_hello());
        core.on_item(a, blank_hello());
        assert_eq!(collect(&mut core, a), [blank_hello(), plate(car, 4, b"\x01")]);
    }

    #[test]
    fn an_owner_blanks_its_plate_and_writes_it_again() {
        let (mut core, a, _, car) = setup();
        core.on_item(a, Item::Blob { kind: blob::KIND_HELLO_BLANK_PLATES, more: false, data: vec![] });
        core.on_item(a, hello());
        collect(&mut core, a);
        for (version, data, text) in [(1, &b"\0A"[..], "A"), (2, b"\0", ""), (3, b"\0C", "C")] {
            core.on_item(a, plate(car, version, data));
            assert_eq!(collect(&mut core, a), [plate(car, version, data)]);
            assert_eq!(core.entity_view(car).unwrap().plate.unwrap().text(), text);
        }
    }

    #[test]
    fn plate_proposals_share_the_node_flood_limits() {
        let (mut core, a, _, car) = setup();
        core.on_item(a, hello());
        let burst = core.cfg.flood.node_key_rate as u16;
        for version in 1..=burst + 1 {
            core.on_item(a, plate(car, version, format!("\0V{version}").as_bytes()));
        }
        assert_eq!(core.flood.nodes_dropped, 1);
        assert_eq!(core.entities[&car].nodes[&NODE_PLATE].0, burst);
    }

    #[test]
    fn a_late_plate_handshake_cannot_be_overtaken_by_its_snapshot() {
        let (mut core, a, _, car) = setup();
        core.players.get_mut(&a).unwrap().tx.push_bulk(blob::split(blob::KIND_FILE, &[0; 400]));
        core.on_item(a, hello());
        assert!(core.set_vehicle_plate(car, "INIT"));
        assert!(collect(&mut core, a).is_empty());
        core.step(50);
        core.step(100);
        let items: Vec<_> = core.take_out().into_iter().filter_map(|(_, data)| Msg::decode(&data).and_then(plate_message)).collect();
        assert_eq!(items, [hello(), plate(car, 1, b"\x01INIT")]);
    }
}

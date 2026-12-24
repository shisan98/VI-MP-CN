//! Reliable state tied to one vehicle and model. Keep a single copy per entity and
//! only queues of dirty net IDs per negotiated peer, even if its lane is congested.

use super::{combat::Bucket, Entity, Player, OWNER_REACH};
use std::collections::{BTreeMap, BTreeSet};
use vimp_proto::{blob, read_appearance, Pose, ENTITY_VEHICLE, NODE_APPEARANCE};

pub(super) const RATE: f64 = 8.0;
pub(super) const BURST: f64 = 16.0;

pub(super) struct Sync {
    pub(super) writes: Bucket,
    pub(super) pending: BTreeSet<u16>,
}

impl Sync {
    // The entity and its ordinary nodes may have arrived before negotiation finished.
    pub(super) fn new(p: &Player, id: u16, entities: &BTreeMap<u16, Entity>, has: fn(&Entity) -> bool) -> Self {
        let pending = entities.iter().filter_map(|(&net, e)| {
            (has(e) && e.bucket == p.bucket && (e.owner == id || p.sees.contains(&net))).then_some(net)
        }).collect();
        Self { writes: Bucket::new(BURST), pending }
    }

    fn next(&self, cursor: u16) -> Option<u16> {
        self.pending.range(cursor..).next().or_else(|| self.pending.first()).copied()
    }
}

pub(super) fn forget(tuning: &mut Option<Sync>, deformation: &mut Option<Sync>, net: u16) {
    for s in [tuning, deformation].into_iter().flatten() {
        s.pending.remove(&net);
    }
}

impl Entity {
    pub(super) fn has_vehicle_snapshot(&self) -> bool {
        self.tuning.is_some() || self.deformation.is_some()
    }

    pub(super) fn accepts_snapshot(&self, id: u16, p: &Player, player: Pose, epoch: u16, model: u64) -> bool {
        self.kind == ENTITY_VEHICLE && self.owner == id && self.epoch == epoch && p.bucket == self.bucket
            && self.pose.is_some_and(|(_, pose)| player.dist2(&pose) <= OWNER_REACH * OWNER_REACH)
            && self.nodes.get(&NODE_APPEARANCE).and_then(|(_, data)| read_appearance(data)).map(|a| a.0) == Some(model)
    }
}

impl Player {
    pub(super) fn queue_vehicle_snapshots(&mut self, net: u16, e: &Entity) {
        if e.tuning.is_some() {
            self.queue_tuning(net);
        }
        if e.deformation.is_some() {
            self.queue_deformation(net);
        }
    }

    pub(super) fn send_vehicle_snapshots(&mut self, id: u16, entities: &BTreeMap<u16, Entity>) {
        // GONE can overtake a bulk blob. Queue a whole snapshot on the ordinary
        // lane after OWNER. Rotate through the union so neither stream starves.
        while self.tx.bulk_waiting() == 0 && self.tx.unacked() < 32 {
            let cursor = self.vehicle_cursor;
            let next = [self.tuning.as_ref(), self.deformation.as_ref()].into_iter().flatten()
                .filter_map(|s| s.next(cursor)).min_by_key(|net| net.wrapping_sub(cursor));
            let Some(net) = next else { break };
            self.vehicle_cursor = net.wrapping_add(1);
            let tuning = self.tuning.as_mut().is_some_and(|s| s.pending.remove(&net));
            let deformation = self.deformation.as_mut().is_some_and(|s| s.pending.remove(&net));
            let Some(e) = entities.get(&net) else { continue };
            if self.bucket != e.bucket || (id != e.owner && !self.sees.contains(&net)) {
                continue;
            }
            if let Some(snapshot) = e.tuning.as_ref().filter(|_| tuning) {
                let body = blob::tuning(net, e.epoch, snapshot.revision, &snapshot.parts);
                for item in blob::split(blob::KIND_TUNING, &body) {
                    self.tx.push(item);
                }
            }
            if let Some(snapshot) = e.deformation.as_ref().filter(|_| deformation) {
                // A large kit alone can fill the lane. Leave the geometry pending for the next turn.
                if self.tx.unacked() >= 32 {
                    self.queue_deformation(net);
                    break;
                }
                let body = blob::deformation(net, e.epoch, snapshot.revision, &snapshot.shape);
                for item in blob::split(blob::KIND_DEFORMATION, &body) {
                    self.tx.push(item);
                }
            }
        }
    }
}

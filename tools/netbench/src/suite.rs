//! Run the bot's real lane state machines through the ordinary simulated links.
//! Unlike recording replay, there is no time-indexed ground truth here.
use super::{pct, Lane, Opts, Run, Stats, Suite};
use vimp_bot::synctest::{Field, Kind};
use vimp_proto::blob;

impl Run {
    pub(super) fn lane_frame(&mut self, i: usize, id: u16, local: u64, suite: Suite) {
        let partner = if self.lanes[i].kind == Kind::Melee { self.pl[i - 1].cl.id } else { None };
        let lane = &mut self.lanes[i];
        let p = &mut self.pl[i];
        if !lane.placed() {
            let field = Field::new([0.0; 3], 0.0, 25.0, 3.0);
            p.cl.send_blob(blob::KIND_HELLO_PLATES, &[]);
            lane.go(&mut p.cl, id, suite.field(i, self.opts.players, field), local);
        }
        if let Some(net) = partner {
            lane.partner = net;
        }
        for (kind, _) in p.cl.blobs.drain(..) {
            if kind == blob::KIND_HELLO_PLATES {
                lane.plates_ready = true;
            }
        }
        if self.now as f64 >= p.next_pose {
            let period = 1000.0 / self.opts.pose_hz.clamp(10, vimp_proto::MAX_POSE_HZ) as f64;
            p.next_pose = (p.next_pose + period).max(self.now as f64 + period / 2.0);
            lane.step(&mut p.cl, id, local);
        }
    }
}

pub(super) fn report(opts: &Opts, suite: Suite) {
    println!("suite,profile,seed,players,joined,cars,secs,up_kbps,down_kbps,delay_ms,delay_p95_ms,past_newest_pct,frames,loop_ms_s,dropped_moves,dropped_nodes");
    for &profile in &opts.profiles {
        let mut r = Run::new(opts, profile);
        let n = opts.players;
        r.lanes = suite.kinds(n).into_iter().enumerate()
            .map(|(i, k)| Lane::solo(k, i, 0xAB8A_9425_D879_B1C4, true)).collect();
        r.stats = Stats::new(n + 1);
        // Join as a group so the dynamic lanes start their run together.
        for _ in 0..5000 {
            r.step(n);
        }
        assert_eq!(r.by_id.len(), n, "not all bots joined before measurement");
        r.measuring = true;
        for _ in 0..opts.secs * 1000 {
            r.step(n);
        }
        let cars = r.pl.iter().take(n).filter(|p| !p.cl.mine.is_empty()).count();
        let expected = r.lanes.iter().filter(|lane| lane.kind.has_car()).count();
        assert_eq!(cars, expected, "missing vehicle claims");
        let s = &mut r.stats;
        assert!(s.frames > 0, "no remote player frames");
        let kbps = |bytes: &[u64]| bytes[..n].iter().sum::<u64>() as f64 * 0.008 / n as f64 / opts.secs as f64;
        let delay = s.delay.iter().map(|&x| f64::from(x)).sum::<f64>() / s.frames as f64;
        println!("{suite:?},{},{},{n},{},{cars},{},{:.2},{:.2},{delay:.2},{:.2},{:.3},{},{:.2},{},{}",
            profile.name, opts.seed, r.by_id.len(), opts.secs, kbps(&s.up_bytes), kbps(&s.down_bytes),
            pct(&mut s.delay, 0.95), 100.0 * s.past_newest as f64 / s.frames as f64, s.frames,
            r.server_us as f64 / 1000.0 / opts.secs as f64, r.core.flood.moves_dropped, r.core.flood.nodes_dropped);
    }
}

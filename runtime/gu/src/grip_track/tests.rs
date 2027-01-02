use super::*;
use alloc::{string::ToString, vec};
use serde_json::{from_str, json};

fn bank() -> Bank {
    from_str(
        r#"[
        {"id":41,"frames":3,"loop_from":1,"offsets":[[0,3,0],[0,5,2],[0,7,4]],
         "joints":[{"joint":0,"rotations":[[0,0,0,1]]},
                   {"joint":19,"rotations":[[0,0,0,1],[0,0,0,-1],[1,0,0,0]]}]},
        {"id":0,"frames":2,"joints":[{"joint":1,"rotations":[[0,0,0,1],[0,1,0,0]]}]}
    ]"#,
    )
    .unwrap()
}

fn request(track: u32, sample: f32) -> Request {
    Request {
        track,
        sample,
        yaw: 0.,
        weight: 0.75,
    }
}

fn close<const N: usize>(a: [f32; N], b: [f32; N]) {
    assert!(
        a.into_iter().zip(b).all(|(x, y)| (x - y).abs() < 1e-5),
        "{a:?} vs {b:?}"
    );
}

#[test]
fn interpolate_and_turn_only_the_root() {
    let mut cmd = request(41, 0.5);
    cmd.yaw = 90.;
    let pose = bank().sample(cmd).unwrap();
    let [(0, root), (19, limb)] = pose[..] else {
        panic!()
    };
    let h = core::f32::consts::FRAC_1_SQRT_2;
    close(root.rotation, [0., h, 0., h]);
    close(root.offset, [1., 4., 0.]);
    // Opposite signs denote the same orientation, including halfway.
    close(limb.rotation, [0., 0., 0., 1.]);
    assert_eq!(limb.offset, [0.; 3]);
    assert_eq!((root.weight, limb.weight), (0.75, 0.75));
    let (local, offset) = turn(root.rotation, root.offset, -cmd.yaw.to_radians());
    close(local, [0., 0., 0., 1.]);
    close(offset, [0., 4., 1.]);
}

#[test]
fn loop_wraps_to_its_own_start_and_seek_has_no_history() {
    let tracks = bank();
    for (f, y) in [(2.5, 6.), (3., 5.), (4., 7.), (65535., 5.), (0., 3.)] {
        let pose = tracks.sample(request(41, f)).unwrap();
        assert_eq!(pose[0].1.offset[1], y);
        assert!(unit(pose[1].1.rotation));
    }
    let h = core::f32::consts::FRAC_1_SQRT_2;
    close(
        tracks.sample(request(0, 0.5)).unwrap()[0].1.rotation,
        [0., h, 0., h],
    );
    let last = tracks.sample(request(0, 1.75)).unwrap();
    assert_eq!(last.len(), 1);
    assert_eq!(last[0].0, 1);
    close(last[0].1.rotation, [0., 1., 0., 0.]);
    assert!(tracks.sample(request(0, 2.)).is_none());
}

#[test]
fn six_independent_tracks_share_sparse_logical_joints() {
    let ids = [65535, 4, 600, 5, 0, 132];
    let tracks = ids.map(|id| {
        let joints = (0..20)
            .filter(|&joint| joint != 13)
            .map(|joint| json!({"joint":joint, "rotations":[[0,0,0,1]]}))
            .collect::<Vec<_>>();
        json!({"id":id,"frames":1,"loop_from":0,"offsets":[[0,id%200,0]],"joints":joints})
    });
    let bank: Bank = from_str(&json!(tracks).to_string()).unwrap();
    for id in ids {
        let pose = bank.sample(request(id, 200.25)).unwrap();
        assert_eq!(pose.len(), 19);
        assert_eq!(pose[0].1.offset[1], (id % 200) as f32);
        assert!(pose.iter().all(|&(id, _)| id != 13));
    }
}

#[test]
fn invalid_requests_cannot_index_or_reuse_a_pose() {
    let tracks = bank();
    let good = request(41, 0.);
    for bad in [f32::NAN, f32::INFINITY, f32::NEG_INFINITY, -1., 65536.] {
        assert!(
            tracks
                .sample(Request {
                    sample: bad,
                    ..good
                })
                .is_none()
        );
        assert!(
            tracks
                .sample(Request {
                    weight: bad,
                    ..good
                })
                .is_none()
        );
    }
    for yaw in [f32::NAN, -361., 361.] {
        assert!(tracks.sample(Request { yaw, ..good }).is_none());
    }
    assert!(tracks.sample(Request { weight: 0., ..good }).is_none());
    assert!(tracks.sample(request(3, 0.)).is_none());
    assert!(tracks.sample(request(65536, 0.)).is_none());
    assert!(Bank::default().sample(good).is_none());
}

#[test]
fn preflight_rejects_bad_channels_offsets_and_duplicate_ids() {
    let joint = json!({"joint":1,"rotations":[[0,0,0,1]]});
    let valid = json!({"id":4,"frames":3,"joints":[joint]});
    let rejected = |v: serde_json::Value| assert!(from_str::<Bank>(&v.to_string()).is_err(), "{v}");
    rejected(json!([valid, valid]));
    rejected(json!(vec![valid.clone(); 65]));
    for (key, value) in [
        ("frames", json!(0)),
        ("frames", json!(601)),
        ("loop_from", json!(3)),
        ("unknown", json!(0)),
        ("offsets", json!([[0, 0, 0]])),
        ("joints", json!([])),
        ("joints", json!([joint, joint])),
        ("joints", json!([{"joint":20,"rotations":[[0,0,0,1]]}])),
        ("joints", json!([{"joint":1,"rotations":[]} ])),
        ("joints", json!([{"joint":1,"rotations":[[0,0,0,0]]}])),
        (
            "joints",
            json!([{"joint":1,"rotations":[[0,0,0,1],[0,0,0,1]]}]),
        ),
    ] {
        let mut row = valid.clone();
        row[key] = value;
        rejected(json!([row]));
    }
    for offsets in [
        json!([]),
        json!([[0, 0, 0], [0, 0, 0]]),
        json!([[0, 241, 0]]),
        json!([[180, 0, 180]]),
    ] {
        let mut row = valid.clone();
        row["joints"][0]["joint"] = json!(0);
        row["offsets"] = offsets;
        rejected(json!([row]));
    }
}

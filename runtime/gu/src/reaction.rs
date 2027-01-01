//! Timing and input rules for the local hunter's in-place pose.
pub const NO_STICK: u32 = 65536;

/// The first request starts at sample zero. Its delta predates the pose
/// (often the end of a knockdown). Time advances only on renewals.
pub fn next_age(previous: Option<f32>, delta: f32, limit: u16) -> Option<f32> {
    if !(0.0..=8.).contains(&delta) || !(1..=1200).contains(&limit) {
        return None;
    }
    let age = match previous {
        Some(age) => age + delta,
        None if delta > 0. => 0.,
        None => return None,
    };
    (0.0..f32::from(limit)).contains(&age).then_some(age)
}

/// GU's four face buttons, or a new stick deflection / change of at least
/// 3/16 of a turn. The difference wraps through zero in GU angle units.
pub fn struggle(pressed: u16, old: u32, stick: u32) -> bool {
    pressed & 0x1b0 != 0
        || (stick != NO_STICK
            && (old == NO_STICK
                || ((stick as u16).wrapping_sub(old as u16) as i16).unsigned_abs() >= 0x3000))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn renew_resume_and_expire() {
        assert_eq!(next_age(None, 0., 1), None);
        assert_eq!(next_age(None, 8., 1), Some(0.));
        assert_eq!(next_age(Some(0.), 1., 1), None);
        let mut age = next_age(None, 8., 960);
        for _ in 0..956 {
            age = next_age(age, 1., 960);
        }
        assert_eq!(age, Some(956.));
        assert_eq!(next_age(age, 0., 960), age);
        assert_eq!(next_age(age, 3.5, 960), Some(959.5));
        assert_eq!(next_age(age, 4., 960), None);
        for delta in [-1., 9., f32::NAN, f32::INFINITY] {
            assert_eq!(next_age(Some(1.), delta, 1200), None);
        }
    }

    #[test]
    fn count_edges_without_held_stick_or_camera() {
        for button in [0x10, 0x20, 0x80, 0x100] {
            assert!(struggle(button, NO_STICK, NO_STICK));
        }
        assert!(!struggle(0x40, NO_STICK, NO_STICK));
        assert!(struggle(0, NO_STICK, 0));
        assert!(!struggle(0, 0, NO_STICK));
        assert!(!struggle(0, 0, 0));
        assert!(!struggle(0, 0xffff, 0));
        assert!(!struggle(0, 0, 0x2fff));
        assert!(struggle(0, 0x3000, 0));
        assert!(struggle(0, 0, 0x3000));
        assert!(struggle(0, 0, 0x8000));
    }
}

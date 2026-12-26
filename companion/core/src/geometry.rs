//! The camera and lamp geometry of the mod (src/mcp/mcp_framing.h, src/optics/focal_math.h), and its inverse to turn
//! a live picture into a preset. Z is up, heading 0 looks along +Y and turns to the left. Angles in degrees.

pub type Vec3 = [f64; 3];

/// The middle of a character, where the game puts it, is one metre above the ground.
pub const ORIGIN_UP_M: f64 = 1.0;
pub const NEAR_CLIP_M: f64 = 0.05;

pub fn wrap(deg: f64) -> f64 {
    let d = (deg + 180.0).rem_euclid(360.0) - 180.0;
    if d == -180.0 { 180.0 } else { d }
}

pub fn vfov_of(focal_mm: f64) -> f64 {
    (2.0 * (24.0 / (2.0 * focal_mm)).atan()).to_degrees().clamp(1.0, 145.0)
}

/// Right and forward of something with this heading.
pub fn axes(heading_deg: f64) -> ([f64; 2], [f64; 2]) {
    let (s, c) = heading_deg.to_radians().sin_cos();
    ([c, s], [-s, c])
}

/// A point around `centre`, whose forward is `heading_deg`. Azimuth 0 = in front, 90 = on their right.
pub fn orbit(centre: Vec3, heading_deg: f64, azimuth_deg: f64, elevation_deg: f64, distance_m: f64) -> Vec3 {
    let local = orbit_local(azimuth_deg, elevation_deg, distance_m);
    let (right, front) = axes(heading_deg);
    [
        centre[0] + local[0] * right[0] + local[1] * front[0],
        centre[1] + local[0] * right[1] + local[1] * front[1],
        centre[2] + local[2],
    ]
}

/// The same point as right, front and up.
pub fn orbit_local(azimuth_deg: f64, elevation_deg: f64, distance_m: f64) -> Vec3 {
    let (sa, ca) = azimuth_deg.to_radians().sin_cos();
    let (se, ce) = elevation_deg.to_radians().sin_cos();
    [distance_m * ce * sa, distance_m * ce * ca, distance_m * se]
}

/// Azimuth, elevation and distance of `point` around `centre`.
pub fn around(centre: Vec3, heading_deg: f64, point: Vec3) -> (f64, f64, f64) {
    let d = [point[0] - centre[0], point[1] - centre[1], point[2] - centre[2]];
    let (right, front) = axes(heading_deg);
    let (r, f) = (d[0] * right[0] + d[1] * right[1], d[0] * front[0] + d[1] * front[1]);
    let level = r.hypot(f);
    let azimuth = if level < 1e-6 { 0.0 } else { r.atan2(f).to_degrees() };
    (azimuth, d[2].atan2(level).to_degrees(), level.hypot(d[2]))
}

/// Pitch and yaw that look from `from` to `to`.
pub fn look(from: Vec3, to: Vec3) -> (f64, f64) {
    let d = [to[0] - from[0], to[1] - from[1], to[2] - from[2]];
    let level = d[0].hypot(d[1]);
    let yaw = if level < 1e-6 { 0.0 } else { (-d[0]).atan2(d[1]).to_degrees() };
    (d[2].atan2(level).to_degrees(), yaw)
}

/// Focus distance as the shader wants it: linear depth with a far plane at 1 000 near planes.
pub fn depth_of(metres: f64, near_clip: f64) -> f64 {
    let m = metres.clamp((near_clip + 0.05).max(0.2), 500.0);
    ((m - near_clip) / (m + 999.0 * near_clip)).clamp(0.0001, 0.9995)
}

pub fn metres_of(depth: f64, near_clip: f64) -> f64 {
    let d = depth.clamp(0.0001, 0.9995);
    near_clip * (1.0 + 999.0 * d) / (1.0 - d)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn near(a: f64, b: f64) {
        assert!((a - b).abs() < 1e-6, "{a} != {b}");
    }

    #[test]
    fn same_conventions_as_the_mod() {
        // Heading 0 looks north: in front is +Y, their right is +X. Heading 90 looks west.
        let c = [10.0, 20.0, 5.0];
        let front = orbit(c, 0.0, 0.0, 0.0, 2.0);
        near(front[1], 22.0);
        near(orbit(c, 0.0, 90.0, 0.0, 2.0)[0], 12.0);
        near(orbit(c, 90.0, 0.0, 0.0, 2.0)[0], 8.0);
        let (pitch, yaw) = look(front, c);
        near(pitch, 0.0);
        near(yaw.abs(), 180.0);
        near(vfov_of(50.0), 26.991_466_561_591_85);
    }

    #[test]
    fn around_undoes_orbit() {
        for (h, a, e, d) in [(0.0, 25.0, 5.0, 2.1), (-133.0, -170.0, -40.0, 9.0), (75.0, 90.0, 60.0, 0.6)] {
            let (a2, e2, d2) = around([3.0, -8.0, 1.0], h, orbit([3.0, -8.0, 1.0], h, a, e, d));
            near(a2, a);
            near(e2, e);
            near(d2, d);
        }
    }

    #[test]
    fn focus_goes_there_and_back() {
        for m in [0.5, 2.4, 12.0, 80.0] {
            near(metres_of(depth_of(m, NEAR_CLIP_M), NEAR_CLIP_M), m);
        }
    }
}

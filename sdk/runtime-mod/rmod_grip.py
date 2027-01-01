"""Build a controller.grip_tracks entry from synchronized hunter pose layers.

Inputs are in GU logical joint order and GU units. Supply only channels owned
by the pose. The caller chooses the source rig mapping and the playback clock.
"""
import math


def _integer(name, value, low, high):
    if type(value) is not int or not low <= value <= high:
        raise ValueError(f"{name} must be an integer in {low}..{high}")


def _keys(samples, frames, width):
    if len(samples) not in (1, frames):
        raise ValueError(f"expected one key or {frames} keys per channel")
    result = []
    for v in samples:
        if len(v) != width or not all(type(x) in (int, float) and math.isfinite(x) for x in v):
            raise ValueError(f"expected {width} finite components")
        if width == 4:
            norm = sum(x * x for x in v)
            if not 0.98 <= norm <= 1.02:
                raise ValueError("expected an XYZW unit quaternion")
            v = [x / math.sqrt(norm) for x in v]
        result.append(tuple(v))
    return result


def _mul(p, q):
    x, y, z, w = p
    a, b, c, d = q
    return (w*a + x*d + y*c - z*b, w*b + y*d + z*a - x*c,
            w*c + z*d + x*b - y*a, w*d - x*a - y*b - z*c)


def _compact(keys):
    # Keep JSON small enough to leave room for other controller declarations.
    rows = [[round(x, 8) for x in key] for key in keys]
    return rows[:1] if all(row == rows[0] for row in rows) else rows


def build_track(track_id, frames, *layers, offsets=None, loop_from=None,
                carrier_rotations=None, carrier_offsets=None):
    """Merge disjoint {logical_joint: [xyzw, ...]} layers into one track.

    For joint zero supply pelvis offsets. Optional carrier rotation and
    translation are composed into that visual root before sampling. Omit
    carrier_offsets when the actor already follows the authored path.
    """
    _integer("id", track_id, 0, 65535)
    _integer("frames", frames, 1, 600)
    track = dict(id=track_id, frames=frames)
    if loop_from is not None:
        _integer("loop_from", loop_from, 0, frames - 1)
        track["loop_from"] = loop_from
    joints = {}
    for layer in layers:
        for joint, rotations in layer.items():
            _integer("joint", joint, 0, 19)
            if joint in joints:
                raise ValueError(f"joint {joint} occurs in multiple layers")
            joints[joint] = _keys(rotations, frames, 4)
    if not joints:
        raise ValueError("empty pose")
    if 0 in joints:
        if offsets is None:
            raise ValueError("joint 0 needs pelvis offsets")
        positions = _keys(offsets, frames, 3)
        turns = _keys([(0, 0, 0, 1)] if carrier_rotations is None else carrier_rotations, frames, 4)
        travel = _keys([(0, 0, 0)] if carrier_offsets is None else carrier_offsets, frames, 3)
        root, path = [], []
        for i in range(frames):
            q = turns[i % len(turns)]
            root.append(_mul(q, joints[0][i % len(joints[0])]))
            pos = (*positions[i % len(positions)], 0)
            rotated = _mul(_mul(q, pos), (-q[0], -q[1], -q[2], q[3]))
            x, y, z = (a + b for a, b in zip(rotated, travel[i % len(travel)]))
            if not (abs(y) <= 240 and x*x + z*z <= 240*240):
                raise ValueError(f"root offset out of range at sample {i}")
            path.append((x, y, z))
        joints[0] = root
        track["offsets"] = _compact(path)
    elif any(v is not None for v in (offsets, carrier_rotations, carrier_offsets)):
        raise ValueError("offsets and carrier need joint 0")
    track["joints"] = [dict(joint=k, rotations=_compact(v)) for k, v in sorted(joints.items())]
    return track

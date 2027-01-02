"""Synthetic input only. No game files or third-party packages needed."""
import math
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "sdk/runtime-mod"))
from rmod_grip import build_track


Q = [(0, 0, 0, 1)]


class GripTrackTest(unittest.TestCase):
    def test_pair_and_compose(self):
        h = math.sqrt(0.5)
        turns = [Q[0], (0, h, 0, h)]
        layer = {i: Q * 2 for i in range(1, 13)}
        row = build_track(65535, 2, {0: Q, 19: Q}, layer, offsets=[(0, 50, 6)],
                          carrier_rotations=turns, carrier_offsets=[(1, 0, 0)], loop_from=0)
        self.assertEqual(row["offsets"], [[1, 50, 6], [7, 50, 0]])
        self.assertAlmostEqual(row["joints"][0]["rotations"][1][1], h)
        self.assertEqual(row["joints"][1], {"joint": 1, "rotations": [[0, 0, 0, 1]]})
        self.assertEqual([c["joint"] for c in row["joints"]], [*range(13), 19])
        self.assertEqual(row["loop_from"], 0)

    def test_sparse_and_partial(self):
        row = build_track(0, 600, {7: Q})
        self.assertNotIn("offsets", row)
        self.assertNotIn("loop_from", row)
        self.assertEqual(len(row["joints"]), 1)

    def test_invalid_layers(self):
        for layers in [(), ({20: Q},), ({-1: Q},), ({1: Q}, {1: Q}), ({2: Q * 2},),
                       ({0: Q},), ({2: []},), ({1: [(0, 0, 0, 0)]},), ({3: [(0, 0, 1)]},),
                       ({1: [(0, 0, 0, math.nan)]},)]:
            with self.subTest(layers=layers), self.assertRaises(ValueError):
                build_track(7, 3, *layers)
        for bad in [dict(offsets=[(0, 0, 0)]), dict(loop_from=3), dict(carrier_rotations=Q)]:
            with self.assertRaises(ValueError):
                build_track(7, 3, {1: Q}, **bad)
        for offset in [(0, 241, 0), (180, 0, -180), (math.inf, 0, 0)]:
            with self.assertRaises(ValueError):
                build_track(7, 3, {0: Q}, offsets=[offset])


if __name__ == "__main__":
    unittest.main()

import statistics
import unittest

from measure_quest_surface import guest_frames, presentation_intervals


class QuestTimingTest(unittest.TestCase):
    def test_guest_frames_match_presentation_window(self):
        period = round(1e9 / 60)
        start = 10 * period
        end = 69 * period
        data = "Scene,FrameTime_ms,Monotonic_ns\n" + "".join(
            f"3,{period / 1e6},{index * period}\n" for index in range(80)
        )
        fields, rows, frame_times = guest_frames(data, start, end)
        self.assertIn("Monotonic_ns", fields)
        self.assertEqual(len(rows), 60)
        self.assertEqual(int(rows[0]["Monotonic_ns"]), start)
        self.assertEqual(int(rows[-1]["Monotonic_ns"]), end)
        self.assertAlmostEqual(1000 / statistics.mean(frame_times), 60, places=4)

    def test_guest_frames_ignore_partial_and_invalid_records(self):
        data = "FrameTime_ms,Monotonic_ns\n16.7,100\nnan,101\n0,102\n16.7,\n"
        _, _, frame_times = guest_frames(data, 100, 103)
        self.assertEqual(frame_times, [16.7])

    def test_guest_frames_require_monotonic_timestamps(self):
        with self.assertRaisesRegex(ValueError, "timestamps"):
            guest_frames("FrameTime_ms\n16.7\n", 0, 100)

    def test_presentation_intervals_handle_duplicate_and_unsorted_samples(self):
        self.assertEqual(presentation_intervals([34_000_000, 1_000_000, 1_000_000, 17_000_000]), [16, 17])


if __name__ == "__main__":
    unittest.main()

import unittest
import numpy as np
from scripts.test_bluetooth_dsp import (
    generate_test_tone,
    apply_headphone_acoustics,
    process_bluetooth_degradation,
)


def make_stereo_sine(sample_rate=44100, duration_sec=0.05, freq=440.0, amplitude=0.5):
    n = int(sample_rate * duration_sec)
    sine = (amplitude * np.sin(2 * np.pi * freq * np.arange(n) / sample_rate)).astype(np.float32)
    return np.column_stack([sine, sine])


class TestBlueToothRotDSP(unittest.TestCase):
    def test_tone_generator(self):
        sr = 44100
        tone, out_sr = generate_test_tone(sample_rate=sr, duration_sec=0.1)
        self.assertEqual(out_sr, sr)
        self.assertEqual(tone.shape, (int(sr * 0.1), 2))
        self.assertTrue(np.all(np.isfinite(tone)))
        self.assertGreater(float(np.max(np.abs(tone))), 0.1)

    def test_headphone_acoustics(self):
        sr = 44100
        stereo = make_stereo_sine(sample_rate=sr, duration_sec=0.05, amplitude=0.5)

        for hp in ["flat", "earbuds", "over_ear", "bone_conduction"]:
            proc = apply_headphone_acoustics(stereo, sample_rate=sr, headphone_type=hp, seal_or_buzz=0.5)
            self.assertEqual(proc.shape, stereo.shape)
            self.assertTrue(np.all(np.isfinite(proc)))

    def test_flat_headphone_is_identity(self):
        sr = 44100
        stereo = make_stereo_sine(sample_rate=sr, duration_sec=0.05, amplitude=0.5)
        proc = apply_headphone_acoustics(stereo, sample_rate=sr, headphone_type="flat", seal_or_buzz=0.5)
        np.testing.assert_array_equal(proc, stereo)

    def test_earbud_output_is_clipped(self):
        sr = 44100
        stereo = make_stereo_sine(sample_rate=sr, duration_sec=0.05, amplitude=2.0)
        proc = apply_headphone_acoustics(stereo, sample_rate=sr, headphone_type="earbuds", seal_or_buzz=0.5)
        self.assertEqual(proc.shape, stereo.shape)
        self.assertTrue(np.all(np.isfinite(proc)))
        self.assertLessEqual(float(np.max(np.abs(proc))), 1.0 + 1e-6)
        self.assertGreaterEqual(float(np.max(np.abs(proc))), 0.99)

    def test_process_bluetooth_degradation(self):
        sr = 44100
        stereo = make_stereo_sine(sample_rate=sr, duration_sec=0.05, amplitude=0.5)

        for codec in ["sbc", "hfp_cvsd", "passthrough"]:
            proc = process_bluetooth_degradation(
                stereo,
                sample_rate=sr,
                distance=0.3,
                obstacle=0.1,
                interference=0.1,
                codec=codec,
                plc_mode="frame_repeat"
            )
            self.assertEqual(proc.shape, stereo.shape)
            self.assertTrue(np.all(np.isfinite(proc)))

    def test_process_plc_modes(self):
        sr = 44100
        stereo = make_stereo_sine(sample_rate=sr, duration_sec=0.05, amplitude=0.5)

        for plc_mode in ["robot_freeze", "frame_repeat", "squelch"]:
            proc = process_bluetooth_degradation(
                stereo,
                sample_rate=sr,
                distance=0.5,
                obstacle=0.3,
                interference=0.2,
                codec="sbc",
                bitpool=20,
                plc_mode=plc_mode,
                headphone="flat"
            )
            self.assertEqual(proc.shape, stereo.shape)
            self.assertTrue(np.all(np.isfinite(proc)))

    def test_process_headphone_profiles(self):
        sr = 44100
        stereo = make_stereo_sine(sample_rate=sr, duration_sec=0.05, amplitude=0.5)

        for hp in ["earbuds", "over_ear", "bone_conduction"]:
            proc = process_bluetooth_degradation(
                stereo,
                sample_rate=sr,
                distance=0.3,
                obstacle=0.1,
                interference=0.1,
                codec="passthrough",
                plc_mode="frame_repeat",
                headphone=hp,
                seal_or_buzz=0.5
            )
            self.assertEqual(proc.shape, stereo.shape)
            self.assertTrue(np.all(np.isfinite(proc)))


if __name__ == "__main__":
    unittest.main()

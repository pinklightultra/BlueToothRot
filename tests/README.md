# BlueToothRot Tests

Two test suites cover the DSP code.

## Python prototype tests (`test_dsp.py`)

Require Python 3.11+ and the `numpy` and `scipy` packages. Run from the repository root:

```bash
pip install numpy scipy
python -m unittest discover tests -v
```

These tests import `scripts/test_bluetooth_dsp.py` and check tone generation, headphone acoustic profiles (flat identity, clipping, all profiles), the degradation chain across codecs/PLC modes, and finite/shape properties of the output.

## C++ DSP regression tests (`dsp_tests.cpp`)

These compile the real headers from `Source/DSP/` into the `BlueToothRotDSPTests` executable. `HeadphoneAcoustics.h` and `PacketLossConcealment.h` include `Parameters.h`, which uses JUCE, so the test target links `juce::juce_audio_processors` from the project's FetchContent JUCE checkout. No test framework is required.

From the repository root:

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DBLUETOOTHROT_BUILD_DSP_TESTS=ON
cmake --build build --config Release --target BlueToothRotDSPTests
ctest --test-dir build -C Release --output-on-failure
```

The test executable can also be run directly:

* Linux / single-config generators: `./build/BlueToothRotDSPTests`
* Windows / multi-config generators: `build\Release\BlueToothRotDSPTests.exe`

It prints each test case and exits with a non-zero status if any check fails.

Coverage:

* **RFSimulationEngine**: forced glitch always drops; drop rate at zero distance/obstacle is low; high distance/obstacle and 2.4 GHz interference raise the drop rate; right-channel loss exceeds left-channel loss when desync is enabled.
* **JitterBuffer**: uninitialised pull returns zero; zero drift with integral read position is bit-exact; warble and underrun paths are finite and bounded.
* **PacketLossConcealment**: robot-freeze, frame-repeat, and hard-squelch outputs are finite and bounded; all decay to exact silence after `maxHoldMs` (or after the 96-sample squelch fade at 48 kHz).
* **SBCFilterBank**: zero input gives zero output; bitpool 2 starves every subband and gives exact silence; bitpool 53 preserves a 480 Hz tone near the 0.75 reconstruction scale; bitpool 20 starves subbands 5-7 and produces a substantially different 10 kHz waveform than bitpool 53.
* **HandsFreeProfile**: CVSD and mSBC outputs are finite and bounded for sine, silence, and large inputs; mSBC stays within `[-1, 1]`.
* **StereoDesyncEngine**: zero desync passes samples through unchanged; active desync stays finite and within the input amplitude envelope.
* **HeadphoneAcoustics**: Flat mode is bit-exact; all profiles and seal settings are finite and bounded to `[-1, 1]` for the test input; earbuds hard-clip to +/-1; bone conduction attenuates 100 Hz relative to the 440 Hz passband.

CI (`.github/workflows/ci.yml`) runs the Python tests, builds and runs the C++ tests on Ubuntu and Windows with CTest, and builds the VST3 and Standalone plugin on both platforms.

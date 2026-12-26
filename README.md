# BlueToothRot: Real-World Bluetooth Connection Degradation and Glitch Audio Plugin

A lo-fi, glitch, and connection-degradation audio plugin that models common failure modes of degraded Bluetooth audio links. It builds as a **VST3** plugin and a **Standalone** application (see `FORMATS VST3 Standalone` in `CMakeLists.txt`).

The plugin simulates RF packet loss, jitter-buffer drift and pitch warble, packet loss concealment (PLC), codec degradation, true-wireless earbud desync, and several headphone/transducer frequency responses.

---

## Technical Features and Modeled Phenomena

1. **RF Link and Channel Contention**:
   * **Gilbert-Elliott 2-state Markov chain**: Simulates burst packet loss instead of independent random dropouts.
   * **Distance and obstacle attenuation**: Simulates 2.4 GHz path loss through air and walls, with extra attenuation applied to the secondary (right) earbud when earbud desync is raised.
   * **2.4 GHz interference envelope**: Adds a 120 Hz half-sine burst envelope (modeling microwave leakage) that raises the bad-state entry probability and loss rate during bursts.
   * **Antenna touch**: A forced glitch switch that drops every frame unconditionally.

2. **Jitter Buffer and Resynchronization (the "Warble" Engine)**:
   * **Fractional resampling**: Uses 4-point Hermite interpolation with a proportional playback-speed controller. Speed is clamped to 0.88x - 1.15x and scaled by the jitter-drift amount, producing tape-like pitch warbles as the buffer fill deviates from the target.
   * **Underrun handling**: When the buffer is nearly empty, the read position is snapped back near the write position to hold the last few samples instead of reading stale data.

3. **Packet Loss Concealment (PLC)**:
   * **Pitch-synchronous loop freeze**: Estimates a pitch period from the last 80 ms of good audio using normalized autocorrelation (lags from 600 Hz down to 50 Hz) and repeats one period while decaying linearly to silence over the configured max hold time.
   * **Frame repeat**: Repeats the last 256-sample frame with progressive attenuation and the same linear hold decay.
   * **Hard squelch**: Applies a 2 ms linear fade to silence.

4. **Codec Simulation**:
   * **A2DP SBC approximation**: An 8-band lowpass-cascade approximation of a subband filter bank with bitpool-based bit allocation. Low bitpools starve and drop the higher subbands; high bitpools keep all eight bands. The output is scaled by 0.75 on reconstruction.
   * **HFP 1.5 CVSD**: 1-bit delta modulation with 4-bit syllabic companding (step size adapts between 0.005 and 0.45) and a one-pole high-pass/low-pass bandpass approximation around the telephone band.
   * **HFP 1.6 mSBC**: Wideband bandpass approximation followed by soft saturation via `tanh`.
   * **AAC transient profile**: A mild sinusoidal gain modulation of the input.

5. **Headphone Transducer Acoustics**:
   * **Flat**: Bypass (output is identical to input).
   * **Cheap in-ear earbuds**: Variable high-pass cutoff (50-230 Hz) tied to the seal control, a 3.2 kHz peaking resonance (+5 dB, Q 2.2), and a 1.15x output gain hard-clipped to +/-1.0.
   * **Consumer over-ear**: 110 Hz low shelf (+4 dB), 320 Hz cavity peaking resonance (+3 dB, Q 2.5), 11 kHz low-pass damping, and 0.07 interaural crossfeed.
   * **Bone conduction**: 150 Hz high-pass, 4.8 kHz low-pass, 1.8 kHz speech-band peaking resonance (+6 dB, Q 1.4), and a 220 Hz low-pass side path that drives `tanh` buzz harmonics mixed in according to the seal/drive control.

6. **True Wireless Stereo (TWS) Desync**:
   * Independent RF drop decisions for left and right channels, with extra path loss on the right channel.
   * A fractional delay line on the right channel that periodically picks a new slip target (up to 35 ms scaled by the desync amount) and glides toward it.

---

## Repository Structure

```
BlueToothRot/
â”œâ”€â”€ .github/
â”‚   â””â”€â”€ workflows/
â”‚       â””â”€â”€ ci.yml                  # CI: Python DSP tests, C++ DSP tests, JUCE plugin build
â”œâ”€â”€ .gitignore
â”œâ”€â”€ CMakeLists.txt                  # JUCE CMake build (VST3, Standalone, C++ DSP tests)
â”œâ”€â”€ LICENSE                         # MIT License
â”œâ”€â”€ README.md
â”œâ”€â”€ bone_conduction_demo.wav        # Pre-rendered demo audio
â”œâ”€â”€ degraded_demo.wav               # Pre-rendered demo audio
â”œâ”€â”€ earbuds_demo.wav                # Pre-rendered demo audio
â”œâ”€â”€ over_ear_demo.wav               # Pre-rendered demo audio
â”œâ”€â”€ scripts/
â”‚   â””â”€â”€ test_bluetooth_dsp.py       # Python prototype and WAV processing script
â”œâ”€â”€ tests/
â”‚   â”œâ”€â”€ README.md                   # How to run the test suites
â”‚   â”œâ”€â”€ dsp_tests.cpp               # C++ DSP regression tests
â”‚   â””â”€â”€ test_dsp.py                 # Python prototype tests (unittest)
â””â”€â”€ Source/
    â”œâ”€â”€ PluginProcessor.h           # JUCE AudioProcessor and APVTS parameter layout
    â”œâ”€â”€ PluginProcessor.cpp
    â”œâ”€â”€ PluginEditor.h              # Custom UI with Bluetooth signal meters and controls
    â”œâ”€â”€ PluginEditor.cpp
    â””â”€â”€ DSP/
        â”œâ”€â”€ Parameters.h            # Parameter IDs, enums, and APVTS layout (JUCE)
        â”œâ”€â”€ RFSimulationEngine.h    # Gilbert-Elliott Markov model and RF interference
        â”œâ”€â”€ JitterBuffer.h          # Fractional Hermite resampler and dynamic ASRC warble
        â”œâ”€â”€ PacketLossConcealment.h # Pitch autocorrelation and loop-freeze PLC
        â”œâ”€â”€ SBCFilterBank.h         # 8-band subband split and bitpool allocation
        â”œâ”€â”€ HandsFreeProfile.h      # CVSD delta modulation and mSBC filtering/saturation
        â”œâ”€â”€ StereoDesyncEngine.h    # True Wireless earbud delay and desync engine
        â””â”€â”€ HeadphoneAcoustics.h    # Biquad filters for earbud, over-ear, and bone-conduction profiles
```

---

## Building the Plugin

### Prerequisites
* CMake 3.22 or newer
* A C++20 compliant compiler (MSVC 2019/2022, Clang 14+, or GCC 11+)
* Network access on the first configure: JUCE 8.0.4 is fetched automatically via CMake `FetchContent`
* On Linux, the JUCE GUI/audio development packages used by CI (`libasound2-dev`, `libjack-jackd2-dev`, X11, FreeType/Fontconfig, OpenGL) are required

### Build Commands
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```
The compiled VST3 and Standalone binaries are written under `build/BlueToothRot_artefacts/Release/`.

The C++ DSP test executable is built by default as the `BlueToothRotDSPTests` target. To skip it and build only the plugin, configure with `-DBLUETOOTHROT_BUILD_DSP_TESTS=OFF`.

---

## Testing

### Python Prototype Tests
The Python script is a standalone prototype for quickly rendering degraded WAV files without compiling C++. Its tests require Python 3.11+ with `numpy` and `scipy`:
```bash
pip install numpy scipy
python -m unittest discover tests -v
```

You can also process a WAV file directly with the prototype:
```bash
python scripts/test_bluetooth_dsp.py --input your_song.wav --output degraded.wav --distance 0.75 --codec sbc
```
The Python prototype is a separate simplified implementation and is not sample-identical to the C++ DSP. It covers tone generation, headphone acoustics profiles, codec/PLC paths, and the full degradation chain.

### C++ DSP Tests
The `BlueToothRotDSPTests` executable (built from `tests/dsp_tests.cpp`) links the real headers in `Source/DSP/`. `HeadphoneAcoustics.h` and `PacketLossConcealment.h` include `Parameters.h`, which depends on JUCE, so the test target links `juce::juce_audio_processors` from the same FetchContent JUCE checkout as the plugin.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DBLUETOOTHROT_BUILD_DSP_TESTS=ON
cmake --build build --config Release --target BlueToothRotDSPTests
ctest --test-dir build -C Release --output-on-failure
```
On multi-config generators (for example Visual Studio on Windows), the executable is at `build/Release/BlueToothRotDSPTests.exe`; on single-config generators it is at `build/BlueToothRotDSPTests`. The executable can also be run directly and exits non-zero if any check fails.

The C++ tests use fixed inputs and check finite/bounded output plus concrete properties:
* RF forced glitch always drops, loss rate rises with distance/obstacle/interference, and the right channel loses more frames under desync
* Jitter buffer is bit-exact with zero drift, and warble and underrun paths stay finite and bounded
* PLC robot-freeze, frame-repeat, and hard-squelch modes stay finite, bounded, and decay to silence after the hold window (or the 2 ms squelch fade)
* SBC output is silent for zero input and at bitpool 2, preserves a 480 Hz tone near the 0.75 reconstruction scale at bitpool 53, and changes substantially at bitpool 20 where subbands 5-7 are starved
* HFP CVSD and mSBC outputs are finite and bounded for sine, silence, and large inputs
* StereoDesync passes through exactly at zero amount and stays finite/bounded when active
* HeadphoneAcoustics is bit-exact in Flat mode, finite/bounded for all profiles and seal settings, clips earbud output to +/-1, and attenuates 100 Hz more than 440 Hz in Bone Conduction mode

See `tests/README.md` for a summary of both suites.

---

## License

MIT License. Copyright (c) 2026 Justin Severn. See [LICENSE](LICENSE).


// BlueToothRot C++ DSP regression tests.
//
// These tests exercise the real headers in Source/DSP with fixed, deterministic
// inputs. HeadphoneAcoustics.h and PacketLossConcealment.h include Parameters.h,
// which pulls in JUCE, so the test target links juce::juce_audio_processors from
// the project's FetchContent JUCE checkout.
//
// The executable exits with a non-zero status if any check fails.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <string>
#include <vector>

#include "DSP/HandsFreeProfile.h"
#include "DSP/HeadphoneAcoustics.h"
#include "DSP/JitterBuffer.h"
#include "DSP/PacketLossConcealment.h"
#include "DSP/RFSimulationEngine.h"
#include "DSP/SBCFilterBank.h"
#include "DSP/StereoDesyncEngine.h"

namespace
{
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kSampleRate = 48000.0;

    int gChecks = 0;
    int gFailures = 0;

    void checkImpl(bool condition, const std::string& what, const char* file, int line)
    {
        ++gChecks;
        if (!condition)
        {
            ++gFailures;
            std::printf("    FAIL %s:%d: %s\n", file, line, what.c_str());
        }
    }

#define BT_CHECK(cond)          checkImpl((cond), #cond, __FILE__, __LINE__)
#define BT_CHECK_MSG(cond, msg) checkImpl((cond), (msg), __FILE__, __LINE__)

    float sineSample(double freqHz, int n, float amplitude = 0.5f, double sampleRate = kSampleRate)
    {
        return amplitude * static_cast<float>(
            std::sin(2.0 * kPi * freqHz * static_cast<double>(n) / sampleRate));
    }

    bool finiteAndBounded(const std::vector<float>& samples,
                          float bound,
                          std::string& detail,
                          size_t begin = 0,
                          size_t end = static_cast<size_t>(-1))
    {
        if (end > samples.size())
            end = samples.size();

        for (size_t i = begin; i < end; ++i)
        {
            if (! std::isfinite(samples[i]))
            {
                detail = "non-finite sample at index " + std::to_string(i) + ": "
                       + std::to_string(samples[i]);
                return false;
            }

            if (std::abs(samples[i]) > bound)
            {
                detail = "sample out of bound at index " + std::to_string(i) + ": "
                       + std::to_string(samples[i]) + " (bound " + std::to_string(bound) + ")";
                return false;
            }
        }

        return true;
    }

    double rms(const std::vector<float>& samples,
               size_t begin = 0,
               size_t end = static_cast<size_t>(-1))
    {
        if (end > samples.size())
            end = samples.size();
        if (end <= begin)
            return 0.0;

        double sum = 0.0;
        for (size_t i = begin; i < end; ++i)
        {
            const double v = static_cast<double>(samples[i]);
            sum += v * v;
        }

        return std::sqrt(sum / static_cast<double>(end - begin));
    }

    float maxAbs(const std::vector<float>& samples,
                 size_t begin = 0,
                 size_t end = static_cast<size_t>(-1))
    {
        if (end > samples.size())
            end = samples.size();

        float peak = 0.0f;
        for (size_t i = begin; i < end; ++i)
            peak = std::max(peak, std::abs(samples[i]));
        return peak;
    }

    // ---------------------------------------------------------------------
    // RFSimulationEngine
    // ---------------------------------------------------------------------

    double measureDropRate(int channel,
                           float distance,
                           float obstacle,
                           float interference,
                           float desync,
                           int frames = 20000)
    {
        BlueToothDSP::RFSimulationEngine rf;
        rf.prepare(kSampleRate);

        int drops = 0;
        for (int i = 0; i < frames; ++i)
        {
            if (rf.shouldDropFrame(channel, distance, obstacle, interference, desync, false))
                ++drops;
        }

        return static_cast<double>(drops) / static_cast<double>(frames);
    }

    void testRFForcedGlitch()
    {
        BlueToothDSP::RFSimulationEngine rf;
        rf.prepare(kSampleRate);

        int forcedDrops = 0;
        for (int i = 0; i < 2000; ++i)
        {
            if (rf.shouldDropFrame(i % 2, 0.0f, 0.0f, 0.0f, 0.0f, true))
                ++forcedDrops;
        }

        BT_CHECK(forcedDrops == 2000);
        BT_CHECK(rf.shouldDropFrame(0, 1.0f, 1.0f, 1.0f, 1.0f, true));
        BT_CHECK(rf.shouldDropFrame(1, 0.0f, 0.0f, 0.0f, 1.0f, true));
    }

    void testRFLossModelProperties()
    {
        const double lowRate = measureDropRate(0, 0.0f, 0.0f, 0.0f, 0.0f);
        const double highRate = measureDropRate(0, 1.0f, 1.0f, 0.0f, 0.0f);
        const double interferenceRate = measureDropRate(0, 0.0f, 0.0f, 1.0f, 0.0f);
        const double ch0Rate = measureDropRate(0, 0.35f, 0.30f, 0.0f, 1.0f);
        const double ch1Rate = measureDropRate(1, 0.35f, 0.30f, 0.0f, 1.0f);

        std::printf("    drop rates: low=%.4f high=%.4f interference=%.4f ch0=%.4f ch1=%.4f\n",
                    lowRate, highRate, interferenceRate, ch0Rate, ch1Rate);

        BT_CHECK(lowRate > 0.0 && lowRate < 0.03);
        BT_CHECK(highRate > 0.45);
        BT_CHECK(highRate > lowRate * 10.0);
        BT_CHECK(interferenceRate > 0.15);
        BT_CHECK(interferenceRate > lowRate * 5.0);
        BT_CHECK(ch1Rate > ch0Rate + 0.08);
    }

    // ---------------------------------------------------------------------
    // JitterBuffer
    // ---------------------------------------------------------------------

    void testJitterBufferZeroDriftIsIdentity()
    {
        BlueToothDSP::JitterBuffer jb;
        jb.prepare(kSampleRate, 500);

        // Before enough samples have been pushed, the buffer reports silence.
        BT_CHECK(jb.pullSample(0, 45.0f, 0.5f) == 0.0f);

        const int prefill = 3000;
        std::vector<float> pushed(static_cast<size_t>(prefill));
        for (int n = 0; n < prefill; ++n)
        {
            pushed[static_cast<size_t>(n)] = sineSample(440.0, n);
            jb.pushSample(0, pushed[static_cast<size_t>(n)]);
            jb.pushSample(1, pushed[static_cast<size_t>(n)]);
        }

        const int pullCount = 1024;
        std::vector<float> out(static_cast<size_t>(pullCount));
        for (int n = 0; n < pullCount; ++n)
            out[static_cast<size_t>(n)] = jb.pullSample(0, 45.0f, 0.0f);

        int mismatches = 0;
        for (int n = 0; n < pullCount; ++n)
        {
            if (out[static_cast<size_t>(n)] != pushed[static_cast<size_t>(n)])
                ++mismatches;
        }

        // With zero drift intensity and fractional read position 0, the Hermite
        // interpolator returns the buffered samples bit-exactly.
        BT_CHECK(mismatches == 0);
    }

    void testJitterBufferWarbleFiniteBounded()
    {
        BlueToothDSP::JitterBuffer jb;
        jb.prepare(kSampleRate, 500);

        for (int n = 0; n < 3000; ++n)
        {
            const float s = sineSample(440.0, n);
            jb.pushSample(0, s);
            jb.pushSample(1, s);
        }

        std::vector<float> out(2048);
        for (size_t n = 0; n < out.size(); ++n)
            out[n] = jb.pullSample(0, 45.0f, 0.75f);

        std::string detail;
        BT_CHECK_MSG(finiteAndBounded(out, 0.75f, detail), detail);

        const double level = rms(out);
        std::printf("    warble rms=%.4f\n", level);
        BT_CHECK(level > 0.2);
    }

    void testJitterBufferUnderrunFiniteBounded()
    {
        BlueToothDSP::JitterBuffer jb;
        jb.prepare(kSampleRate, 100);

        for (int n = 0; n < 2000; ++n)
        {
            const float s = sineSample(440.0, n);
            jb.pushSample(0, s);
            jb.pushSample(1, s);
        }

        // Pull far more samples than were pushed so the underrun path executes.
        std::vector<float> out(5000);
        for (size_t n = 0; n < out.size(); ++n)
            out[n] = jb.pullSample(0, 45.0f, 1.0f);

        std::string detail;
        BT_CHECK_MSG(finiteAndBounded(out, 0.75f, detail), detail);
        BT_CHECK(rms(out) > 0.05);
    }

    // ---------------------------------------------------------------------
    // PacketLossConcealment
    // ---------------------------------------------------------------------

    std::vector<float> runPLC(BlueToothDSP::PLCMode mode, int outputSamples, float maxHoldMs = 250.0f)
    {
        BlueToothDSP::PacketLossConcealment plc;
        plc.prepare(kSampleRate);

        // 80 ms of 200 Hz sine = exactly the PLC history length at 48 kHz.
        for (int n = 0; n < 3840; ++n)
            plc.recordGoodSample(0, sineSample(200.0, n, 0.5f));

        plc.onPacketLossStarted(0);

        std::vector<float> out(static_cast<size_t>(outputSamples));
        for (int n = 0; n < outputSamples; ++n)
            out[static_cast<size_t>(n)] = plc.generateConcealedSample(0, mode, maxHoldMs);

        return out;
    }

    void testPacketLossConcealmentRobotFreeze()
    {
        const int maxHoldSamples = 12000; // 250 ms at 48 kHz
        const std::vector<float> out = runPLC(BlueToothDSP::PLCMode::RobotFreeze, maxHoldSamples + 200);

        std::string detail;
        BT_CHECK_MSG(finiteAndBounded(out, 0.5001f, detail), detail);
        BT_CHECK(rms(out, 0, 2400) > 0.2);
        BT_CHECK(maxAbs(out, 0, static_cast<size_t>(maxHoldSamples)) > 0.45f);

        // After maxHoldMs the hold decays to zero and stays silent.
        BT_CHECK(maxAbs(out, static_cast<size_t>(maxHoldSamples), out.size()) == 0.0f);
        BT_CHECK(out.back() == 0.0f);
    }

    void testPacketLossConcealmentFrameRepeat()
    {
        const int maxHoldSamples = 12000;
        const std::vector<float> out = runPLC(BlueToothDSP::PLCMode::FrameRepeat, maxHoldSamples + 200);

        std::string detail;
        BT_CHECK_MSG(finiteAndBounded(out, 0.5001f, detail), detail);
        BT_CHECK(rms(out, 0, 512) > 0.15);
        BT_CHECK(maxAbs(out, 0, 256) > 0.4f);
        BT_CHECK(maxAbs(out, static_cast<size_t>(maxHoldSamples), out.size()) == 0.0f);
        BT_CHECK(out.back() == 0.0f);
    }

    void testPacketLossConcealmentHardSquelch()
    {
        const std::vector<float> out = runPLC(BlueToothDSP::PLCMode::HardSquelch, 400);

        std::string detail;
        BT_CHECK_MSG(finiteAndBounded(out, 0.5001f, detail), detail);
        BT_CHECK(rms(out, 0, 96) > 0.05);

        // 2 ms fade at 48 kHz = 96 samples; everything after is exact silence.
        BT_CHECK(maxAbs(out, 96, out.size()) == 0.0f);
        BT_CHECK(out.back() == 0.0f);
    }

    // ---------------------------------------------------------------------
    // SBCFilterBank
    // ---------------------------------------------------------------------

    std::vector<float> measureSBC(double freqHz, int bitpool, int warmup = 2000, int collect = 2048)
    {
        BlueToothDSP::SBCFilterBank sbc;
        sbc.prepare(kSampleRate);

        for (int n = 0; n < warmup; ++n)
            (void) sbc.processSample(0, sineSample(freqHz, n), bitpool);

        std::vector<float> out(static_cast<size_t>(collect));
        for (int n = 0; n < collect; ++n)
            out[static_cast<size_t>(n)] = sbc.processSample(0, sineSample(freqHz, warmup + n), bitpool);

        return out;
    }

    void testSBCFilterBankStarvationAndPassband()
    {
        // Zero input produces exact zero output.
        {
            BlueToothDSP::SBCFilterBank sbc;
            sbc.prepare(kSampleRate);

            bool allZero = true;
            for (int n = 0; n < 256; ++n)
            {
                if (sbc.processSample(0, 0.0f, 53) != 0.0f)
                    allZero = false;
            }
            BT_CHECK(allZero);
        }

        // Minimum bitpool (2) leaves every subband with zero bits, so the output
        // is exact silence regardless of the input.
        {
            BlueToothDSP::SBCFilterBank sbc;
            sbc.prepare(kSampleRate);

            bool allZero = true;
            for (int n = 0; n < 1024; ++n)
            {
                if (sbc.processSample(0, sineSample(480.0, n), 2) != 0.0f)
                    allZero = false;
            }
            BT_CHECK(allZero);
        }

        // Maximum bitpool keeps all eight bands and preserves a 480 Hz tone
        // at the 0.75 reconstruction scale (0.5 * 0.75 = 0.375 peak).
        {
            const std::vector<float> out = measureSBC(480.0, 53);
            std::string detail;
            BT_CHECK_MSG(finiteAndBounded(out, 0.45f, detail), detail);
            BT_CHECK(maxAbs(out) > 0.3f);
            BT_CHECK(rms(out) > 0.2);
        }

        // Low bitpool (20) starves subbands 5-7 while bitpool 53 keeps all
        // eight bands. The dropped high bands substantially change the
        // reconstructed 10 kHz waveform even though both remain bounded.
        {
            const std::vector<float> high = measureSBC(10000.0, 53);
            const std::vector<float> low = measureSBC(10000.0, 20);

            std::string detailHigh, detailLow;
            BT_CHECK_MSG(finiteAndBounded(high, 0.45f, detailHigh), detailHigh);
            BT_CHECK_MSG(finiteAndBounded(low, 0.45f, detailLow), detailLow);

            std::vector<float> difference(high.size());
            for (size_t i = 0; i < high.size(); ++i)
                difference[i] = high[i] - low[i];

            const double highRms = rms(high);
            const double lowRms = rms(low);
            const double diffRms = rms(difference);
            std::printf("    sbc 10kHz rms: bitpool53=%.4f bitpool20=%.4f diff=%.4f\n",
                        highRms, lowRms, diffRms);

            BT_CHECK(highRms > 0.2);
            BT_CHECK(lowRms > 0.05);
            BT_CHECK(diffRms > 0.05);
        }
    }

    // ---------------------------------------------------------------------
    // HandsFreeProfile
    // ---------------------------------------------------------------------

    void testHandsFreeProfileCVSD()
    {
        BlueToothDSP::HandsFreeProfile hfp;
        hfp.prepare(kSampleRate);

        std::vector<float> out(4800);
        for (int n = 0; n < 4800; ++n)
            out[static_cast<size_t>(n)] = hfp.processCVSD(0, sineSample(1000.0, n, 0.5f));

        std::string detail;
        // The accumulator has a hard leaky-integration bound of 0.85 * 0.45 / 0.04 = 9.5625.
        BT_CHECK_MSG(finiteAndBounded(out, 10.0f, detail), detail);

        const double level = rms(out);
        std::printf("    cvsd 1kHz rms=%.4f\n", level);
        BT_CHECK(level > 0.02);

        // Finite and bounded for silence and large inputs as well.
        BlueToothDSP::HandsFreeProfile extremes;
        extremes.prepare(kSampleRate);
        bool extremesOk = true;
        for (int n = 0; n < 4800; ++n)
        {
            const float in = (n < 1600) ? 0.0f : ((n < 3200) ? 4.0f : -4.0f);
            const float y = extremes.processCVSD(1, in);
            if (! std::isfinite(y) || std::abs(y) > 10.0f)
                extremesOk = false;
        }
        BT_CHECK(extremesOk);
    }

    void testHandsFreeProfileMSBC()
    {
        BlueToothDSP::HandsFreeProfile hfp;
        hfp.prepare(kSampleRate);

        std::vector<float> out(4800);
        for (int n = 0; n < 4800; ++n)
            out[static_cast<size_t>(n)] = hfp.processMSBC(0, sineSample(1000.0, n, 0.5f));

        std::string detail;
        // mSBC is tanh-based, so output is strictly within [-1, 1].
        BT_CHECK_MSG(finiteAndBounded(out, 1.0f, detail), detail);

        const double level = rms(out);
        std::printf("    msbc 1kHz rms=%.4f\n", level);
        BT_CHECK(level > 0.05);

        BlueToothDSP::HandsFreeProfile extremes;
        extremes.prepare(kSampleRate);
        bool extremesOk = true;
        for (int n = 0; n < 2048; ++n)
        {
            const float y = extremes.processMSBC(1, (n % 2 == 0) ? 50.0f : -50.0f);
            if (! std::isfinite(y) || std::abs(y) > 1.0f)
                extremesOk = false;
        }
        BT_CHECK(extremesOk);
    }

    // ---------------------------------------------------------------------
    // StereoDesyncEngine
    // ---------------------------------------------------------------------

    void testStereoDesyncBypassAndActive()
    {
        BlueToothDSP::StereoDesyncEngine bypass;
        bypass.prepare(kSampleRate);

        int mismatches = 0;
        for (int n = 0; n < 512; ++n)
        {
            const float x = sineSample(440.0, n, 0.5f);
            const float y = bypass.processSlaveChannel(x, 0.0f);
            if (y != x)
                ++mismatches;
        }
        BT_CHECK(mismatches == 0);

        BlueToothDSP::StereoDesyncEngine active;
        active.prepare(kSampleRate);

        std::vector<float> out(48000);
        for (size_t n = 0; n < out.size(); ++n)
            out[n] = active.processSlaveChannel(sineSample(440.0, static_cast<int>(n), 0.5f), 0.8f);

        std::string detail;
        BT_CHECK_MSG(finiteAndBounded(out, 0.51f, detail), detail);

        const double level = rms(out);
        std::printf("    desync rms=%.4f\n", level);
        BT_CHECK(level > 0.05);
    }

    // ---------------------------------------------------------------------
    // HeadphoneAcoustics
    // ---------------------------------------------------------------------

    void testHeadphoneAcousticsFlatIdentity()
    {
        BlueToothDSP::HeadphoneAcoustics hp;
        hp.prepare(kSampleRate);

        const int n = 1024;
        std::vector<float> left(static_cast<size_t>(n));
        std::vector<float> right(static_cast<size_t>(n));

        for (int i = 0; i < n; ++i)
        {
            left[static_cast<size_t>(i)] = 1.7f * static_cast<float>(std::sin(0.013 * i)) - 0.2f;
            right[static_cast<size_t>(i)] = -0.6f * static_cast<float>(std::cos(0.031 * i)) + 0.05f;
        }

        const std::vector<float> origLeft = left;
        const std::vector<float> origRight = right;

        hp.processBlock(left.data(), right.data(), n, BlueToothDSP::HeadphoneType::Flat, 0.5f);

        BT_CHECK(left == origLeft);
        BT_CHECK(right == origRight);
    }

    void testHeadphoneAcousticsProfilesFiniteBounded()
    {
        const std::array<BlueToothDSP::HeadphoneType, 4> types = {
            BlueToothDSP::HeadphoneType::Flat,
            BlueToothDSP::HeadphoneType::CheapEarbuds,
            BlueToothDSP::HeadphoneType::OverEar,
            BlueToothDSP::HeadphoneType::BoneConduction
        };
        const std::array<float, 3> seals = { 0.0f, 0.5f, 1.0f };

        for (const auto type : types)
        {
            for (const float seal : seals)
            {
                BlueToothDSP::HeadphoneAcoustics hp;
                hp.prepare(kSampleRate);

                const int n = 4800;
                std::vector<float> left(static_cast<size_t>(n));
                std::vector<float> right(static_cast<size_t>(n));
                for (int i = 0; i < n; ++i)
                {
                    left[static_cast<size_t>(i)] = sineSample(440.0, i, 0.3f);
                    right[static_cast<size_t>(i)] = sineSample(660.0, i, 0.3f);
                }

                hp.processBlock(left.data(), right.data(), n, type, seal);

                std::string detailLeft, detailRight;
                const bool ok = finiteAndBounded(left, 1.0f, detailLeft)
                             && finiteAndBounded(right, 1.0f, detailRight);

                const std::string context = "type=" + std::to_string(static_cast<int>(type))
                                          + " seal=" + std::to_string(seal) + " ";
                BT_CHECK_MSG(ok, context + detailLeft + detailRight);
            }
        }
    }

    void testHeadphoneAcousticsEarbudClamp()
    {
        BlueToothDSP::HeadphoneAcoustics hp;
        hp.prepare(kSampleRate);

        const int n = 2048;
        std::vector<float> left(static_cast<size_t>(n));
        std::vector<float> right(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i)
        {
            left[static_cast<size_t>(i)] = sineSample(440.0, i, 4.0f);
            right[static_cast<size_t>(i)] = -sineSample(660.0, i, 4.0f);
        }

        hp.processBlock(left.data(), right.data(), n, BlueToothDSP::HeadphoneType::CheapEarbuds, 0.5f);

        std::string detailLeft, detailRight;
        BT_CHECK_MSG(finiteAndBounded(left, 1.0f, detailLeft), detailLeft);
        BT_CHECK_MSG(finiteAndBounded(right, 1.0f, detailRight), detailRight);

        const float peak = std::max(maxAbs(left), maxAbs(right));
        std::printf("    earbud clipped peak=%.6f\n", peak);
        BT_CHECK(peak >= 0.999f);
    }

    double measureBoneResponse(float freqHz, float seal)
    {
        BlueToothDSP::HeadphoneAcoustics hp;
        hp.prepare(kSampleRate);

        const int n = 9600;
        std::vector<float> left(static_cast<size_t>(n));
        std::vector<float> right(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i)
        {
            left[static_cast<size_t>(i)] = sineSample(freqHz, i, 0.3f);
            right[static_cast<size_t>(i)] = left[static_cast<size_t>(i)];
        }

        hp.processBlock(left.data(), right.data(), n, BlueToothDSP::HeadphoneType::BoneConduction, seal);

        for (const float v : left)
        {
            if (! std::isfinite(v))
                return std::nan("");
        }

        // Measure after the first 100 ms so the filters have settled.
        return rms(left, 4800, 9600);
    }

    void testHeadphoneAcousticsBoneConductionBandshape()
    {
        const double inputRms = 0.3 / std::sqrt(2.0);
        const double lowOut = measureBoneResponse(100.0f, 0.0f);
        const double midOut = measureBoneResponse(440.0f, 0.0f);

        std::printf("    bone conduction ratios: 100Hz=%.4f 440Hz=%.4f\n",
                    lowOut / inputRms, midOut / inputRms);

        BT_CHECK(std::isfinite(lowOut));
        BT_CHECK(std::isfinite(midOut));
        // 150 Hz high-pass (plus the 0.85 output scale) strongly attenuates 100 Hz...
        BT_CHECK(lowOut < 0.5 * inputRms);
        // ...while the 440 Hz passband survives the chain.
        BT_CHECK(midOut > 0.6 * inputRms);
    }

    struct TestCase
    {
        const char* name;
        void (*fn)();
    };
}

int main()
{
    const TestCase tests[] = {
        { "RF forced glitch",                     &testRFForcedGlitch },
        { "RF loss model properties",             &testRFLossModelProperties },
        { "JitterBuffer zero-drift identity",     &testJitterBufferZeroDriftIsIdentity },
        { "JitterBuffer warble finite/bounded",   &testJitterBufferWarbleFiniteBounded },
        { "JitterBuffer underrun finite/bounded", &testJitterBufferUnderrunFiniteBounded },
        { "PLC robot freeze",                     &testPacketLossConcealmentRobotFreeze },
        { "PLC frame repeat",                     &testPacketLossConcealmentFrameRepeat },
        { "PLC hard squelch",                     &testPacketLossConcealmentHardSquelch },
        { "SBC starvation & passband",            &testSBCFilterBankStarvationAndPassband },
        { "HFP CVSD",                             &testHandsFreeProfileCVSD },
        { "HFP mSBC",                             &testHandsFreeProfileMSBC },
        { "StereoDesync bypass & active",         &testStereoDesyncBypassAndActive },
        { "HeadphoneAcoustics flat identity",     &testHeadphoneAcousticsFlatIdentity },
        { "HeadphoneAcoustics profiles",          &testHeadphoneAcousticsProfilesFiniteBounded },
        { "HeadphoneAcoustics earbud clamp",      &testHeadphoneAcousticsEarbudClamp },
        { "HeadphoneAcoustics bone bandshape",    &testHeadphoneAcousticsBoneConductionBandshape },
    };

    for (const auto& test : tests)
    {
        const int failuresBefore = gFailures;
        std::printf("[ RUN      ] %s\n", test.name);

        try
        {
            test.fn();
        }
        catch (const std::exception& e)
        {
            ++gFailures;
            std::printf("    FAIL uncaught exception: %s\n", e.what());
        }
        catch (...)
        {
            ++gFailures;
            std::printf("    FAIL uncaught unknown exception\n");
        }

        std::printf("[ %s ] %s\n", (gFailures == failuresBefore) ? "       OK" : " FAILED  ", test.name);
    }

    std::printf("\nBlueToothRot DSP tests: %d checks, %d failure(s)\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}

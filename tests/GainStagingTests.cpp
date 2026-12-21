#include "PluginProcessor.h"
#include "params/ParameterIds.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <initializer_list>
#include <string>
#include <utility>

// Gain staging targets of the 2026-12 product review:
// - a fresh instance sits within 1 dB of bypass at the -18 dBFS RMS reference,
// - SANDWICH arrives near dry level for Peak Reduction 20-80 %,
// - CRUSH is audibly dirty on a hot signal, clean on a quiet one, and Input
//   never turns into a clean boost.
// Every case carries its full measurement table, so a failure shows the numbers.
namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    constexpr int numSamples = 4 * 48000;
    constexpr int measureStart = 3 * 48000; // last second: integer cycles of 1 kHz
    constexpr double toneHz = 1000.0;

    using Settings = std::initializer_list<std::pair<const char*, float>>;

    struct Measurement
    {
        double rmsDb = 0.0, peakDb = 0.0, h2Dbc = 0.0, h3Dbc = 0.0;
    };

    double toDb (double linear) { return 20.0 * std::log10 (std::max (linear, 1.0e-12)); }

    Measurement measure (double inputPeakDb, Settings settings)
    {
        MiserereAudioProcessor processor;

        for (const auto& [id, value] : settings)
        {
            auto* param = processor.apvts.getParameter (id);
            REQUIRE (param != nullptr);
            param->setValueNotifyingHost (param->convertTo0to1 (value));
        }

        processor.prepareToPlay (sampleRate, blockSize);

        juce::AudioBuffer<float> signal (2, numSamples);
        const auto amplitude = std::pow (10.0, inputPeakDb / 20.0);

        for (int i = 0; i < numSamples; ++i)
        {
            const auto value = static_cast<float> (amplitude * std::sin (juce::MathConstants<double>::twoPi * toneHz * i / sampleRate));
            signal.setSample (0, i, value);
            signal.setSample (1, i, value);
        }

        juce::MidiBuffer midi;

        for (int start = 0; start < numSamples; start += blockSize)
        {
            const auto length = std::min (blockSize, numSamples - start);
            juce::AudioBuffer<float> block (signal.getArrayOfWritePointers(), 2, start, length);
            processor.processBlock (block, midi);
        }

        const auto* data = signal.getReadPointer (0);
        const auto count = numSamples - measureStart;
        double sumOfSquares = 0.0, peak = 0.0;
        double re[3] {}, im[3] {};

        for (int i = measureStart; i < numSamples; ++i)
        {
            const auto x = static_cast<double> (data[i]);
            sumOfSquares += x * x;
            peak = std::max (peak, std::abs (x));

            for (int h = 0; h < 3; ++h)
            {
                const auto phase = juce::MathConstants<double>::twoPi * toneHz * (h + 1) * i / sampleRate;
                re[h] += x * std::cos (phase);
                im[h] += x * std::sin (phase);
            }
        }

        const auto magnitude = [&] (int h) { return std::hypot (re[h], im[h]); };

        return { toDb (std::sqrt (sumOfSquares / count)),
                 toDb (peak),
                 toDb (magnitude (1) / std::max (magnitude (0), 1.0e-12)),
                 toDb (magnitude (2) / std::max (magnitude (0), 1.0e-12)) };
    }

    std::string row (const std::string& label, double inputPeakDb, const Measurement& m)
    {
        return "\n" + label + " in " + std::to_string (inputPeakDb) + " dBFS pk -> rms " + std::to_string (m.rmsDb)
               + " pk " + std::to_string (m.peakDb) + " H2 " + std::to_string (m.h2Dbc) + " H3 " + std::to_string (m.h3Dbc);
    }

    // A sine's RMS sits 3.01 dB under its peak.
    constexpr double sineCrestDb = 3.0103;
    constexpr double referencePeakDb = -18.0 + sineCrestDb;
}

TEST_CASE ("A fresh instance is level-matched to bypass at the reference level", "[gain-staging]")
{
    std::string table;

    for (const auto peak : { -40.0, -30.0, referencePeakDb, -12.0, -6.0 })
        table += row ("default insert", peak, measure (peak, {}));

    INFO (table);
    CHECK (std::abs (measure (referencePeakDb, {}).rmsDb - (-18.0)) <= 1.0);
}

TEST_CASE ("SANDWICH arrives near dry level across Peak Reduction", "[gain-staging]")
{
    std::string table;
    double worst = 0.0;

    for (const auto peakReduction : { 20.0f, 40.0f, 60.0f, 80.0f })
    {
        const auto m = measure (referencePeakDb, { { ParamIDs::sandAudition, 1.0f },
                                                   { ParamIDs::sandLevel, 0.0f },
                                                   { ParamIDs::outTrim, 0.0f },
                                                   { ParamIDs::sandPeakRed, peakReduction } });
        table += row ("sand PR " + std::to_string (peakReduction), referencePeakDb, m);
        worst = std::max (worst, std::abs (m.rmsDb - (-18.0)));
    }

    INFO (table);
    CHECK (worst <= 2.0);
}

TEST_CASE ("CRUSH Input does not turn into a clean boost", "[gain-staging]")
{
    std::string table;
    double loudest = -200.0;

    for (const auto drive : { 0.0f, 12.0f, 24.0f, 36.0f, 48.0f })
    {
        const auto m = measure (-6.0, { { ParamIDs::crushAudition, 1.0f },
                                        { ParamIDs::crushLevel, 0.0f },
                                        { ParamIDs::outTrim, 0.0f },
                                        { ParamIDs::crushInput, drive } });
        table += row ("crush input " + std::to_string (drive), -6.0, m);
        loudest = std::max (loudest, m.peakDb);
    }

    INFO (table);
    CHECK (loudest <= -6.0);
}

TEST_CASE ("CRUSH is dirty on a hot signal and clean on a quiet one", "[gain-staging]")
{
    const Settings crushOnly { { ParamIDs::crushAudition, 1.0f },
                               { ParamIDs::crushLevel, 0.0f },
                               { ParamIDs::outTrim, 0.0f } };

    const auto hot = measure (-12.0, crushOnly);
    const auto quiet = measure (-48.0, crushOnly);
    const auto table = row ("crush hot", -12.0, hot) + row ("crush quiet", -48.0, quiet);

    INFO (table);
    CHECK (std::max (hot.h2Dbc, hot.h3Dbc) >= -34.0);
    CHECK (std::max (quiet.h2Dbc, quiet.h3Dbc) <= -50.0);
}

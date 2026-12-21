#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "params/ParameterIds.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

// Mono in / stereo out. The second output channel shares its buffer memory with
// the first sidechain channel, which is what the keyed case guards.
namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    constexpr int numBlocks = 200;

    void set (MiserereAudioProcessor& processor, const char* id, float value)
    {
        auto* param = processor.apvts.getParameter (id);
        REQUIRE (param != nullptr);
        param->setValueNotifyingHost (param->convertTo0to1 (value));
    }

    void useLayout (MiserereAudioProcessor& processor, bool monoIn, bool withKey)
    {
        juce::AudioProcessor::BusesLayout layout;
        layout.inputBuses.add (monoIn ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo());
        layout.inputBuses.add (withKey ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::disabled());
        layout.outputBuses.add (juce::AudioChannelSet::stereo());
        REQUIRE (processor.setBusesLayout (layout));
    }

    // Renders a 440 Hz tone; the key, if any, is a loud 90 Hz tone.
    juce::AudioBuffer<float> render (MiserereAudioProcessor& processor, bool monoIn, bool withKey)
    {
        processor.prepareToPlay (sampleRate, blockSize);

        const auto inputs = monoIn ? 1 : 2;
        const auto channels = juce::jmax (2, inputs + (withKey ? 1 : 0));
        juce::AudioBuffer<float> output (2, numBlocks * blockSize);
        juce::AudioBuffer<float> block (channels, blockSize);
        juce::MidiBuffer midi;

        for (int b = 0; b < numBlocks; ++b)
        {
            block.clear();

            for (int i = 0; i < blockSize; ++i)
            {
                const auto t = (b * blockSize + i) / sampleRate;
                const auto tone = static_cast<float> (0.25 * std::sin (juce::MathConstants<double>::twoPi * 440.0 * t));

                for (int channel = 0; channel < inputs; ++channel)
                    block.setSample (channel, i, tone);

                if (withKey)
                    block.setSample (inputs, i, static_cast<float> (0.9 * std::sin (juce::MathConstants<double>::twoPi * 90.0 * t)));
            }

            processor.processBlock (block, midi);

            for (int channel = 0; channel < 2; ++channel)
                output.copyFrom (channel, b * blockSize, block, channel, 0, blockSize);
        }

        return output;
    }

    float largestDifference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        float worst = 0.0f;

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < a.getNumSamples(); ++i)
                worst = juce::jmax (worst, std::abs (a.getSample (channel, i) - b.getSample (channel, i)));

        return worst;
    }
}

TEST_CASE ("Mono in renders like the same signal on both inputs, keyed or not", "[layout][mono-stereo]")
{
    for (const auto withKey : { false, true })
    {
        INFO ("with key = " << withKey);
        juce::AudioBuffer<float> results[2];

        for (const auto monoIn : { true, false })
        {
            MiserereAudioProcessor processor;
            useLayout (processor, monoIn, withKey);

            if (withKey)
            {
                set (processor, ParamIDs::directFetEnabled, 1.0f);
                set (processor, ParamIDs::directFetKeyExt, 1.0f);
            }

            results[monoIn ? 0 : 1] = render (processor, monoIn, withKey);
        }

        CHECK (largestDifference (results[0], results[1]) <= 1.0e-6f);
    }
}

TEST_CASE ("SPREAD widens a mono input", "[layout][mono-stereo][spread]")
{
    MiserereAudioProcessor processor;
    useLayout (processor, true, false);
    set (processor, ParamIDs::spreadAudition, 1.0f);
    set (processor, ParamIDs::spreadLevel, 0.0f);

    const auto output = render (processor, true, false);
    double side = 0.0, left = 0.0;

    for (int i = output.getNumSamples() / 2; i < output.getNumSamples(); ++i)
    {
        const double l = output.getSample (0, i), r = output.getSample (1, i);
        side += (l - r) * (l - r);
        left += l * l;
    }

    REQUIRE (left > 0.0);
    INFO ("side/left energy = " << side / left);
    CHECK (side / left > 0.1);
}

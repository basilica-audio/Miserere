#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "dsp/DeEsser.h"
#include "params/ParameterIds.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>

// Issue #57. Hosts are not obliged to call reset() after a glitch, so none of
// these cases does: the plugin has to recover by itself, and "recovered" means
// matching an instance that never saw the bad samples, not merely being finite.
namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParam (MiserereAudioProcessor& processor, const char* id, float realValue)
    {
        auto* param = processor.apvts.getParameter (id);
        REQUIRE (param != nullptr);
        param->setValueNotifyingHost (param->convertTo0to1 (realValue));
    }

    void bringUpAllBusses (MiserereAudioProcessor& processor)
    {
        setParam (processor, ParamIDs::crushLevel, 0.0f);
        setParam (processor, ParamIDs::sandLevel, 0.0f);
        setParam (processor, ParamIDs::spreadLevel, 0.0f);
        setParam (processor, ParamIDs::slapLevel, 0.0f);
        setParam (processor, ParamIDs::sandPeakRed, 60.0f);
        setParam (processor, ParamIDs::directFetEnabled, 1.0f);
        setParam (processor, ParamIDs::directEqHpfEnabled, 1.0f);
        setParam (processor, ParamIDs::directDeessPreEnabled, 1.0f);
        setParam (processor, ParamIDs::directDeessPostEnabled, 1.0f);
    }

    void processSine (MiserereAudioProcessor& processor, juce::AudioBuffer<float>& buffer, int block)
    {
        juce::MidiBuffer midi;
        TestHelpers::fillWithSine (buffer, sampleRate, 440.0, 0.5f, block * blockSize);
        processor.processBlock (buffer, midi);
    }

    void processConstant (MiserereAudioProcessor& processor, juce::AudioBuffer<float>& buffer, float value)
    {
        juce::MidiBuffer midi;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            juce::FloatVectorOperations::fill (buffer.getWritePointer (channel), value, buffer.getNumSamples());

        processor.processBlock (buffer, midi);
    }
}

TEST_CASE ("A NaN or Inf block leaves no trace, without a reset()", "[robustness][nan][recovery]")
{
    for (const auto poison : { std::numeric_limits<float>::quiet_NaN(),
                               std::numeric_limits<float>::infinity(),
                               -std::numeric_limits<float>::infinity() })
    {
        INFO ("poison = " << poison);

        MiserereAudioProcessor poisoned, reference;

        for (auto* processor : { &poisoned, &reference })
        {
            bringUpAllBusses (*processor);
            processor->prepareToPlay (sampleRate, blockSize);
        }

        juce::AudioBuffer<float> a (2, blockSize), b (2, blockSize);

        for (int block = 0; block < 8; ++block)
        {
            processSine (poisoned, a, block);
            processSine (reference, b, block);
        }

        processConstant (poisoned, a, poison);
        processConstant (reference, b, 0.0f);
        CHECK (TestHelpers::allSamplesFinite (a));

        // 64 blocks cover the Slap delay time, where the latch used to start.
        for (int block = 9; block < 73; ++block)
        {
            processSine (poisoned, a, block);
            processSine (reference, b, block);

            REQUIRE (TestHelpers::allSamplesFinite (a));
            REQUIRE (TestHelpers::rms (a) > 0.01);

            for (int channel = 0; channel < 2; ++channel)
                for (int sample = 0; sample < blockSize; ++sample)
                    REQUIRE (std::abs (a.getSample (channel, sample) - b.getSample (channel, sample)) < 1.0e-3f);
        }
    }
}

TEST_CASE ("Overflow inside the chain resets the DSP state", "[robustness][nan][recovery]")
{
    MiserereAudioProcessor poisoned, reference;

    for (auto* processor : { &poisoned, &reference })
    {
        bringUpAllBusses (*processor);
        setParam (*processor, ParamIDs::inTrim, 12.0f); // FLT_MAX * +12 dB is Inf
        processor->prepareToPlay (sampleRate, blockSize);
    }

    juce::AudioBuffer<float> a (2, blockSize), b (2, blockSize);

    for (int block = 0; block < 8; ++block)
        processSine (poisoned, a, block);

    for (int channel = 0; channel < 2; ++channel)
        juce::FloatVectorOperations::fill (a.getWritePointer (channel), std::numeric_limits<float>::max(), blockSize);

    juce::MidiBuffer midi;
    poisoned.processBlock (a, midi);
    CHECK (TestHelpers::allSamplesFinite (a));

    // The reference starts fresh here, which is what the reset must amount to.
    for (int block = 9; block < 105; ++block)
    {
        processSine (poisoned, a, block);
        processSine (reference, b, block);
        REQUIRE (TestHelpers::allSamplesFinite (a));
    }

    CHECK (TestHelpers::rms (a) > 0.01);

    for (int channel = 0; channel < 2; ++channel)
        for (int sample = 0; sample < blockSize; ++sample)
            REQUIRE (std::abs (a.getSample (channel, sample) - b.getSample (channel, sample)) < 1.0e-3f);
}

TEST_CASE ("A bad sidechain key does not leave the Direct FET shut", "[robustness][nan][recovery][sidechain]")
{
    for (const auto poison : { std::numeric_limits<float>::quiet_NaN(),
                               std::numeric_limits<float>::infinity(),
                               1.0e30f })
    {
        INFO ("poison = " << poison);

        MiserereAudioProcessor processor;

        juce::AudioProcessor::BusesLayout layout;
        layout.inputBuses.add (juce::AudioChannelSet::stereo());
        layout.inputBuses.add (juce::AudioChannelSet::stereo());
        layout.outputBuses.add (juce::AudioChannelSet::stereo());
        REQUIRE (processor.setBusesLayout (layout));

        setParam (processor, ParamIDs::directFetEnabled, 1.0f);
        setParam (processor, ParamIDs::directFetKeyExt, 1.0f);
        processor.prepareToPlay (sampleRate, blockSize);

        juce::AudioBuffer<float> buffer (4, blockSize);
        juce::AudioBuffer<float> audio (buffer.getArrayOfWritePointers(), 2, blockSize);
        juce::AudioBuffer<float> key (buffer.getArrayOfWritePointers() + 2, 2, blockSize);
        juce::MidiBuffer midi;

        for (int block = 0; block < 65; ++block)
        {
            TestHelpers::fillWithSine (audio, sampleRate, 440.0, 0.5f, block * blockSize);

            for (int channel = 0; channel < 2; ++channel)
                juce::FloatVectorOperations::fill (key.getWritePointer (channel), block == 0 ? poison : 0.0f, blockSize);

            processor.processBlock (buffer, midi);
            REQUIRE (TestHelpers::allSamplesFinite (audio));
        }

        CHECK (TestHelpers::rms (audio) > 0.1);
    }
}

TEST_CASE ("DeEsser: an overflowing sample does not pin the reduction", "[robustness][nan][recovery][deesser]")
{
    juce::dsp::ProcessSpec spec { sampleRate, blockSize, 1 };

    DeEsser deesser;
    deesser.setThresholdDb (-24.0f);
    deesser.prepare (spec);

    juce::AudioBuffer<float> buffer (1, blockSize);
    juce::dsp::AudioBlock<float> block (buffer);

    juce::FloatVectorOperations::fill (buffer.getWritePointer (0), 0.0f, blockSize);
    buffer.setSample (0, 0, 1.0e30f);
    deesser.process (block);

    // 100 Hz is far below the detector band, so a healthy envelope releases
    // to no reduction at all.
    for (int i = 0; i < 64; ++i)
    {
        TestHelpers::fillWithSine (buffer, sampleRate, 100.0, 0.05f, i * blockSize);
        deesser.process (block);
    }

    CHECK (deesser.getCurrentGainReductionDb() < 0.01f);
}

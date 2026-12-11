#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "params/ParameterIds.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

// setStateInformation() parses whatever the host hands it (issue #58).
namespace
{
    std::vector<float> parameterValues (MiserereAudioProcessor& processor)
    {
        std::vector<float> values;

        for (auto* parameter : processor.getParameters())
            values.push_back (parameter->getValue());

        return values;
    }

    juce::MemoryBlock toChunk (const juce::String& xmlText)
    {
        const auto xml = juce::parseXML (xmlText);
        REQUIRE (xml != nullptr);

        juce::MemoryBlock chunk;
        juce::AudioProcessor::copyXmlToBinary (*xml, chunk);
        return chunk;
    }

    void dirty (MiserereAudioProcessor& processor)
    {
        auto* trim = processor.apvts.getParameter (ParamIDs::inTrim);
        REQUIRE (trim != nullptr);
        trim->setValueNotifyingHost (trim->convertTo0to1 (6.0f));
    }

    void requireRenders (MiserereAudioProcessor& processor)
    {
        processor.prepareToPlay (48000.0, 512);
        juce::AudioBuffer<float> buffer (2, 512);
        juce::MidiBuffer midi;
        TestHelpers::fillWithSine (buffer, 48000.0, 440.0, 0.5f);
        processor.processBlock (buffer, midi);
        CHECK (TestHelpers::allSamplesFinite (buffer));
        CHECK (TestHelpers::rms (buffer) > 0.01);
    }
}

TEST_CASE ("State: unreadable or foreign chunks leave every parameter alone", "[state][hostile]")
{
    MiserereAudioProcessor processor;
    dirty (processor);
    const auto before = parameterValues (processor);

    juce::MemoryBlock valid;
    processor.getStateInformation (valid);

    processor.setStateInformation (nullptr, 0);
    processor.setStateInformation (valid.getData(), 1);
    processor.setStateInformation (valid.getData(), static_cast<int> (valid.getSize() / 2));

    const auto foreign = toChunk ("<Other><PARAM id=\"in_trim\" value=\"-12\"/></Other>");
    processor.setStateInformation (foreign.getData(), static_cast<int> (foreign.getSize()));

    CHECK (parameterValues (processor) == before);
    requireRenders (processor);
}

TEST_CASE ("State: oversized and deeply nested chunks do not crash", "[state][hostile]")
{
    MiserereAudioProcessor processor;
    const auto root = processor.apvts.state.getType().toString();

    juce::String many = "<" + root + ">";

    for (int i = 0; i < 10000; ++i)
        many << "<PARAM id=\"in_trim\" value=\"1\"/>";

    many << "</" << root << ">";

    juce::String deep = "<" + root + ">";

    for (int i = 0; i < 5000; ++i)
        deep << "<N>";

    for (int i = 0; i < 5000; ++i)
        deep << "</N>";

    deep << "</" << root << ">";

    for (const auto& text : { many, deep })
    {
        // Built by hand: the XML parser's own limits are part of what is under test.
        juce::MemoryOutputStream stream;
        stream.writeInt (0x21324356); // copyXmlToBinary's magic number
        stream.writeInt (static_cast<int> (text.getNumBytesAsUTF8()));
        stream << text;
        stream.writeByte (0);

        processor.setStateInformation (stream.getData(), static_cast<int> (stream.getDataSize()));
    }

    requireRenders (processor);
}

TEST_CASE ("State: non-finite parameter values load as defaults", "[state][hostile][nan]")
{
    for (const auto* value : { "nan", "inf", "-inf", "1e999" })
    {
        INFO ("value = " << value);

        MiserereAudioProcessor processor;
        dirty (processor);

        const auto root = processor.apvts.state.getType().toString();
        const auto chunk = toChunk ("<" + root + "><PARAM id=\"in_trim\" value=\"" + value + "\"/></" + root + ">");
        processor.setStateInformation (chunk.getData(), static_cast<int> (chunk.getSize()));

        auto* trim = processor.apvts.getParameter (ParamIDs::inTrim);
        CHECK (trim->getValue() == Catch::Approx (trim->getDefaultValue()));
        requireRenders (processor);
    }
}

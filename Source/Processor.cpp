#include "Processor.h"

VocalSplitProcessor::VocalSplitProcessor()
    : AudioProcessor(BusesProperties().withInput("Input", juce::AudioChannelSet::stereo(), true)
                                     .withOutput("Output", juce::AudioChannelSet::stereo(), true))
{
}

bool VocalSplitProcessor::isBusesLayoutSupported(const BusesLayout& layout) const
{
    const auto input = layout.getMainInputChannelSet();
    return input == layout.getMainOutputChannelSet()
        && (input == juce::AudioChannelSet::mono() || input == juce::AudioChannelSet::stereo());
}

void VocalSplitProcessor::getStateInformation(juce::MemoryBlock& data)
{
    juce::XmlElement state("YodoVocalSplitEditor");
    state.setAttribute("threshold", threshold.load());
    copyXmlToBinary(state, data);
}

void VocalSplitProcessor::setStateInformation(const void* bytes, int size)
{
    if (const auto state = getXmlFromBinary(bytes, size))
        if (state->hasTagName("YodoVocalSplitEditor"))
            threshold.store(juce::jlimit(0, 100, state->getIntAttribute("threshold", 60)));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new VocalSplitProcessor;
}

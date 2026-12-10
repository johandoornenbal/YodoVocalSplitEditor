#pragma once

#include <JuceHeader.h>
#include "VocalDetector.h"

class ReaperTrack final : public juce::VST3ClientExtensions
{
public:
    ReaperTrack();
    ~ReaperTrack() override;
    void setIHostApplication(Steinberg::FUnknown*) override;

    struct Candidate
    {
        juce::String itemGuid;
        vocals::Detection event;
        bool included = true;
    };

    class Scan
    {
    public:
        ~Scan();
        bool tick();
        double progress() const;
        bool isCurrent() const;
        bool locate(double position) const;
        const juce::String& error() const;
        const std::vector<Candidate>& results() const;
        juce::String split(const std::vector<const Candidate*>& accepted);

    private:
        friend class ReaperTrack;
        struct State;
        explicit Scan(std::unique_ptr<State>);
        std::unique_ptr<State> state;
    };

    juce::String trackName() const;
    std::unique_ptr<Scan> startScan(juce::String& error) const;

private:
    struct Host;
    std::shared_ptr<Host> getHost() const;
    mutable juce::CriticalSection lock;
    std::shared_ptr<Host> host;
};

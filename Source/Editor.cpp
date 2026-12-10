#include "Processor.h"

namespace
{
const juce::Colour background{0xff191c1b};
const juce::Colour panel{0xff242928};
const juce::Colour gold{0xffe6b461};
const juce::Colour cream{0xfff3ead6};

juce::String kindName(vocals::Kind kind)
{
    switch (kind)
    {
        case vocals::Kind::breath: return "Breath";
        case vocals::Kind::click: return "Click";
        case vocals::Kind::mouthNoise: return "Mouth noise";
    }
    return {};
}

class VocalSplitEditor final : public juce::AudioProcessorEditor,
                               private juce::Timer, private juce::ListBoxModel
{
public:
    explicit VocalSplitEditor(VocalSplitProcessor& processor)
        : AudioProcessorEditor(processor), plugin(processor)
    {
        for (auto* label : { &title, &trackName, &thresholdLabel, &status, &summary })
        {
            label->setColour(juce::Label::textColourId, cream);
            addAndMakeVisible(*label);
        }
        title.setFont(juce::FontOptions(22.0f));
        title.setText(JucePlugin_Name, juce::dontSendNotification);
        thresholdLabel.setText("Minimum confidence", juce::dontSendNotification);
        summary.setJustificationType(juce::Justification::centredRight);
        configure(scanButton, "Scan Track", [this] { scanOrCancel(); });
        configure(locateButton, "Locate", [this] { locate(); });
        configure(includeButton, "Skip", [this] { toggleCandidate(); });
        configure(splitButton, "Split Accepted", [this] { apply(); });
        splitButton.setColour(juce::TextButton::buttonColourId, gold);
        splitButton.setColour(juce::TextButton::textColourOffId, background);

        threshold.setSliderStyle(juce::Slider::LinearHorizontal);
        threshold.setTextBoxStyle(juce::Slider::TextBoxRight, false, 48, 24);
        threshold.setRange(0, 100, 1);
        threshold.setValue(plugin.threshold.load(), juce::dontSendNotification);
        threshold.setColour(juce::Slider::trackColourId, gold);
        threshold.setColour(juce::Slider::thumbColourId, gold);
        threshold.setColour(juce::Slider::textBoxTextColourId, cream);
        threshold.setColour(juce::Slider::textBoxOutlineColourId, panel);
        threshold.setName("Minimum confidence");
        threshold.onValueChange = [this]
        {
            plugin.threshold.store(static_cast<int>(threshold.getValue()));
            filter();
        };
        addAndMakeVisible(threshold);

        results.setModel(this);
        results.setRowHeight(33);
        results.setColour(juce::ListBox::backgroundColourId, panel);
        results.setName("Detected vocal artifacts");
        addAndMakeVisible(results);

        setResizable(true, true);
        setResizeLimits(530, 355, 1400, 1000);
        setSize(650, 435);
        refreshTrack();
        refreshControls();
        startTimerHz(30);
    }

    ~VocalSplitEditor() override
    {
        stopTimer();
        results.setModel(nullptr);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(background);
        auto bounds = results.getBounds();
        auto header = bounds.withY(bounds.getY() - 25).withHeight(25);
        g.setColour(panel.brighter(0.08f));
        g.fillRect(header);
        g.setColour(cream.withAlpha(0.72f));
        g.setFont(juce::FontOptions(13.0f));
        drawColumns(g, header, "Use", "Artifact", "Start (s)", "End (s)", "Confidence");
    }

    void resized() override
    {
        auto body = getLocalBounds().reduced(18, 14);
        auto top = body.removeFromTop(34);
        scanButton.setBounds(top.removeFromRight(112).reduced(0, 2));
        title.setBounds(top);
        trackName.setBounds(body.removeFromTop(24));
        body.removeFromTop(6);

        auto filters = body.removeFromTop(28);
        thresholdLabel.setBounds(filters.removeFromLeft(135));
        threshold.setBounds(filters.removeFromLeft(175));
        summary.setBounds(filters);

        body.removeFromTop(36);
        auto footer = body.removeFromBottom(32);
        splitButton.setBounds(footer.removeFromRight(122));
        includeButton.setBounds(footer.removeFromLeft(84));
        footer.removeFromLeft(8);
        locateButton.setBounds(footer.removeFromLeft(84));
        body.removeFromBottom(6);
        status.setBounds(body.removeFromBottom(30));
        results.setBounds(body);
    }

private:
    void configure(juce::TextButton& button, const juce::String& text, std::function<void()> action)
    {
        button.setButtonText(text);
        button.onClick = std::move(action);
        button.setColour(juce::TextButton::buttonColourId, panel.brighter(0.1f));
        button.setColour(juce::TextButton::textColourOffId, cream);
        addAndMakeVisible(button);
    }

    static void drawColumns(juce::Graphics& g, juce::Rectangle<int> row, const juce::String& use,
                            const juce::String& kind, const juce::String& start, const juce::String& end,
                            const juce::String& confidence)
    {
        row.reduce(10, 0);
        g.drawText(use, row.removeFromLeft(52), juce::Justification::centredLeft);
        g.drawText(confidence, row.removeFromRight(87), juce::Justification::centredRight);
        g.drawText(end, row.removeFromRight(76), juce::Justification::centredRight);
        g.drawText(start, row.removeFromRight(76), juce::Justification::centredRight);
        g.drawText(kind, row, juce::Justification::centredLeft);
    }

    void refreshTrack()
    {
        const auto name = plugin.track.trackName();
        scanButton.setEnabled(scanning || name.isNotEmpty());
        trackName.setText(name.isNotEmpty() ? name : "Open as FX on a REAPER audio track",
                          juce::dontSendNotification);
    }

    void setStatus(const juce::String& text)
    {
        status.setText(text, juce::dontSendNotification);
    }

    void scanOrCancel()
    {
        candidateList.clear();
        if (scanning)
        {
            session.reset();
            scanning = false;
            setStatus("Scan cancelled.");
        }
        else
        {
            juce::String error;
            session = plugin.track.startScan(error);
            scanning = session != nullptr;
            setStatus(scanning ? "Scanning audio items..." : error);
        }
        scanButton.setButtonText(scanning ? "Cancel" : "Scan Track");
        filter();
    }

    void timerCallback() override
    {
        refreshTrack();
        const auto savedThreshold = plugin.threshold.load();
        if (threshold.getValue() != savedThreshold)
        {
            threshold.setValue(savedThreshold, juce::dontSendNotification);
            filter();
        }
        if (!scanning)
        {
            if (session && !session->isCurrent())
            {
                session.reset();
                candidateList.clear();
                filter();
                setStatus("The project changed. Scan the track again.");
            }
            return;
        }

        if (!session->tick())
        {
            setStatus("Scanning audio items... " + juce::String(static_cast<int>(session->progress() * 100)) + "%");
            return;
        }

        scanning = false;
        scanButton.setButtonText("Scan Track");
        if (session->error().isNotEmpty())
        {
            setStatus(session->error());
            session.reset();
        }
        else
        {
            candidateList = session->results();
            setStatus(candidateList.empty() ? "No candidates found." : "Review the ranges before splitting.");
        }
        filter();
    }

    int getNumRows() override { return static_cast<int>(visible.size()); }

    void paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (!juce::isPositiveAndBelow(row, getNumRows()))
            return;
        const auto& candidate = candidateList[visible[row]];
        if (selected)
            g.fillAll(gold.withAlpha(0.20f));
        else if (row % 2 != 0)
            g.fillAll(background.withAlpha(0.36f));
        g.setColour(cream.withAlpha(candidate.included ? 1.0f : 0.52f));
        g.setFont(juce::FontOptions(14.0f));
        drawColumns(g, { 0, 0, width, height },
                    candidate.included ? "Yes" : "No", kindName(candidate.event.kind),
                    juce::String(candidate.event.start, 3), juce::String(candidate.event.end, 3),
                    juce::String(candidate.event.score) + " / 100");
    }

    void listBoxItemDoubleClicked(int, const juce::MouseEvent&) override { locate(); }
    void returnKeyPressed(int) override { locate(); }
    void selectedRowsChanged(int) override { refreshControls(); }

    void locate()
    {
        const auto row = results.getSelectedRow();
        if (session && juce::isPositiveAndBelow(row, getNumRows()))
            session->locate(candidateList[visible[row]].event.start);
    }

    void toggleCandidate()
    {
        const auto row = results.getSelectedRow();
        if (!juce::isPositiveAndBelow(row, getNumRows()))
            return;
        auto& current = candidateList[visible[row]];
        current.included = !current.included;
        results.repaintRow(row);
        refreshControls();
    }

    void filter()
    {
        results.deselectAllRows();
        visible.clear();
        for (std::size_t i = 0; i < candidateList.size(); ++i)
            if (candidateList[i].event.score >= threshold.getValue())
                visible.push_back(i);
        results.updateContent();
        results.repaint();
        refreshControls();
    }

    void refreshControls()
    {
        const auto row = results.getSelectedRow();
        const bool selected = juce::isPositiveAndBelow(row, getNumRows());
        int accepted = 0;
        for (auto index : visible)
            if (candidateList[index].included)
                ++accepted;
        locateButton.setEnabled(selected);
        includeButton.setEnabled(selected);
        includeButton.setButtonText(selected && !candidateList[visible[row]].included ? "Include" : "Skip");
        splitButton.setEnabled(session && !scanning && accepted > 0);
        summary.setText(session && !scanning ? juce::String(accepted) + " accepted" : juce::String(),
                        juce::dontSendNotification);
    }

    void apply()
    {
        if (!session || scanning)
            return;
        std::vector<const ReaperTrack::Candidate*> accepted;
        for (auto index : visible)
            if (candidateList[index].included)
                accepted.push_back(&candidateList[index]);

        const auto message = session->split(accepted);
        if (!session->isCurrent())
        {
            session.reset();
            candidateList.clear();
            filter();
        }
        setStatus(message);
    }

    VocalSplitProcessor& plugin;
    std::unique_ptr<ReaperTrack::Scan> session;
    bool scanning = false;
    std::vector<ReaperTrack::Candidate> candidateList;
    std::vector<std::size_t> visible;
    juce::Label title, trackName, thresholdLabel, status, summary;
    juce::TextButton scanButton, locateButton, includeButton, splitButton;
    juce::Slider threshold;
    juce::ListBox results;
};
}

juce::AudioProcessorEditor* VocalSplitProcessor::createEditor()
{
    return new VocalSplitEditor(*this);
}

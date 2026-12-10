#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include "PluginProcessor.h"

//==============================================================================
// The 4 x 4 grid of pads
class PadGrid : public juce::Component
{
public:
    explicit PadGrid (ShivakmaxProcessor& p) : proc (p) {}

    std::function<void (int)> onSelect;
    int selected = 0;

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;

private:
    juce::Rectangle<float> padBounds (int index) const;
    int padAt (juce::Point<int> p) const;

    ShivakmaxProcessor& proc;
    int held = -1;
};

//==============================================================================
class ShivakmaxEditor : public juce::AudioProcessorEditor,
                      public juce::FileDragAndDropTarget,
                      private juce::Timer
{
public:
    explicit ShivakmaxEditor (ShivakmaxProcessor&);
    ~ShivakmaxEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

private:
    void timerCallback() override;
    void chooseFile();
    void selectPad (int pad);

    ShivakmaxProcessor& audioProcessor;

    juce::TextButton loadButton   { "LOAD LOOP" };
    juce::TextButton exportButton { "EXPORT ALL" };
    juce::Label statusLabel;

    double progressValue = 0.0;
    juce::ProgressBar progressBar { progressValue };

    PadGrid grid;

    juce::Label padTitle;
    juce::Slider gainSlider, pitchSlider;
    juce::Label gainLabel, pitchLabel;
    juce::ToggleButton reverseToggle { "Reverse" };
    juce::Label helpLabel;

    std::unique_ptr<juce::FileChooser> chooser;
    int selectedPad = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ShivakmaxEditor)
};

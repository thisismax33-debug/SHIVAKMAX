#include "PluginEditor.h"

namespace
{
    const juce::Colour kBg      (0xFF0F1114);
    const juce::Colour kPanel   (0xFF1A1D22);
    const juce::Colour kAccent  (0xFF9BFF00);

    juce::Colour rowColour (int pad)
    {
        switch (pad / 4)
        {
            case 0:  return juce::Colour (0xFFFF8A00);   // kicks
            case 1:  return juce::Colour (0xFFFF2D95);   // snares
            case 2:  return juce::Colour (0xFF9BFF00);   // hats
            default: return juce::Colour (0xFF18C8FF);   // melody / other
        }
    }
}

//==============================================================================
juce::Rectangle<float> PadGrid::padBounds (int index) const
{
    const float gap = 8.0f;
    const float w = ((float) getWidth()  - gap * 3.0f) / 4.0f;
    const float h = ((float) getHeight() - gap * 3.0f) / 4.0f;
    const int col = index % 4, row = index / 4;
    return { (float) col * (w + gap), (float) row * (h + gap), w, h };
}

int PadGrid::padAt (juce::Point<int> p) const
{
    for (int i = 0; i < ShivakmaxProcessor::kNumPads; ++i)
        if (padBounds (i).contains (p.toFloat())) return i;
    return -1;
}

void PadGrid::paint (juce::Graphics& g)
{
    for (int i = 0; i < ShivakmaxProcessor::kNumPads; ++i)
    {
        const auto r = padBounds (i);
        const bool has = proc.padHasSample (i);
        const auto col = rowColour (i);

        float flash = proc.padFlash[(size_t) i].load();
        if (flash > 0.0f) proc.padFlash[(size_t) i].store (juce::jmax (0.0f, flash - 0.08f));

        g.setColour (has ? col.withAlpha (0.14f + 0.55f * flash) : juce::Colour (0xFF1E2227));
        g.fillRoundedRectangle (r, 8.0f);

        g.setColour (i == selected ? juce::Colours::white : (has ? col : juce::Colour (0xFF3A4048)));
        g.drawRoundedRectangle (r.reduced (1.0f), 8.0f, i == selected ? 2.5f : 1.5f);

        if (has)
        {
            const auto thumb = proc.getPadThumbnail (i);
            if (! thumb.empty())
            {
                const auto area = r.reduced (10.0f, 0.0f).withTrimmedTop (r.getHeight() * 0.3f).withTrimmedBottom (r.getHeight() * 0.18f);
                const float cy = area.getCentreY();
                const float step = area.getWidth() / (float) thumb.size();
                g.setColour (col);
                for (size_t k = 0; k < thumb.size(); ++k)
                {
                    const float hh = juce::jmax (1.0f, thumb[k] * area.getHeight());
                    g.fillRect (area.getX() + (float) k * step, cy - hh * 0.5f, juce::jmax (1.0f, step - 1.0f), hh);
                }
            }
            g.setColour (juce::Colours::white);
            g.setFont (juce::Font (13.0f, juce::Font::bold));
            g.drawText (proc.getPadName (i), r.reduced (8.0f, 5.0f).withHeight (18.0f), juce::Justification::left);
        }
        else
        {
            g.setColour (juce::Colour (0xFF5A626C));
            g.setFont (juce::Font (12.0f));
            g.drawText ("EMPTY", r, juce::Justification::centred);
        }

        g.setColour (juce::Colour (0xFF8A939E));
        g.setFont (juce::Font (11.0f));
        g.drawText (juce::MidiMessage::getMidiNoteName (ShivakmaxProcessor::kFirstNote + i, true, true, 5),
                    r.reduced (8.0f, 5.0f), juce::Justification::bottomRight);
    }
}

void PadGrid::mouseDown (const juce::MouseEvent& e)
{
    const int i = padAt (e.getPosition());
    if (i < 0) return;
    selected = i;
    held = i;
    if (onSelect) onSelect (i);
    proc.keyboardState.noteOn (1, ShivakmaxProcessor::kFirstNote + i, 0.85f);
    repaint();
}

void PadGrid::mouseUp (const juce::MouseEvent&)
{
    if (held >= 0)
    {
        proc.keyboardState.noteOff (1, ShivakmaxProcessor::kFirstNote + held, 0.0f);
        held = -1;
    }
}

//==============================================================================
ShivakmaxEditor::ShivakmaxEditor (ShivakmaxProcessor& p)
    : juce::AudioProcessorEditor (&p), audioProcessor (p), grid (p)
{
    setSize (820, 520);

    addAndMakeVisible (loadButton);
    addAndMakeVisible (exportButton);
    loadButton.setColour (juce::TextButton::buttonColourId, kAccent);
    loadButton.setColour (juce::TextButton::textColourOffId, juce::Colours::black);
    exportButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xFFFF2D95));
    exportButton.setColour (juce::TextButton::textColourOffId, juce::Colours::black);
    loadButton.onClick   = [this] { chooseFile(); };
    exportButton.onClick = [this]
    {
        const auto folder = audioProcessor.exportAll();
        if (folder != juce::File())
        {
            folder.revealToUser();
        }
    };

    addAndMakeVisible (statusLabel);
    statusLabel.setColour (juce::Label::textColourId, juce::Colour (0xFFC8D0D8));
    statusLabel.setFont (juce::Font (13.0f));

    addAndMakeVisible (progressBar);
    progressBar.setColour (juce::ProgressBar::foregroundColourId, kAccent);

    addAndMakeVisible (grid);
    grid.onSelect = [this] (int pad) { selectPad (pad); };

    addAndMakeVisible (padTitle);
    padTitle.setFont (juce::Font (16.0f, juce::Font::bold));
    padTitle.setColour (juce::Label::textColourId, juce::Colours::white);

    auto setupSlider = [this] (juce::Slider& s, juce::Label& l, const juce::String& name, double lo, double hi, const juce::String& suffix)
    {
        addAndMakeVisible (s);
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 20);
        s.setRange (lo, hi, 0.1);
        s.setTextValueSuffix (suffix);
        s.setColour (juce::Slider::thumbColourId, kAccent);
        s.setColour (juce::Slider::trackColourId, juce::Colour (0xFF4A5560));
        addAndMakeVisible (l);
        l.setText (name, juce::dontSendNotification);
        l.setColour (juce::Label::textColourId, juce::Colour (0xFF8A939E));
    };
    setupSlider (gainSlider,  gainLabel,  "GAIN",  -24.0, 12.0, " dB");
    setupSlider (pitchSlider, pitchLabel, "PITCH", -12.0, 12.0, " st");

    gainSlider.onValueChange = [this]
    {
        audioProcessor.padGainDb[(size_t) selectedPad].store ((float) gainSlider.getValue());
    };
    pitchSlider.onValueChange = [this]
    {
        audioProcessor.padPitch[(size_t) selectedPad].store ((float) pitchSlider.getValue());
    };

    addAndMakeVisible (reverseToggle);
    reverseToggle.setColour (juce::ToggleButton::textColourId, juce::Colours::white);
    reverseToggle.onClick = [this]
    {
        audioProcessor.padReverse[(size_t) selectedPad].store (reverseToggle.getToggleState());
    };

    addAndMakeVisible (helpLabel);
    helpLabel.setFont (juce::Font (12.0f));
    helpLabel.setColour (juce::Label::textColourId, juce::Colour (0xFF6C757F));
    helpLabel.setJustificationType (juce::Justification::topLeft);
    helpLabel.setText ("Pads play on MIDI notes C3 to D#4 (36 to 51).\n"
                       "Top row = kicks, then snares, hats, melody/other.\n"
                       "EXPORT ALL saves the samples and full stems to\n"
                       "Documents / SHIVAKMAX Export.",
                       juce::dontSendNotification);

    selectPad (0);
    startTimerHz (30);
}

ShivakmaxEditor::~ShivakmaxEditor()
{
    stopTimer();
}

void ShivakmaxEditor::selectPad (int pad)
{
    selectedPad = pad;
    grid.selected = pad;
    const auto name = audioProcessor.getPadName (pad);
    padTitle.setText (name.isEmpty() ? "PAD " + juce::String (pad + 1) + "  (empty)" : name, juce::dontSendNotification);
    gainSlider.setValue (audioProcessor.padGainDb[(size_t) pad].load(), juce::dontSendNotification);
    pitchSlider.setValue (audioProcessor.padPitch[(size_t) pad].load(), juce::dontSendNotification);
    reverseToggle.setToggleState (audioProcessor.padReverse[(size_t) pad].load(), juce::dontSendNotification);
    grid.repaint();
}

void ShivakmaxEditor::timerCallback()
{
    statusLabel.setText (audioProcessor.getStatusText(), juce::dontSendNotification);

    const bool busy = audioProcessor.isBusy();
    progressValue = (double) audioProcessor.getProgress();
    progressBar.setVisible (busy);
    loadButton.setEnabled (! busy);
    exportButton.setEnabled (! busy);

    // keep the title in step with the selected pad (names appear after a load)
    const auto name = audioProcessor.getPadName (selectedPad);
    const auto wanted = name.isEmpty() ? "PAD " + juce::String (selectedPad + 1) + "  (empty)" : name;
    if (padTitle.getText() != wanted) padTitle.setText (wanted, juce::dontSendNotification);

    grid.repaint();
}

void ShivakmaxEditor::chooseFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose a loop", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.ogg");
    juce::Component::SafePointer<ShivakmaxEditor> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe] (const juce::FileChooser& fc)
                          {
                              const auto f = fc.getResult();
                              if (safe != nullptr && f.existsAsFile())
                                  safe->audioProcessor.loadAndSeparate (f);
                          });
}

bool ShivakmaxEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;ogg")) return true;
    return false;
}

void ShivakmaxEditor::filesDropped (const juce::StringArray& files, int, int)
{
    for (auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;ogg"))
        {
            audioProcessor.loadAndSeparate (juce::File (f));
            return;
        }
}

void ShivakmaxEditor::paint (juce::Graphics& g)
{
    g.fillAll (kBg);

    g.setColour (kAccent);
    g.setFont (juce::Font (32.0f, juce::Font::bold));
    g.drawText ("SHIVAKMAX", 20, 12, 300, 40, juce::Justification::left);

    g.setColour (juce::Colour (0xFF8A939E));
    g.setFont (juce::Font (12.0f));
    g.drawText ("loop splitter + pad sampler   v0.1 test build", 22, 46, 320, 16, juce::Justification::left);

    g.setColour (kPanel);
    g.fillRoundedRectangle (556.0f, 100.0f, 244.0f, 300.0f, 10.0f);
}

void ShivakmaxEditor::resized()
{
    loadButton.setBounds (480, 18, 150, 34);
    exportButton.setBounds (640, 18, 150, 34);

    statusLabel.setBounds (20, 70, 780, 20);
    progressBar.setBounds (20, 92, 780, 8);

    grid.setBounds (20, 110, 520, 390);

    padTitle.setBounds (570, 110, 220, 26);
    gainLabel.setBounds (570, 150, 60, 20);
    gainSlider.setBounds (570, 170, 220, 24);
    pitchLabel.setBounds (570, 210, 60, 20);
    pitchSlider.setBounds (570, 230, 220, 24);
    reverseToggle.setBounds (570, 270, 150, 24);
    helpLabel.setBounds (570, 410, 230, 90);
}

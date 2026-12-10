#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include <array>
#include <atomic>
#include <memory>
#include <vector>

#include "Separator.h"

class ShivakmaxProcessor : public juce::AudioProcessor
{
public:
    static constexpr int kNumPads   = 16;
    static constexpr int kFirstNote = 36;     // MIDI 36 = C3 in FL Studio

    ShivakmaxProcessor();
    ~ShivakmaxProcessor() override;

    // ---- AudioProcessor boilerplate
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "SHIVAKMAX"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}

    // ---- loading + separating (runs on a background thread)
    void loadAndSeparate (const juce::File& file);
    void runSeparation (const juce::File& file);      // called by the worker thread
    juce::String getStatusText() const;
    float getProgress() const        { return progress.load(); }
    bool  isBusy() const             { return busy.load(); }

    // ---- pads
    juce::String getPadName (int pad) const;
    bool         padHasSample (int pad) const;
    std::vector<float> getPadThumbnail (int pad) const;
    juce::File   exportAll();                          // writes WAV files, returns the folder

    juce::MidiKeyboardState keyboardState;             // lets the on-screen pads play sounds

    std::array<std::atomic<float>, kNumPads> padGainDb;
    std::array<std::atomic<float>, kNumPads> padPitch;     // semitones
    std::array<std::atomic<bool>,  kNumPads> padReverse;
    std::array<std::atomic<float>, kNumPads> padFlash;     // for the pad light-up

private:
    struct PadSample
    {
        std::shared_ptr<const juce::AudioBuffer<float>> data;
        double sampleRate = 44100.0;
        juce::String name;
        std::vector<float> thumb;
    };

    struct Voice
    {
        bool   active  = false;
        int    pad     = -1;
        std::shared_ptr<const juce::AudioBuffer<float>> data;
        double pos     = 0.0;
        double step    = 1.0;
        float  gain    = 1.0f;
        bool   reverse = false;
    };

    void startPad (int pad, float velocity);
    void renderVoices (juce::AudioBuffer<float>& out, int start, int num);
    void setStatus (const juce::String& s);

    mutable juce::SpinLock padLock;
    std::array<PadSample, kNumPads> pads;
    std::array<juce::AudioBuffer<float>, 4> stemBuffers;
    double stemSampleRate = 44100.0;
    juce::String loadedName;

    std::array<Voice, 32> voices;
    int nextVoice = 0;
    double hostSampleRate = 44100.0;

    mutable juce::CriticalSection statusLock;
    juce::String status;
    std::atomic<float> progress { 0.0f };
    std::atomic<bool>  busy { false };
    std::atomic<bool>  cancelFlag { false };
    std::unique_ptr<juce::Thread> worker;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ShivakmaxProcessor)
};

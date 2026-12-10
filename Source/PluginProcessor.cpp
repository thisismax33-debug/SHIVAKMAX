#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    class SeparationThread : public juce::Thread
    {
    public:
        explicit SeparationThread (ShivakmaxProcessor& p, juce::File f)
            : juce::Thread ("SHIVAKMAX separation"), proc (p), file (std::move (f)) {}

        ~SeparationThread() override { stopThread (30000); }

        void run() override { proc.runSeparation (file); }

    private:
        ShivakmaxProcessor& proc;
        juce::File file;
    };

    juce::AudioBuffer<float> toBuffer (const chop::Audio& a)
    {
        if (a.empty() || a[0].empty()) return {};
        juce::AudioBuffer<float> b ((int) a.size(), (int) a[0].size());
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            b.copyFrom (ch, 0, a[(size_t) ch].data(), b.getNumSamples());
        return b;
    }

    std::vector<float> makeThumb (const juce::AudioBuffer<float>& b, int bins = 48)
    {
        std::vector<float> t ((size_t) bins, 0.0f);
        const int n = b.getNumSamples();
        if (n <= 0) return t;
        for (int i = 0; i < bins; ++i)
        {
            const int s = (int) ((juce::int64) n * i / bins);
            int e = (int) ((juce::int64) n * (i + 1) / bins);
            e = juce::jmin (n, juce::jmax (e, s + 1));
            float pk = 0.0f;
            for (int ch = 0; ch < b.getNumChannels(); ++ch)
                pk = juce::jmax (pk, b.getMagnitude (ch, s, e - s));
            t[(size_t) i] = pk;
        }
        return t;
    }

    void writeWav (const juce::File& file, const juce::AudioBuffer<float>& buf, double sr)
    {
        if (buf.getNumSamples() <= 0) return;
        file.deleteFile();
        juce::WavAudioFormat wav;
        if (auto stream = file.createOutputStream())
        {
            std::unique_ptr<juce::AudioFormatWriter> writer (
                wav.createWriterFor (stream.get(), sr, (unsigned int) buf.getNumChannels(), 24, {}, 0));
            if (writer != nullptr)
            {
                stream.release();   // the writer now owns the stream
                writer->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
            }
        }
    }
}

//==============================================================================
ShivakmaxProcessor::ShivakmaxProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    for (int i = 0; i < kNumPads; ++i)
    {
        padGainDb[(size_t) i].store (0.0f);
        padPitch[(size_t) i].store (0.0f);
        padReverse[(size_t) i].store (false);
        padFlash[(size_t) i].store (0.0f);
    }
    setStatus ("Drop a loop on this window, or press LOAD LOOP.");
}

ShivakmaxProcessor::~ShivakmaxProcessor()
{
    cancelFlag = true;
    worker.reset();
}

void ShivakmaxProcessor::prepareToPlay (double sampleRate, int)
{
    hostSampleRate = sampleRate;
    for (auto& v : voices) v.active = false;
}

bool ShivakmaxProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

juce::AudioProcessorEditor* ShivakmaxProcessor::createEditor()
{
    return new ShivakmaxEditor (*this);
}

//==============================================================================
void ShivakmaxProcessor::setStatus (const juce::String& s)
{
    const juce::ScopedLock sl (statusLock);
    status = s;
}

juce::String ShivakmaxProcessor::getStatusText() const
{
    const juce::ScopedLock sl (statusLock);
    return status;
}

void ShivakmaxProcessor::loadAndSeparate (const juce::File& file)
{
    cancelFlag = true;
    worker.reset();            // stops any earlier job
    cancelFlag = false;
    busy = true;
    progress = 0.0f;
    setStatus ("Loading " + file.getFileName() + "...");
    worker = std::make_unique<SeparationThread> (*this, file);
    worker->startThread();
}

void ShivakmaxProcessor::runSeparation (const juce::File& file)
{
    struct BusyGuard
    {
        std::atomic<bool>& b;
        ~BusyGuard() { b = false; }
    } guard { busy };

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));

    if (reader == nullptr || reader->lengthInSamples < 4096)
    {
        setStatus ("Could not read that file. Please use a WAV file.");
        return;
    }

    const double sr = reader->sampleRate;
    const int len   = (int) juce::jmin ((juce::int64) (sr * 30.0), reader->lengthInSamples);   // first 30 s
    const int numCh = juce::jlimit (1, 2, (int) reader->numChannels);

    juce::AudioBuffer<float> raw (numCh, len);
    reader->read (&raw, 0, len, 0, true, numCh > 1);

    chop::Audio in ((size_t) numCh, std::vector<float> ((size_t) len));
    for (int ch = 0; ch < numCh; ++ch)
        std::copy (raw.getReadPointer (ch), raw.getReadPointer (ch) + len, in[(size_t) ch].begin());

    std::array<chop::Audio, chop::kNumStems> stems;
    const bool ok = chop::separate (in, sr, stems,
                                    [this] (float f, const char* text) { progress = f; setStatus (text); },
                                    &cancelFlag);
    if (! ok)
    {
        if (! cancelFlag.load()) setStatus ("Separation failed.");
        return;
    }

    static const char* labels[] = { "KICK", "SNARE", "HAT", "MELODY" };
    std::array<PadSample, kNumPads> newPads;
    std::array<juce::AudioBuffer<float>, 4> newStems;

    for (int s = 0; s < chop::kNumStems; ++s)
    {
        newStems[(size_t) s] = toBuffer (stems[(size_t) s]);

        auto hits = chop::extractOneShots (stems[(size_t) s], sr, 4);
        for (int h = 0; h < 4 && h < (int) hits.size(); ++h)
        {
            auto buf = std::make_shared<juce::AudioBuffer<float>> (toBuffer (hits[(size_t) h]));
            PadSample& ps = newPads[(size_t) (s * 4 + h)];
            ps.thumb      = makeThumb (*buf);
            ps.data       = buf;
            ps.sampleRate = sr;
            ps.name       = juce::String (labels[s]) + " " + juce::String (h + 1);
        }
    }

    {
        const juce::SpinLock::ScopedLockType sl (padLock);
        pads.swap (newPads);
        stemBuffers.swap (newStems);
        stemSampleRate = sr;
        loadedName = file.getFileNameWithoutExtension();
    }

    int filled = 0;
    for (int i = 0; i < kNumPads; ++i) if (padHasSample (i)) ++filled;

    progress = 1.0f;
    setStatus ("Done: " + file.getFileName() + "  -  " + juce::String (filled)
               + " samples ready. Click a pad or play C3 to D#4.");
}

//==============================================================================
juce::String ShivakmaxProcessor::getPadName (int pad) const
{
    if (pad < 0 || pad >= kNumPads) return {};
    const juce::SpinLock::ScopedLockType sl (padLock);
    return pads[(size_t) pad].name;
}

bool ShivakmaxProcessor::padHasSample (int pad) const
{
    if (pad < 0 || pad >= kNumPads) return false;
    const juce::SpinLock::ScopedLockType sl (padLock);
    return pads[(size_t) pad].data != nullptr;
}

std::vector<float> ShivakmaxProcessor::getPadThumbnail (int pad) const
{
    if (pad < 0 || pad >= kNumPads) return {};
    const juce::SpinLock::ScopedLockType sl (padLock);
    return pads[(size_t) pad].thumb;
}

juce::File ShivakmaxProcessor::exportAll()
{
    std::array<PadSample, kNumPads> padCopy;
    std::array<juce::AudioBuffer<float>, 4> stemCopy;
    double stemSr = 44100.0;
    juce::String loop;
    {
        const juce::SpinLock::ScopedLockType sl (padLock);
        padCopy = pads;
        stemCopy = stemBuffers;
        stemSr = stemSampleRate;
        loop = loadedName;
    }

    if (loop.isEmpty()) return {};

    const auto root = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                          .getChildFile ("SHIVAKMAX Export")
                          .getChildFile (juce::File::createLegalFileName (loop));
    root.getChildFile ("samples").createDirectory();
    root.getChildFile ("stems").createDirectory();

    for (auto& p : padCopy)
        if (p.data != nullptr)
            writeWav (root.getChildFile ("samples").getChildFile (p.name.replaceCharacter (' ', '_') + ".wav"),
                      *p.data, p.sampleRate);

    static const char* stemNames[] = { "kick", "snare", "hats", "melody_other" };
    for (int s = 0; s < 4; ++s)
        writeWav (root.getChildFile ("stems").getChildFile (juce::String (stemNames[s]) + ".wav"),
                  stemCopy[(size_t) s], stemSr);

    return root;
}

//==============================================================================
void ShivakmaxProcessor::startPad (int pad, float velocity)
{
    if (pad < 0 || pad >= kNumPads) return;

    std::shared_ptr<const juce::AudioBuffer<float>> data;
    double padSr = 44100.0;
    {
        const juce::SpinLock::ScopedTryLockType sl (padLock);
        if (! sl.isLocked()) return;
        data  = pads[(size_t) pad].data;
        padSr = pads[(size_t) pad].sampleRate;
    }
    if (data == nullptr) return;

    for (auto& v : voices)
        if (v.active && v.pad == pad) v.active = false;      // one voice per pad

    int idx = -1;
    for (int i = 0; i < (int) voices.size(); ++i)
        if (! voices[(size_t) i].active) { idx = i; break; }
    if (idx < 0) { idx = nextVoice; nextVoice = (nextVoice + 1) % (int) voices.size(); }

    Voice& v = voices[(size_t) idx];
    v.data    = data;
    v.pad     = pad;
    v.pos     = 0.0;
    v.reverse = padReverse[(size_t) pad].load();
    v.step    = (padSr / hostSampleRate) * std::pow (2.0, (double) padPitch[(size_t) pad].load() / 12.0);
    v.gain    = juce::Decibels::decibelsToGain (padGainDb[(size_t) pad].load())
                * juce::jmap (velocity, 0.0f, 1.0f, 0.35f, 1.0f);
    v.active  = true;

    padFlash[(size_t) pad].store (1.0f);
}

void ShivakmaxProcessor::renderVoices (juce::AudioBuffer<float>& out, int start, int num)
{
    const int outCh = out.getNumChannels();
    for (auto& v : voices)
    {
        if (! v.active || v.data == nullptr) continue;

        const auto& d = *v.data;
        const int len = d.getNumSamples();
        const int dCh = d.getNumChannels();

        for (int i = 0; i < num; ++i)
        {
            if (v.pos >= (double) (len - 1)) { v.active = false; v.data.reset(); break; }

            const double p = v.reverse ? ((double) (len - 1) - v.pos) : v.pos;
            const int i0 = (int) p;
            const int i1 = juce::jmin (i0 + 1, len - 1);
            const float frac = (float) (p - (double) i0);

            for (int ch = 0; ch < outCh; ++ch)
            {
                const float* src = d.getReadPointer (juce::jmin (ch, dCh - 1));
                const float s = src[i0] + (src[i1] - src[i0]) * frac;
                out.addSample (ch, start + i, s * v.gain);
            }
            v.pos += v.step;
        }
    }
}

void ShivakmaxProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();

    const int numSamples = buffer.getNumSamples();
    keyboardState.processNextMidiBuffer (midi, 0, numSamples, true);

    int pos = 0;
    for (const auto meta : midi)
    {
        const auto msg = meta.getMessage();
        const int evPos = juce::jlimit (0, numSamples, meta.samplePosition);
        if (evPos > pos) { renderVoices (buffer, pos, evPos - pos); pos = evPos; }

        if (msg.isNoteOn())
            startPad (msg.getNoteNumber() - kFirstNote, msg.getFloatVelocity());
        else if (msg.isAllNotesOff() || msg.isAllSoundOff())
            for (auto& v : voices) v.active = false;
    }
    if (pos < numSamples) renderVoices (buffer, pos, numSamples - pos);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ShivakmaxProcessor();
}

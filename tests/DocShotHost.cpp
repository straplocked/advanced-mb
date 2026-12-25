/*
 * Documentation screenshot host (not part of the plugin or the unit tests).
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Opens the real plugin editor in a borderless window at the top-left of the
 * display and keeps the real processor running in real time on a synthetic
 * drum loop + pink noise, so meters and curves move. Parameters are applied
 * from a scene file of `paramID=value` lines (plain, un-normalised values).
 * tools/capture_screenshots.sh runs this under Xvfb and grabs the screen with
 * ImageMagick / ffmpeg x11grab, driving the mouse with xdotool.
 *
 * Usage: <Host> [scene-file]   (quits after DOC_SHOT_SECONDS, default 600,
 *        or when the file named by DOC_SHOT_QUIT exists). While running, a
 *        scene file written to the path in DOC_SHOT_APPLY is applied and then
 *        deleted, so a capture script can change parameters mid-session.
 *        With DOC_SHOT_TRACKS=1 the editor sits on a rhythm guitar track and
 *        a vocal, a bass and a synth pad run beside it, each with its own EQ.
 */
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
    constexpr double kTwoPi = 6.283185307179586;

    /** 120 bpm kick / snare / hats + bass + a pink-noise bed. */
    struct Loop
    {
        double sr = 48000.0;
        long long pos = 0;
        juce::Random rng { 11 };
        float b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;

        float pink()
        {
            const float w = rng.nextFloat() * 2.0f - 1.0f;   // Paul Kellet's filter
            b0 = 0.99886f * b0 + w * 0.0555179f;  b1 = 0.99332f * b1 + w * 0.0750759f;
            b2 = 0.96900f * b2 + w * 0.1538520f;  b3 = 0.86650f * b3 + w * 0.3104856f;
            b4 = 0.55000f * b4 + w * 0.5329522f;  b5 = -0.7616f * b5 - w * 0.0168980f;
            const float p = b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362f;
            b6 = w * 0.115926f;
            return p * 0.11f;
        }

        void render (juce::AudioBuffer<float>& b, int numCh)
        {
            for (int i = 0; i < b.getNumSamples(); ++i, ++pos)
            {
                const double t = (double) pos / sr;
                const double beat = 0.5;
                const double kt = std::fmod (t, beat);
                const double kick = 0.8 * std::exp (-kt * 16.0) * std::sin (kTwoPi * (45.0 + 110.0 * std::exp (-kt * 35.0)) * kt);
                const double st = std::fmod (t + beat, 2.0 * beat);
                const double snare = 0.35 * std::exp (-st * 22.0) * (rng.nextFloat() * 2.0 - 1.0)
                                   + 0.2 * std::exp (-st * 30.0) * std::sin (kTwoPi * 190.0 * st);
                const double ht = std::fmod (t, beat / 2.0);
                const double hat = 0.08 * std::exp (-ht * 90.0) * (rng.nextFloat() * 2.0 - 1.0);
                const double bass = 0.2 * std::sin (kTwoPi * 55.0 * t) * (0.5 + 0.5 * std::exp (-kt * 4.0));
                const double lead = 0.05 * std::sin (kTwoPi * 880.0 * t) * (0.5 + 0.5 * std::sin (kTwoPi * 0.25 * t));
                const float n = pink();
                const float s = (float) (kick + snare + hat + bass + lead) + n * 0.5f;
                for (int ch = 0; ch < numCh; ++ch)
                    b.setSample (ch, i, s * (ch % 2 == 0 ? 1.0f : 0.95f) + (ch % 2 == 0 ? 0.02f : -0.02f) * n);
            }
        }
    };

    /** A sustained part: chords of harmonics, shaped around one or two peaks. */
    struct Part
    {
        juce::String name;
        juce::Colour colour;
        std::vector<double> notes;
        double peakHz, widthOctaves, level, rate;
        double t = 0.0;
        juce::Random random { 7 };
        juce::dsp::StateVariableTPTFilter<float> breath {};     // fills the gaps between the harmonics

        void render (juce::AudioBuffer<float>& b, double sr)
        {
            struct Partial { double hz, gain; };
            std::vector<Partial> partials;
            for (auto note : notes)
                for (int k = 1; k * note < 16000.0 && k < 60; ++k)
                {
                    const double octaves = std::log2 (k * note / peakHz) / widthOctaves;
                    const double gain = std::exp (-0.5 * octaves * octaves) + (k < 3 ? 0.4 : 0.02);
                    partials.push_back ({ k * note, gain * level / std::sqrt ((double) k) });
                }
            if (t <= 0.0)
            {
                breath.setType (juce::dsp::StateVariableTPTFilterType::bandpass);
                breath.prepare ({ sr, 512, 1 });
                breath.setCutoffFrequency ((float) peakHz);
            }
            for (int i = 0; i < b.getNumSamples(); ++i, t += 1.0 / sr)
            {
                const double vibrato = t + 0.0003 * std::sin (kTwoPi * 5.0 * t);
                double x = 1.5 * level * breath.processSample (0, random.nextFloat() * 2.0f - 1.0f);
                for (auto& p : partials)
                    x += p.gain * std::sin (kTwoPi * p.hz * vibrato + p.hz);
                x *= 0.6 + 0.4 * std::sin (kTwoPi * rate * t);
                b.setSample (0, i, (float) x);
                b.setSample (1, i, (float) x);
            }
        }
    };

    std::vector<Part> makeParts()
    {
        return { { "Rhythm Guitar", juce::Colour (0xffe0a030), { 164.8, 246.9, 329.6 }, 2300.0, 0.9, 0.035, 2.0 },
                 { "Lead Vocal",    juce::Colour (0xff50b0f0), { 293.7 },               2700.0, 0.8, 0.10,  0.7 },
                 { "Bass",          juce::Colour (0xffb060e0), { 55.0 },                 130.0, 1.0, 0.20,  1.0 },
                 { "Synth Pad",     juce::Colour (0xff60d080), { 130.8, 196.0 },         420.0, 1.0, 0.05,  0.3 } };
    }

    class AudioPump : public juce::Thread
    {
    public:
        AudioPump (juce::AudioProcessor& p, double sr, int bs) : juce::Thread ("doc-audio"), proc (p), rate (sr), block (bs) {}

        std::vector<Part> parts;                                        // [0] plays through proc
        std::vector<std::unique_ptr<juce::AudioProcessor>> others;      // the rest through these
        ~AudioPump() override { stopThread (2000); }

        void run() override
        {
            const int ch = juce::jmax (proc.getTotalNumInputChannels(), proc.getTotalNumOutputChannels(), 2);
            juce::AudioBuffer<float> buf (ch, block);
            juce::MidiBuffer midi;
            Loop loop;
            loop.sr = rate;
            const double blockMs = 1000.0 * block / rate;
            double next = juce::Time::getMillisecondCounterHiRes();
            while (! threadShouldExit())
            {
                buf.clear();
                if (parts.empty())
                    loop.render (buf, juce::jmin (2, ch));
                else
                    parts[0].render (buf, rate);
                proc.processBlock (buf, midi);
                for (size_t i = 0; i < others.size(); ++i)
                {
                    buf.clear();
                    parts[i + 1].render (buf, rate);
                    others[i]->processBlock (buf, midi);
                }
                next += blockMs;
                const double wait = next - juce::Time::getMillisecondCounterHiRes();
                if (wait > 0) sleep ((int) wait);
                else next = juce::Time::getMillisecondCounterHiRes();
            }
        }

        juce::AudioProcessor& proc;
        double rate;
        int block;
    };

    void applyScene (juce::AudioProcessor& p, const juce::File& f)
    {
        juce::StringArray lines;
        f.readLines (lines);
        for (auto line : lines)
        {
            line = line.upToFirstOccurrenceOf ("#", false, false).trim();
            if (! line.containsChar ('=')) continue;
            const auto id = line.upToFirstOccurrenceOf ("=", false, false).trim();
            const auto val = line.fromFirstOccurrenceOf ("=", false, false).trim().getFloatValue();
            bool found = false;
            for (auto* prm : p.getParameters())
                if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (prm))
                    if (r->getParameterID() == id)
                    {
                        r->setValueNotifyingHost (r->convertTo0to1 (val));
                        found = true;
                    }
            if (! found)
                std::fprintf (stderr, "doc-shot: unknown parameter '%s'\n", id.toRawUTF8());
        }
    }
}

int main (int argc, char** argv)
{
    // Claim to be a standalone app so JUCE installs its X error handlers and
    // XInitThreads: a bare Xvfb without a window manager lacks some atoms, and
    // Xlib's default handler would exit on the resulting BadAtom.
    juce::JUCEApplicationBase::createInstance = [] () -> juce::JUCEApplicationBase* { return nullptr; };
    juce::ScopedJuceInitialiser_GUI gui;

    std::unique_ptr<juce::AudioProcessor> proc (createPluginFilter());
    proc->enableAllBuses();
    proc->setRateAndBufferSizeDetails (48000.0, 512);
    proc->prepareToPlay (48000.0, 512);

    if (argc > 1)
        applyScene (*proc, juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]));

    std::unique_ptr<juce::AudioProcessorEditor> editor (proc->createEditorAndMakeActive());
    editor->setTopLeftPosition (0, 0);
    editor->addToDesktop (0);
    editor->setVisible (true);
    editor->toFront (true);

    auto pump = std::make_unique<AudioPump> (*proc, 48000.0, 512);
    if (juce::SystemStats::getEnvironmentVariable ("DOC_SHOT_TRACKS", "0").getIntValue() != 0)
    {
        pump->parts = makeParts();
        for (size_t i = 0; i < pump->parts.size(); ++i)
        {
            auto* track = proc.get();
            if (i > 0)
            {
                pump->others.emplace_back (createPluginFilter());
                track = pump->others.back().get();
                track->enableAllBuses();
                track->setRateAndBufferSizeDetails (48000.0, 512);
                track->prepareToPlay (48000.0, 512);
            }
            juce::AudioProcessor::TrackProperties properties;
            properties.name = pump->parts[i].name;
            properties.colourARGB = pump->parts[i].colour.getARGB();
            track->updateTrackProperties (properties);
        }
    }
    pump->startThread();

    // Runs until DOC_SHOT_SECONDS pass or the file named by DOC_SHOT_QUIT appears
    const int secs = juce::SystemStats::getEnvironmentVariable ("DOC_SHOT_SECONDS", "600").getIntValue();
    const auto quitName = juce::SystemStats::getEnvironmentVariable ("DOC_SHOT_QUIT", {});
    struct QuitWatch : juce::Timer
    {
        juce::uint32 end; juce::String quitName; juce::AudioProcessor* proc = nullptr;
        void timerCallback() override
        {
            const auto applyName = juce::SystemStats::getEnvironmentVariable ("DOC_SHOT_APPLY", {});
            if (applyName.isNotEmpty() && juce::File (applyName).existsAsFile())
            {
                applyScene (*proc, juce::File (applyName));
                juce::File (applyName).deleteFile();
            }

            if (juce::Time::getMillisecondCounter() > end
                || (quitName.isNotEmpty() && juce::File (quitName).existsAsFile()))
                juce::MessageManager::getInstance()->stopDispatchLoop();
        }
    } watch;
    watch.end = juce::Time::getMillisecondCounter() + (juce::uint32) secs * 1000u;
    watch.quitName = quitName;
    watch.proc = proc.get();
    watch.startTimer (100);
    juce::MessageManager::getInstance()->runDispatchLoop();
    watch.stopTimer();

    pump.reset();
    proc->editorBeingDeleted (editor.get());
    editor.reset();
    proc->releaseResources();
    return 0;
}

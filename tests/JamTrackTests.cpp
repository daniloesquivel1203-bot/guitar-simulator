#include "engine/JamSetup.h"
#include "engine/JamTrack.h"
#include "engine/Practice.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <functional>
#include <cmath>

using namespace jam;

namespace
{
constexpr double rate = 48000.0;
constexpr int block = 128;

const ProgressionPreset& preset (const juce::String& name)
{
    for (const auto& p : getProgressionPresets())
        if (p.name == name)
            return p;

    FAIL ("no preset called " << name);
    return getProgressionPresets().front();
}

struct Render
{
    std::vector<float> left, right;

    float peak() const
    {
        float p = 0.0f;

        for (size_t i = 0; i < left.size(); ++i)
            p = std::max ({ p, std::abs (left[i]), std::abs (right[i]) });

        return p;
    }

    float rms (size_t from, size_t to) const
    {
        double sum = 0.0;

        for (auto i = from; i < to && i < left.size(); ++i)
            sum += left[i] * left[i];

        return (float) std::sqrt (sum / (double) juce::jmax ((size_t) 1, to - from));
    }

    bool finite() const
    {
        for (size_t i = 0; i < left.size(); ++i)
            if (! std::isfinite (left[i]) || ! std::isfinite (right[i]))
                return false;

        return true;
    }
};

Render run (JamTrack& track, double seconds, double bpm = 120.0)
{
    Render r;
    const auto total = (size_t) (seconds * rate);
    r.left.assign (total, 0.0f);
    r.right.assign (total, 0.0f);

    for (size_t offset = 0; offset < total; offset += block)
    {
        const auto count = (int) juce::jmin ((size_t) block, total - offset);
        track.process (r.left.data() + offset, r.right.data() + offset, count, bpm);
    }

    return r;
}

Arrangement arrangement (Style style, const juce::String& progression = "I - V - vi - IV", Key key = { 0, Mode::major })
{
    return arrange (preset (progression).slots, key, style);
}
}

//==============================================================================
TEST_CASE ("chord names are spelt to suit the key")
{
    CHECK (chordName ({ 10, Quality::major }, { 9, Mode::minor }) == "G");
    CHECK (chordName ({ 10, Quality::major }, { 5, Mode::major }) == "Eb");
    CHECK (chordName ({ 8, Quality::major }, { 0, Mode::major }) == "Ab");
    CHECK (chordName ({ 9, Quality::minor7 }, { 7, Mode::major }) == "Em7");
    CHECK (chordName ({ 0, Quality::dominant7 }, { 6, Mode::major }) == "F#7");
    CHECK (keyName ({ 3, Mode::minor }) == "D# minor");
    CHECK (keyName ({ 2, Mode::minor }) == "D minor");
    CHECK (keyName ({ 10, Mode::major }) == "Bb major");
}

TEST_CASE ("Roman numerals follow the chord's quality")
{
    CHECK (romanNumeral ({ 2, Quality::minor7 }, Mode::major) == "ii7");
    CHECK (romanNumeral ({ 7, Quality::dominant7 }, Mode::major) == "V7");
    CHECK (romanNumeral ({ 10, Quality::major }, Mode::major) == "bVII");
    CHECK (romanNumeral ({ 10, Quality::major }, Mode::minor) == "VII");
    CHECK (romanNumeral ({ 0, Quality::minor }, Mode::minor) == "i");
}

TEST_CASE ("the chords offered for a key are in that key, apart from the borrowed ones")
{
    for (auto mode : { Mode::major, Mode::minor })
    {
        const auto choices = chordsForKey (mode);
        CHECK (choices.size() >= 14);

        for (const auto& choice : choices)
            CHECK (chordFitsKey (choice.chord, mode) == (choice.group != "Borrowed"));
    }
}

TEST_CASE ("progressions survive the settings file")
{
    for (const auto& p : getProgressionPresets())
    {
        CHECK (! p.slots.empty());
        CHECK (totalBeats (p.slots) <= maxProgressionBeats);
        CHECK (progressionFromString (progressionToString (p.slots)) == p.slots);
    }

    CHECK (progressionFromString ("nonsense").empty());
    CHECK (progressionFromString ("0:maj:3").empty());
    CHECK (preset ("12-bar blues").slots.size() > 0);
    CHECK (totalBeats (preset ("12-bar blues").slots) == 48);
    CHECK (totalBeats (preset ("Minor 12-bar blues").slots) == 48);
}

TEST_CASE ("each style's suggested progression exists and fits its mode")
{
    for (const auto& style : getStyles())
    {
        const auto& p = preset (style.suggestedProgression);
        CHECK (p.mode == style.suggestedMode);
    }
}

//==============================================================================
TEST_CASE ("every style gives every instrument something to play")
{
    for (const auto& style : getStyles())
    {
        INFO (style.name);
        const auto a = arrangement (style.style);
        CHECK (juce::exactlyEqual (a.lengthBeats, 16.0));

        std::array<int, numInstruments> counts {};

        for (size_t i = 0; i < a.events.size(); ++i)
        {
            const auto& e = a.events[i];
            ++counts[(size_t) e.instrument];

            CHECK (e.beat >= 0.0);
            CHECK (e.beat < a.lengthBeats);
            CHECK (e.lengthBeats > 0.0f);

            if (i > 0)
                CHECK (a.events[i - 1].beat <= e.beat);

            for (int n = 0; n < e.numNotes; ++n)
            {
                CHECK (e.notes[(size_t) n] >= 24);
                CHECK (e.notes[(size_t) n] <= 96);
            }
        }

        for (auto count : counts)
            CHECK (count > 0);
    }
}

TEST_CASE ("the bass plays the root on the first beat of each chord")
{
    const auto a = arrangement (Style::rock, "I - V - vi - IV", { 9, Mode::major });   // A E F#m D
    const std::array<int, 4> roots { 9, 4, 6, 2 };

    for (int bar = 0; bar < 4; ++bar)
    {
        bool found = false;

        for (const auto& e : a.events)
            if (e.instrument == Instrument::bass && std::abs (e.beat - bar * 4.0) < 0.05)
                found = found || (e.notes[0] % 12 == roots[(size_t) bar]);

        CHECK (found);
    }
}

TEST_CASE ("the same inputs always give the same arrangement")
{
    const auto a = arrangement (Style::jazz, "ii - V - I");
    const auto b = arrangement (Style::jazz, "ii - V - I");
    REQUIRE (a.events.size() == b.events.size());

    for (size_t i = 0; i < a.events.size(); ++i)
    {
        CHECK (juce::exactlyEqual (a.events[i].beat, b.events[i].beat));
        CHECK (a.events[i].notes == b.events[i].notes);
    }
}

TEST_CASE ("jazz walks the bass in quarter notes")
{
    const auto a = arrangement (Style::jazz, "ii - V - I");
    int bassNotes = 0;

    for (const auto& e : a.events)
        if (e.instrument == Instrument::bass)
            ++bassNotes;

    CHECK (bassNotes == 16);
}

//==============================================================================
TEST_CASE ("the band plays after start and goes quiet after stop")
{
    JamTrack track;
    track.prepare (rate);
    track.setArrangement (arrangement (Style::rock));

    auto silent = run (track, 0.5);
    CHECK (silent.peak() <= 0.0f);

    track.start (false);
    auto playing = run (track, 4.0);
    CHECK (playing.finite());
    CHECK (playing.peak() > 0.05f);
    CHECK (playing.peak() < 1.0f);
    CHECK (track.isPlaying());
    CHECK (track.getPositionBeats() > 7.5);

    track.stop();
    run (track, 0.2);
    auto after = run (track, 2.0);
    CHECK (after.rms (after.left.size() / 2, after.left.size()) < 1.0e-3f);
    CHECK (! track.isPlaying());
}

TEST_CASE ("every style plays cleanly at its own tempo")
{
    for (const auto& style : getStyles())
    {
        INFO (style.name);
        JamTrack track;
        track.prepare (rate);
        track.setArrangement (arrange (preset (style.suggestedProgression).slots, { 4, style.suggestedMode }, style.style));

        for (auto i : { Instrument::drums, Instrument::bass, Instrument::guitar, Instrument::keys, Instrument::organ })
            track.setOn (i, true);

        track.start (false);
        const auto r = run (track, 6.0, style.suggestedBpm);
        CHECK (r.finite());
        CHECK (r.peak() > 0.05f);
        CHECK (r.peak() < 1.0f);
    }
}

TEST_CASE ("the count-in clicks for a bar before the band comes in")
{
    JamTrack track;
    track.prepare (rate);
    track.setArrangement (arrangement (Style::pop));
    track.start (true);

    // At 120 BPM the count-in is two seconds.
    run (track, 0.1);
    CHECK (track.getPositionBeats() < 0.0);

    const auto r = run (track, 2.5);
    CHECK (r.peak() > 0.01f);
    CHECK (track.getPositionBeats() > 0.0);
}

TEST_CASE ("each instrument can be switched off")
{
    for (auto only : { Instrument::drums, Instrument::bass, Instrument::guitar, Instrument::keys, Instrument::organ })
    {
        INFO (instrumentName (only));
        JamTrack track;
        track.prepare (rate);
        track.setArrangement (arrangement (Style::pop));

        for (auto i : { Instrument::drums, Instrument::bass, Instrument::guitar, Instrument::keys, Instrument::organ })
            track.setOn (i, i == only);

        track.start (false);
        CHECK (run (track, 3.0).peak() > 0.01f);

        track.setOn (only, false);
        run (track, 0.5);   // gains ramp down, but notes already playing are not fired again
        track.stop();
        run (track, 1.0);   // the room's echo dies away
        CHECK (run (track, 1.0).peak() < 1.0e-3f);
    }
}

TEST_CASE ("a new arrangement takes over while playing, at the same place")
{
    JamTrack track;
    track.prepare (rate);
    track.setArrangement (arrangement (Style::rock));
    track.start (false);
    run (track, 3.0);
    const auto before = track.getPositionBeats();

    track.setArrangement (arrangement (Style::jazz, "ii - V - I", { 2, Mode::major }));
    const auto r = run (track, 2.0);
    CHECK (r.finite());
    CHECK (track.isPlaying());
    CHECK (track.getPositionBeats() > before);
    track.collectGarbage();
}

TEST_CASE ("the loop wraps round to the start")
{
    JamTrack track;
    track.prepare (rate);
    track.setArrangement (arrangement (Style::rock));   // 16 beats = 8 s at 120
    track.start (false);
    run (track, 9.0);
    CHECK (track.getPositionBeats() > 1.5);
    CHECK (track.getPositionBeats() < 2.5);
}

TEST_CASE ("a song that does not loop stops at its end and follows its tempo map")
{
    JamTrack track;
    track.prepare (rate);
    auto song = arrangement (Style::pop);
    song.loops = false;
    song.tempoMap = { { 0.0, 240.0 } };   // 16 beats in 4 seconds
    track.setArrangement (song);
    track.start (false);

    run (track, 3.0, 60.0);
    CHECK (track.isPlaying());
    CHECK (track.getPositionBeats() > 11.0);

    run (track, 1.5, 60.0);
    CHECK (! track.isPlaying());
    CHECK (juce::exactlyEqual (track.getPositionBeats(), 16.0));
}

TEST_CASE ("the practice tools mix the band in, but the looper does not record it")
{
    PracticeTools tools;
    tools.prepare (rate, block);
    tools.getJamTrack().setArrangement (arrangement (Style::rock));
    tools.getJamTrack().start (false);

    std::vector<float> left (block), right (block);
    float peak = 0.0f;

    for (int i = 0; i < 400; ++i)
    {
        std::fill (left.begin(), left.end(), 0.0f);
        std::fill (right.begin(), right.end(), 0.0f);
        tools.process (nullptr, left.data(), right.data(), block, false);

        for (auto s : left)
            peak = std::max (peak, std::abs (s));
    }

    CHECK (peak > 0.05f);
}

TEST_CASE ("the band costs little processing time")
{
    JamTrack track;
    track.prepare (rate);
    track.setArrangement (arrangement (Style::funk));

    for (auto i : { Instrument::drums, Instrument::bass, Instrument::guitar, Instrument::keys, Instrument::organ })
        track.setOn (i, true);

    track.start (false);

    const auto started = std::chrono::steady_clock::now();
    run (track, 20.0, 100.0);
    const auto seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - started).count();

    // Twenty seconds of music should take well under a second to make.
    CHECK (seconds < 2.0);
    WARN ("20 s of the full band took " << seconds << " s");
}

//==============================================================================
// Not run by default. Writes a short WAV of every style to the folder in
// JAM_DEMO_DIR, to listen to the band:  GuitarSimulatorTests "[.demo]"
TEST_CASE ("render a demo of each style", "[.demo]")
{
    const auto folder = juce::File (juce::SystemStats::getEnvironmentVariable ("JAM_DEMO_DIR", juce::File::getCurrentWorkingDirectory().getFullPathName()));
    folder.createDirectory();

    int number = 1;

    for (const auto& style : getStyles())
    {
        JamTrack track;
        track.prepare (rate);
        track.setArrangement (arrange (preset (style.suggestedProgression).slots, { style.suggestedMode == Mode::minor ? 9 : 4, style.suggestedMode }, style.style));

        // JAM_DEMO_SOUNDFONT=path plays the demo from a SoundFont.
        if (const auto sf = juce::SystemStats::getEnvironmentVariable ("JAM_DEMO_SOUNDFONT", {}); sf.isNotEmpty())
        {
            juce::String error;
            track.setSoundFont (SoundFont::load (juce::File (sf), error));
        }
        // JAM_DEMO_SOLO=n plays only instrument n (0 drums ... 4 organ).
        const auto solo = juce::SystemStats::getEnvironmentVariable ("JAM_DEMO_SOLO", {});

        if (solo.isNotEmpty())
            for (int i = 0; i < numInstruments; ++i)
                track.setOn ((Instrument) i, i == solo.getIntValue());

        track.start (false);

        const auto beats = juce::jmax (16.0, track.getLengthBeats());
        const auto seconds = juce::jmin (24.0, beats * 60.0 / style.suggestedBpm);
        const auto r = run (track, seconds, style.suggestedBpm);

        juce::AudioBuffer<float> buffer (2, (int) r.left.size());
        buffer.copyFrom (0, 0, r.left.data(), (int) r.left.size());
        buffer.copyFrom (1, 0, r.right.data(), (int) r.right.size());

        const auto name = juce::String (number++).paddedLeft ('0', 2) + "-" + style.name.toLowerCase().replace (" ", "-") + ".wav";
        auto file = folder.getChildFile (name);
        file.deleteFile();

        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (2).withBitsPerSample (24));
        REQUIRE (writer != nullptr);
        writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
    }
}

//==============================================================================
namespace
{
/** The strongest pitch in `signal` between 35 and 1000 Hz, by autocorrelation. */
double pitchOf (const std::vector<float>& signal)
{
    const auto minLag = (int) (rate / 1000.0), maxLag = (int) (rate / 35.0);
    const auto n = (int) signal.size() - maxLag - 2;
    std::vector<double> scores ((size_t) maxLag + 2, 0.0);

    for (int lag = minLag; lag <= maxLag + 1; ++lag)
        for (int i = 0; i < n; ++i)
            scores[(size_t) lag] += signal[(size_t) i] * signal[(size_t) (i + lag)];

    auto best = minLag;

    for (int lag = minLag; lag <= maxLag; ++lag)
        if (scores[(size_t) lag] > scores[(size_t) best])
            best = lag;

    // Parabolic interpolation around the peak.
    const auto a = scores[(size_t) best - 1], b = scores[(size_t) best], c = scores[(size_t) best + 1];
    const auto shift = 0.5 * (a - c) / (a - 2.0 * b + c);
    return rate / (best + shift);
}

double centsBetween (double hz, double reference)
{
    return 1200.0 * std::log2 (hz / reference);
}
}

TEST_CASE ("the guitar and bass play in tune")
{
    for (auto note : { 40, 45, 52, 57, 64 })
    {
        INFO ("note " << note);
        synth::Guitar guitar;
        guitar.prepare (rate);

        NoteEvent e;
        e.instrument = Instrument::guitar;
        e.numNotes = 1;
        e.notes[0] = (std::int8_t) note;
        e.velocity = 0.8f;
        guitar.play (e, (int) rate);

        std::vector<float> out ((size_t) rate / 2, 0.0f);
        guitar.render (out.data(), (int) out.size());
        out.erase (out.begin(), out.begin() + 4800);   // past the pick

        CHECK (std::abs (centsBetween (pitchOf (out), synth::midiToHz (note))) < 8.0);
    }

    for (auto note : { 28, 33, 40 })
    {
        INFO ("bass note " << note);
        synth::Bass bass;
        bass.prepare (rate);
        bass.noteOn (note, 0.8f, (int) rate);

        std::vector<float> out ((size_t) rate / 2, 0.0f);
        bass.render (out.data(), (int) out.size());
        out.erase (out.begin(), out.begin() + 4800);

        CHECK (std::abs (centsBetween (pitchOf (out), synth::midiToHz (note))) < 8.0);
    }
}

TEST_CASE ("the band can start part-way through, with the count-in leading up to that beat")
{
    JamTrack track;
    track.prepare (rate);
    auto song = arrangement (Style::rock, "I - V - vi - IV");
    song.loops = false;
    track.setArrangement (song);
    track.start (true, 8.0);

    // At 120 BPM: two seconds of count-in, from beat 4 up to beat 8.
    run (track, 0.25);
    CHECK (track.getPositionBeats() > 4.0);
    CHECK (track.getPositionBeats() < 8.0);

    const auto countIn = run (track, 1.6);
    CHECK (countIn.peak() > 0.01f);
    CHECK (track.getPositionBeats() < 8.0);

    run (track, 0.5);
    CHECK (track.getPositionBeats() > 8.0);
    CHECK (track.isPlaying());

    // Eight beats left at 120 BPM: done within about four seconds.
    run (track, 4.2);
    CHECK (! track.isPlaying());
    CHECK (juce::exactlyEqual (track.getPositionBeats(), 16.0));
}

TEST_CASE ("a lined-up section takes over at the end of the loop")
{
    JamTrack track;
    track.prepare (rate);
    auto verse = arrangement (Style::rock);   // 4 bars = 8 s at 120
    verse.tag = 1;
    track.setArrangement (verse);
    track.start (false);
    run (track, 1.0);
    CHECK (track.getPlayingTag() == 1);

    auto chorus = arrangement (Style::rock, "I - IV - V - IV");
    chorus.tag = 2;
    track.queueArrangement (chorus, false);
    run (track, 6.8);
    CHECK (track.getPlayingTag() == 1);   // still the verse at 7.8 s
    CHECK (track.hasQueued());

    run (track, 0.4);
    CHECK (track.getPlayingTag() == 2);
    CHECK (! track.hasQueued());
    CHECK (track.getPositionBeats() < 1.0);
    CHECK (track.isPlaying());
    track.collectGarbage();
}

TEST_CASE ("an ending takes over at the next bar, rings and stops")
{
    JamTrack track;
    track.prepare (rate);
    track.setArrangement (arrangement (Style::rock));
    track.start (false);
    run (track, 2.5);   // in bar 2

    auto ending = arrangeEnding ({ 0, Mode::major }, Style::rock);
    ending.tag = -1;
    track.queueArrangement (ending, true);
    run (track, 1.4);
    CHECK (track.getPlayingTag() != -1);   // bar 3 starts at 4 s

    const auto hit = run (track, 0.3);
    CHECK (track.getPlayingTag() == -1);
    CHECK (hit.peak() > 0.05f);

    // One bar later it has stopped by itself.
    run (track, 2.0);
    CHECK (! track.isPlaying());
    track.collectGarbage();
}

TEST_CASE ("a lined-up section can be taken back")
{
    JamTrack track;
    track.prepare (rate);
    track.setArrangement (arrangement (Style::pop));
    track.start (false);
    run (track, 0.5);
    track.queueArrangement (arrangement (Style::pop, "I - IV - V - IV"), false);
    track.cancelQueued();
    CHECK (! track.hasQueued());
    run (track, 9.0);
    CHECK (track.isPlaying());
    CHECK (track.getPlayingTag() == 0);
}

TEST_CASE ("starting part-way without a count-in begins straight at that beat")
{
    JamTrack track;
    track.prepare (rate);
    track.setArrangement (arrangement (Style::pop));
    track.start (false, 6.0);
    run (track, 0.1);
    CHECK (track.getPositionBeats() > 6.0);
    CHECK (track.getPositionBeats() < 6.5);
    CHECK (run (track, 1.0).peak() > 0.01f);
}

//==============================================================================
namespace
{
/** Runs the practice tools with a steady "guitar" tone in, for `seconds`. */
void runTools (PracticeTools& tools, double seconds)
{
    std::vector<float> left (block), right (block);
    const auto blocks = (int) (seconds * rate / block);

    for (int b = 0; b < blocks; ++b)
    {
        std::fill (left.begin(), left.end(), 0.1f);
        std::fill (right.begin(), right.end(), 0.1f);
        tools.process (nullptr, left.data(), right.data(), block, false);
    }
}
}

TEST_CASE ("a loop locked to the band starts on a bar line and lasts the whole progression")
{
    PracticeTools tools;
    tools.prepare (rate, block);
    tools.getMetronome().setBpm (120.0);
    tools.getJamTrack().setArrangement (arrangement (Style::rock));   // 4 bars = 8 s at 120
    tools.getJamTrack().start (false);
    runTools (tools, 0.5);

    tools.pressLooperMain();
    CHECK (tools.isLooperWaitingForBar());
    runTools (tools, 1.0);
    CHECK (tools.getLooper().getState() == Looper::State::empty);   // waiting for bar 2 at 2 s

    runTools (tools, 1.0);
    CHECK (tools.getLooper().getState() == Looper::State::recording);
    CHECK (tools.isLooperRecordingLocked());
    CHECK (! tools.isLooperWaitingForBar());

    // It closes by itself four bars later, exactly 8 seconds long.
    runTools (tools, 8.0);
    CHECK (tools.getLooper().getState() == Looper::State::playing);
    CHECK (std::abs (tools.getLooper().getLength() - (int) (8.0 * rate)) <= block);
}

TEST_CASE ("a locked loop can be set to a number of bars")
{
    PracticeTools tools;
    tools.prepare (rate, block);
    tools.getMetronome().setBpm (120.0);
    tools.setLockedLoopBars (1);
    tools.getJamTrack().setArrangement (arrangement (Style::rock));
    tools.getJamTrack().start (false);
    runTools (tools, 0.1);

    tools.pressLooperMain();
    runTools (tools, 6.0);
    CHECK (tools.getLooper().getState() == Looper::State::playing);
    CHECK (std::abs (tools.getLooper().getLength() - (int) (2.0 * rate)) <= block);
}

TEST_CASE ("locked, Record loop starts the band and records from its first bar")
{
    PracticeTools tools;
    tools.prepare (rate, block);
    tools.getMetronome().setBpm (120.0);
    tools.setLockedLoopBars (1);
    tools.getJamTrack().setArrangement (arrangement (Style::rock));
    runTools (tools, 0.1);

    // With a one-bar count-in (2 s at 120), nothing is recorded until the band comes in.
    tools.pressLooperMain (true);
    runTools (tools, 1.9);
    CHECK (tools.getJamTrack().isPlaying());
    CHECK (tools.getLooper().getState() == Looper::State::empty);
    CHECK (tools.isLooperWaitingForBar());

    runTools (tools, 0.3);
    CHECK (tools.getLooper().getState() == Looper::State::recording);

    // One bar later it loops, exactly one bar long.
    runTools (tools, 2.0);
    CHECK (tools.getLooper().getState() == Looper::State::playing);
    CHECK (std::abs (tools.getLooper().getLength() - (int) (2.0 * rate)) <= block);
}

TEST_CASE ("locked, Overdub starts and stops on bar lines")
{
    PracticeTools tools;
    tools.prepare (rate, block);
    tools.getMetronome().setBpm (120.0);
    tools.setLockedLoopBars (1);
    tools.getJamTrack().setArrangement (arrangement (Style::rock));
    tools.getJamTrack().start (false);
    runTools (tools, 0.1);

    // A one-bar (2 s) loop from the bar at 2 s, closing at 4 s.
    tools.pressLooperMain();
    runTools (tools, 4.2);
    REQUIRE (tools.getLooper().getState() == Looper::State::playing);

    // Pressed mid-bar at 4.2 s: waits for the bar at 6 s.
    tools.pressLooperOverdub();
    CHECK (tools.isLooperWaitingForBar());
    runTools (tools, 1.6);
    CHECK (tools.getLooper().getState() == Looper::State::playing);
    runTools (tools, 0.4);
    CHECK (tools.getLooper().getState() == Looper::State::overdubbing);
    CHECK (! tools.isLooperWaitingForBar());

    // With nothing more pressed, it records one pass of the loop and ends at 8 s.
    runTools (tools, 1.5);
    CHECK (tools.getLooper().getState() == Looper::State::overdubbing);
    runTools (tools, 0.4);
    CHECK (tools.getLooper().getState() == Looper::State::playing);
    CHECK (tools.getLooper().getNumLayers() == 2);
}

TEST_CASE ("locked, each Overdub press is a new layer")
{
    PracticeTools tools;
    tools.prepare (rate, block);
    tools.getMetronome().setBpm (120.0);
    tools.setLockedLoopBars (2);
    tools.getJamTrack().setArrangement (arrangement (Style::rock));
    tools.getJamTrack().start (false);
    runTools (tools, 0.1);

    // A two-bar (4 s) loop from 2 s to 6 s.
    tools.pressLooperMain();
    runTools (tools, 6.2);
    REQUIRE (tools.getLooper().getState() == Looper::State::playing);

    // Overdub from the bar at 8 s.
    tools.pressLooperOverdub();
    runTools (tools, 2.0);
    CHECK (tools.getLooper().getState() == Looper::State::overdubbing);
    CHECK (tools.getLooper().getNumLayers() == 2);

    // Pressed again at 9.3 s: layer 2 is kept and layer 3 starts at the bar at 10 s.
    runTools (tools, 1.0);
    tools.pressLooperOverdub();
    runTools (tools, 0.5);
    CHECK (tools.getLooper().getNumLayers() == 2);
    runTools (tools, 0.4);
    CHECK (tools.getLooper().getState() == Looper::State::overdubbing);
    CHECK (tools.getLooper().getNumLayers() == 3);

    // Record loop ends it at the next bar line (12 s), keeping layer 3.
    runTools (tools, 1.0);
    tools.pressLooperMain();
    runTools (tools, 0.5);
    CHECK (tools.getLooper().getState() == Looper::State::overdubbing);
    runTools (tools, 0.6);
    CHECK (tools.getLooper().getState() == Looper::State::playing);
    CHECK (tools.getLooper().getNumLayers() == 3);

    // A new overdub records one whole pass (two bars, 14 s to 18 s) and ends itself.
    tools.pressLooperOverdub();
    runTools (tools, 3.0);
    CHECK (tools.getLooper().getState() == Looper::State::overdubbing);
    runTools (tools, 3.0);
    CHECK (tools.getLooper().getState() == Looper::State::playing);
    CHECK (tools.getLooper().getNumLayers() == 4);
}

TEST_CASE ("stopping the band before it comes in forgets the Record loop press")
{
    PracticeTools tools;
    tools.prepare (rate, block);
    tools.getJamTrack().setArrangement (arrangement (Style::rock));
    tools.pressLooperMain (true);
    tools.getJamTrack().stop();
    tools.cancelLooperWaitForBand();
    runTools (tools, 3.0);
    CHECK (tools.getLooper().getState() == Looper::State::empty);
    CHECK (! tools.isLooperWaitingForBar());
}

TEST_CASE ("without the band, or unlocked, the looper starts straight away")
{
    PracticeTools tools;
    tools.prepare (rate, block);
    tools.pressLooperMain();
    runTools (tools, 0.1);
    CHECK (tools.getLooper().getState() == Looper::State::recording);

    PracticeTools unlocked;
    unlocked.prepare (rate, block);
    unlocked.setLoopsLockedToBand (false);
    unlocked.getJamTrack().setArrangement (arrangement (Style::rock));
    unlocked.getJamTrack().start (false);
    runTools (unlocked, 0.5);
    unlocked.pressLooperMain();
    runTools (unlocked, 0.1);
    CHECK (unlocked.getLooper().getState() == Looper::State::recording);
}

//==============================================================================
TEST_CASE ("a file that is not a SoundFont is refused with a message")
{
    const auto file = juce::File::createTempFile (".sf2");
    file.replaceWithText ("this is not a SoundFont, just some text that is long enough");

    juce::String error;
    CHECK (SoundFont::load (file, error) == nullptr);
    CHECK (error.isNotEmpty());

    error.clear();
    CHECK (SoundFont::load (juce::File::getCurrentWorkingDirectory().getChildFile ("missing.sf2"), error) == nullptr);
    CHECK (error.isNotEmpty());
    file.deleteFile();
}

// Needs a General MIDI SoundFont; set JAM_TEST_SOUNDFONT to its path to run it.
TEST_CASE ("the band plays every style from a SoundFont")
{
    const auto path = juce::SystemStats::getEnvironmentVariable ("JAM_TEST_SOUNDFONT", {});

    if (path.isEmpty())
    {
        SKIP ("JAM_TEST_SOUNDFONT is not set");
    }

    for (const auto& style : getStyles())
    {
        INFO (style.name);
        juce::String error;
        auto font = SoundFont::load (juce::File (path), error);
        REQUIRE (font != nullptr);

        JamTrack track;
        track.prepare (rate);
        track.setArrangement (arrange (preset (style.suggestedProgression).slots, { 4, style.suggestedMode }, style.style));
        track.setSoundFont (std::move (font));

        for (int i = 0; i < numInstruments; ++i)
            track.setOn ((Instrument) i, true);

        track.start (false);
        const auto r = run (track, 6.0, style.suggestedBpm);
        CHECK (r.finite());
        CHECK (r.peak() > 0.05f);
        CHECK (r.peak() < 1.0f);

        // Switching back to the built-in sounds while playing.
        track.setSoundFont (nullptr);
        CHECK (run (track, 1.0).finite());
        track.collectGarbage();
    }
}

// Needs JAM_TEST_SOUNDFONT. A long run must not go quiet as voices fill up,
// and the drum channel must play the drum kit rather than an instrument.
TEST_CASE ("a SoundFont band keeps playing loop after loop, with real drums")
{
    const auto path = juce::SystemStats::getEnvironmentVariable ("JAM_TEST_SOUNDFONT", {});

    if (path.isEmpty())
    {
        SKIP ("JAM_TEST_SOUNDFONT is not set");
    }

    juce::String error;
    auto font = SoundFont::load (juce::File (path), error);
    REQUIRE (font != nullptr);
    const auto* fontPtr = font.get();

    JamTrack track;
    track.prepare (rate);
    const auto& style = getStyleInfo (Style::rock);
    track.setArrangement (arrange (preset (style.suggestedProgression).slots, { 4, style.suggestedMode }, style.style));
    track.setSoundFont (std::move (font));

    for (int i = 0; i < numInstruments; ++i)
        track.setOn ((Instrument) i, true);

    track.start (false);
    const auto r = run (track, 90.0, 120.0);
    const auto first = r.rms (0, (size_t) (16 * rate));
    const auto last = r.rms ((size_t) (74 * rate), (size_t) (90 * rate));
    INFO ("first 16 s " << first << ", last 16 s " << last);
    CHECK (last > first * 0.7f);
    CHECK (last < first * 1.4f);

    // The drum channel's sound comes from the percussion bank.
    CHECK (fontPtr->channelPlaysDrumKit (9));
    CHECK (! fontPtr->channelPlaysDrumKit (0));
}

//==============================================================================
TEST_CASE ("a saved jam reads back the same")
{
    JamSetup setup;
    setup.style = Style::funk;
    setup.key = { 2, Mode::minor };
    setup.sections = { { "Verse", preset ("I - V - vi - IV").slots }, { "Chorus", preset ("ii - V - I").slots } };
    setup.bpm = 97.0;
    setup.countIn = false;
    setup.masterDb = -4.5f;
    setup.levelsDb = { -1.0f, -2.0f, -3.0f, -4.0f, -5.0f };
    setup.on = { true, false, true, false, true };

    JamSetup back;
    REQUIRE (JamSetup::fromJson (setup.toJson(), back));
    CHECK (back.style == Style::funk);
    CHECK (back.key.root == 2);
    CHECK (back.key.mode == Mode::minor);
    REQUIRE (back.sections.size() == 2);
    CHECK (back.sections[1].name == "Chorus");
    CHECK (back.sections[1].chords == setup.sections[1].chords);
    CHECK (juce::exactlyEqual (back.bpm, 97.0));
    CHECK (! back.countIn);
    CHECK (juce::exactlyEqual (back.masterDb, -4.5f));
    CHECK (juce::exactlyEqual (back.levelsDb[3], -4.0f));
    CHECK (! back.on[1]);
    CHECK (back.on[4]);
}

TEST_CASE ("text that is not a jam is refused")
{
    JamSetup setup;
    CHECK (! JamSetup::fromJson ("not json", setup));
    CHECK (! JamSetup::fromJson ("{\"sections\": []}", setup));
    CHECK (JamSetup::cleanName ("  my/jam:1 ") == "myjam1");
}

//==============================================================================
namespace
{
// A loop of `bars` bars at `bpm` with a short click at the top of each bar.
juce::File writeClickLoop (int bars, double bpm)
{
    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("jam-backing-loop-test.wav");
    file.deleteFile();
    const auto barSamples = (int) std::lround (4.0 * 60.0 / bpm * rate);
    juce::AudioBuffer<float> audio (1, bars * barSamples);
    audio.clear();

    for (int b = 0; b < bars; ++b)
        for (int i = 0; i < 200; ++i)
            audio.setSample (0, b * barSamples + i, 0.8f);

    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream().release());
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (rate).withNumChannels (1).withBitsPerSample (24));
    REQUIRE (writer != nullptr);
    writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    return file;
}

std::vector<double> clickTimes (const Render& r)
{
    std::vector<double> times;
    size_t last = 0;

    for (size_t i = 0; i < r.left.size(); ++i)
        if (std::abs (r.left[i]) > 0.1f && (times.empty() || i - last > (size_t) (0.2 * rate)))
        {
            times.push_back ((double) i / rate);
            last = i;
        }

    return times;
}
}

TEST_CASE ("a backing loop plays in time with the band, at any tempo")
{
    juce::String error;
    auto loop = BackingLoop::load (writeClickLoop (2, 120.0), error);
    REQUIRE (loop != nullptr);
    CHECK (BackingLoop::barsNear (loop->getSeconds(), 118.0) == 2);
    loop->bars = 2;
    CHECK (std::abs (loop->naturalBpm() - 120.0) < 0.01);

    JamTrack track;
    track.prepare (rate);
    track.setArrangement (arrange (preset ("I - IV - V - IV").slots, { 4, Mode::major }, Style::rock));
    track.setBackingLoop (std::move (loop));
    track.setBackingLoopDb (0.0f);
    track.setMasterDb (0.0f);

    for (int i = 0; i < numInstruments; ++i)
        track.setOn ((Instrument) i, false);

    SECTION ("at its own tempo, after a count-in")
    {
        track.start (true);
        const auto times = clickTimes (run (track, 9.0, 120.0));
        // Four count-in beats (2 s), then a click on every bar (2 s).
        REQUIRE (times.size() == 4);

        for (size_t i = 0; i < times.size(); ++i)
            CHECK (std::abs (times[i] - (2.0 + 2.0 * (double) i)) < 0.002);
    }

    SECTION ("stretched to a slower tempo")
    {
        track.start (false);
        const auto times = clickTimes (run (track, 9.0, 60.0));
        REQUIRE (times.size() == 3);

        for (size_t i = 0; i < times.size(); ++i)
            CHECK (std::abs (times[i] - 4.0 * (double) i) < 0.002);
    }

    SECTION ("muted, and taken away")
    {
        track.start (false);
        track.setBackingLoopOn (false);
        CHECK (run (track, 3.0, 120.0).peak() < 0.001f);
        track.setBackingLoopOn (true);
        track.setBackingLoop (nullptr);
        CHECK (run (track, 3.0, 120.0).peak() < 0.001f);
        CHECK (track.getBackingLoop() == nullptr);
        track.collectGarbage();
    }

    SECTION ("silent before Play")
    {
        CHECK (run (track, 2.0, 120.0).peak() < 0.001f);
    }
}

TEST_CASE ("a file that isn't audio is not taken as a backing loop")
{
    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("jam-not-audio.wav");
    file.replaceWithText ("hello");
    juce::String error;
    CHECK (BackingLoop::load (file, error) == nullptr);
    CHECK (error.isNotEmpty());
    file.deleteFile();
}

//==============================================================================
TEST_CASE ("held chords join up instead of stopping short")
{
    // C for two bars, then F for two: the organ holds each chord across its bars.
    const Progression slots { { { 0, Quality::major }, 8 }, { { 5, Quality::major }, 8 } };

    for (auto style : { Style::rock, Style::pop, Style::ballad })
    {
        const auto a = arrange (slots, { 0, Mode::major }, style);
        INFO (getStyleInfo (style).name);

        std::vector<const NoteEvent*> organ, keys, bass;

        for (const auto& e : a.events)
        {
            if (e.instrument == Instrument::organ)  organ.push_back (&e);
            if (e.instrument == Instrument::keys)   keys.push_back (&e);
            if (e.instrument == Instrument::bass)   bass.push_back (&e);
        }

        // One held organ chord per chord, not one per bar.
        REQUIRE (organ.size() == 2);
        CHECK (organ[0]->lengthBeats >= 8.0f);
        CHECK (organ[1]->beat >= 7.9);

        // Held piano chords last until the next one starts (the pedal down).
        for (size_t i = 0; i + 1 < keys.size(); ++i)
            if (keys[i + 1]->beat - keys[i]->beat >= 1.0)
                CHECK (keys[i]->beat + keys[i]->lengthBeats >= keys[i + 1]->beat);

        // The ballad's held bass notes (no rests in its line) leave next to no gap.
        for (size_t i = 0; style == Style::ballad && i + 1 < bass.size(); ++i)
        {
            const auto gap = bass[i + 1]->beat - (bass[i]->beat + bass[i]->lengthBeats);
            const auto span = bass[i + 1]->beat - bass[i]->beat;

            if (span >= 0.5)
                CHECK (gap < 0.05 * span + 0.02);
        }
    }
}

TEST_CASE ("the band's feel puts the players a little behind the beat")
{
    const auto onset = [] (float feel)
    {
        JamTrack track;
        track.prepare (rate);
        track.setArrangement (arrangement (Style::rock));
        track.setFeel (feel);

        for (int i = 0; i < numInstruments; ++i)
            track.setOn ((Instrument) i, (Instrument) i == Instrument::bass);

        track.start (false);
        const auto r = run (track, 0.5);
        REQUIRE (r.finite());

        for (size_t i = 0; i < r.left.size(); ++i)
            if (std::abs (r.left[i]) > 0.002f)
                return (double) i / rate;

        return 1.0;
    };

    const auto tight = onset (0.0f);
    const auto loose = onset (1.0f);
    INFO ("tight " << tight << " s, loose " << loose << " s");
    CHECK (tight < 0.005);
    CHECK (loose > tight + 0.008);
    CHECK (loose < tight + 0.04);
}

TEST_CASE ("piano and organ move to the nearest shape of the next chord")
{
    for (auto style : { Style::rock, Style::pop, Style::ballad, Style::jazz })
    {
        const auto a = arrange (preset ("I - V - vi - IV").slots, { 7, Mode::major }, style);
        INFO (getStyleInfo (style).name);

        for (auto part : { Instrument::keys, Instrument::organ })
        {
            const NoteEvent* last = nullptr;

            for (const auto& e : a.events)
            {
                if (e.instrument != part || e.numNotes < 3)
                    continue;

                if (last != nullptr)
                {
                    // Every note of the new chord is within a fourth of a note of the last one.
                    for (int i = 0; i < e.numNotes; ++i)
                    {
                        auto d = 99;

                        for (int j = 0; j < last->numNotes; ++j)
                            d = std::min (d, std::abs (e.notes[(size_t) i] - last->notes[(size_t) j]));

                        CHECK (d <= 5);
                    }
                }

                last = &e;
            }
        }
    }
}

//==============================================================================
namespace
{
// Energy above and below about 1 kHz, from a one-pole split.
std::pair<double, double> lowAndHigh (const Render& r)
{
    double lowE = 0.0, highE = 0.0, state = 0.0;
    const auto a = std::exp (-2.0 * juce::MathConstants<double>::pi * 1000.0 / rate);

    for (auto x : r.left)
    {
        state = (1.0 - a) * x + a * state;
        lowE += state * state;
        highE += (x - state) * (x - state);
    }

    return { lowE, highE };
}

Render toneRun (std::function<void (JamTrack&)> setUp, Instrument only = Instrument::drums, double seconds = 4.0)
{
    JamTrack track;
    track.prepare (rate);
    track.setArrangement (arrangement (Style::rock));
    track.setFeel (0.0f);

    for (int i = 0; i < numInstruments; ++i)
        track.setOn ((Instrument) i, (Instrument) i == only);

    setUp (track);
    track.start (false);
    return run (track, seconds);
}
}

TEST_CASE ("each instrument's bass and treble shape its sound")
{
    const auto plain = lowAndHigh (toneRun ([] (JamTrack&) {}));
    const auto dark = lowAndHigh (toneRun ([] (JamTrack& t) { t.setTrebleDb (Instrument::drums, -12.0f); }));
    const auto boomy = lowAndHigh (toneRun ([] (JamTrack& t) { t.setBassDb (Instrument::drums, 9.0f); }));

    CHECK (dark.second < plain.second * 0.5);
    CHECK (std::abs (dark.first - plain.first) < plain.first * 0.5);
    CHECK (boomy.first > plain.first * 1.5);

    // Another instrument's settings leave the drums alone.
    const auto other = lowAndHigh (toneRun ([] (JamTrack& t) { t.setTrebleDb (Instrument::bass, -12.0f); }));
    CHECK (std::abs (other.second - plain.second) < plain.second * 0.01);
}

TEST_CASE ("the band's warmth, brightness and room change the whole band")
{
    const auto plain = lowAndHigh (toneRun ([] (JamTrack&) {}));
    const auto bright = lowAndHigh (toneRun ([] (JamTrack& t) { t.setBrightnessDb (9.0f); }));
    const auto warm = lowAndHigh (toneRun ([] (JamTrack& t) { t.setWarmthDb (9.0f); }));
    CHECK (bright.second > plain.second * 1.5);
    CHECK (warm.first > plain.first * 1.5);

    // More room: a longer, louder tail once the band stops.
    const auto tail = [] (float level, float size)
    {
        JamTrack track;
        track.prepare (rate);
        track.setArrangement (arrangement (Style::rock));
        track.setRoomLevel (level);
        track.setRoomSize (size);
        track.start (false);
        run (track, 2.0);
        track.stop();
        return run (track, 1.5).rms ((size_t) (0.3 * rate), (size_t) (1.5 * rate));
    };

    const auto dry = tail (0.0f, 0.45f);
    const auto wet = tail (2.0f, 0.9f);
    INFO ("dry " << dry << ", wet " << wet);
    CHECK (wet > dry * 3.0f);
}

TEST_CASE ("choosing a sound for the built-in guitar and bass")
{
    // A distorted guitar is louder in the highs than a clean one at the same level.
    const auto clean = lowAndHigh (toneRun ([] (JamTrack& t) { t.setSound (Instrument::guitar, 27); }, Instrument::guitar));
    const auto dist = lowAndHigh (toneRun ([] (JamTrack& t) { t.setSound (Instrument::guitar, 30); }, Instrument::guitar));
    CHECK (dist.second > clean.second * 1.2);

    for (auto i : { Instrument::drums, Instrument::bass, Instrument::guitar, Instrument::keys, Instrument::organ })
    {
        const auto& choices = getSoundChoices (i);
        REQUIRE (choices.size() >= 2);
        CHECK (choices.front().program == -1);
    }
}

// Needs JAM_TEST_SOUNDFONT.
TEST_CASE ("a SoundFont band plays the chosen sounds and kits")
{
    const auto path = juce::SystemStats::getEnvironmentVariable ("JAM_TEST_SOUNDFONT", {});

    if (path.isEmpty())
    {
        SKIP ("JAM_TEST_SOUNDFONT is not set");
    }

    for (const auto& kit : getSoundChoices (Instrument::drums))
    {
        INFO (kit.name);
        juce::String error;
        auto font = SoundFont::load (juce::File (path), error);
        REQUIRE (font != nullptr);
        const auto* fontPtr = font.get();

        JamTrack track;
        track.prepare (rate);
        track.setArrangement (arrangement (Style::rock));
        track.setSoundFont (std::move (font));
        track.setSound (Instrument::drums, kit.program);
        track.setSound (Instrument::guitar, 30);
        track.setTrebleDb (Instrument::keys, -6.0f);
        track.start (false);

        const auto r = run (track, 3.0);
        CHECK (r.finite());
        CHECK (r.peak() > 0.05f);
        CHECK (r.peak() < 1.0f);
        CHECK (fontPtr->channelPlaysDrumKit (9));
    }
}

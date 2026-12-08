#include "JamTrack.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include "JamTone.h"

#include <algorithm>
#include <cmath>

using jam::Instrument;

namespace
{
struct PartMix
{
    float defaultDb;
    bool defaultOn;
    float pan;        // -1 left to 1 right
    float reverb;     // how much goes to the room
};

const std::array<PartMix, jam::numInstruments> mix { {
    { -3.0f, true,  0.0f,  0.10f },   // drums (panned inside the kit)
    { -2.0f, true,  0.0f,  0.0f  },   // bass
    { -4.0f, true, -0.35f, 0.18f },   // rhythm guitar
    { -5.0f, true,  0.3f,  0.28f },   // piano
    { -9.0f, false, 0.1f,  0.30f },   // organ
} };

constexpr double stopFadeSeconds = 0.05;
}

JamTrack::JamTrack()
{
    for (size_t i = 0; i < mix.size(); ++i)
    {
        levelsDb[i].store (mix[i].defaultDb);
        enabled[i].store (mix[i].defaultOn);
    }
}

JamTrack::~JamTrack()
{
    delete pending.exchange (nullptr);
    delete queued.exchange (nullptr);
    delete retired.exchange (nullptr);
    delete pendingFont.exchange (nullptr);
    delete retiredFont.exchange (nullptr);
    delete pendingLoop.exchange (nullptr);
    delete retiredLoop.exchange (nullptr);
}

//==============================================================================
int jam::BackingLoop::barsNear (double seconds, double bpm) noexcept
{
    const auto bars = seconds * bpm / 60.0 / 4.0;
    return juce::jlimit (1, 64, (int) std::lround (bars));
}

std::unique_ptr<jam::BackingLoop> jam::BackingLoop::load (const juce::File& file, juce::String& error)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

    if (reader == nullptr)
    {
        error = "It isn't an audio file this can read (MP3, WAV, FLAC, Ogg or AIFF).";
        return nullptr;
    }

    if (reader->lengthInSamples < 1 || reader->sampleRate <= 0.0)
    {
        error = "The file is empty.";
        return nullptr;
    }

    const auto seconds = (double) reader->lengthInSamples / reader->sampleRate;

    if (seconds > maxSeconds)
    {
        error = "It is longer than 5 minutes. Use a loop of a few bars.";
        return nullptr;
    }

    auto loop = std::make_unique<BackingLoop>();
    const auto channels = juce::jlimit (1, 2, (int) reader->numChannels);
    loop->audio.setSize (channels, (int) reader->lengthInSamples);
    reader->read (&loop->audio, 0, (int) reader->lengthInSamples, 0, true, channels > 1);
    loop->sampleRate = reader->sampleRate;
    loop->file = file;
    loop->bars = barsNear (seconds, 100.0);
    return loop;
}

void JamTrack::setBackingLoop (std::unique_ptr<jam::BackingLoop> loop)
{
    collectGarbage();

    if (loop != nullptr)
    {
        // The UI keeps a description of the loop, without its audio.
        auto info = std::make_shared<jam::BackingLoop>();
        info->sampleRate = loop->sampleRate;
        info->bars = loop->bars;
        info->file = loop->file;
        info->audio.setSize (1, loop->audio.getNumSamples(), false, false, true);
        backingLoopInfo = std::move (info);
    }
    else
    {
        backingLoopInfo.reset();
    }

    delete pendingLoop.exchange (loop.release());
    loopRequested.store (true);
}

void JamTrack::swapBackingLoop() noexcept
{
    if (! loopRequested.load() || retiredLoop.load() != nullptr)
        return;

    loopRequested.store (false);
    retiredLoop.store (currentLoop.release());
    currentLoop.reset (pendingLoop.exchange (nullptr));
    backingLoopGain = 0.0f;
}

void JamTrack::renderBackingLoop (float* left, float* right, int numSamples, int firstSample, double samplesPerBeat) noexcept
{
    const auto* loop = currentLoop.get();

    if (loop == nullptr || firstSample >= numSamples)
        return;

    const auto target = backingLoopOn.load (std::memory_order_relaxed)
                            ? juce::Decibels::decibelsToGain (backingLoopDb.load (std::memory_order_relaxed))
                                  * juce::Decibels::decibelsToGain (masterDb.load (std::memory_order_relaxed))
                            : 0.0f;
    const auto frames = loop->audio.getNumSamples();
    const auto loopBeats = loop->bars * 4.0;
    const auto framesPerBeat = frames / loopBeats;
    const auto* srcLeft = loop->audio.getReadPointer (0);
    const auto* srcRight = loop->audio.getReadPointer (loop->audio.getNumChannels() > 1 ? 1 : 0);
    const bool mono = left == right;
    const auto count = numSamples - firstSample;
    const auto step = (target - backingLoopGain) / (float) count;

    for (int i = 0; i < count; ++i)
    {
        const auto beat = std::fmod (loopBeat + i / samplesPerBeat, loopBeats);
        const auto at = beat * framesPerBeat;
        const auto index = juce::jlimit (0, frames - 1, (int) at);
        const auto next = index + 1 < frames ? index + 1 : 0;
        const auto t = (float) (at - index);
        const auto g = (backingLoopGain + step * (float) (i + 1)) * fade;
        const auto l = (srcLeft[index] + t * (srcLeft[next] - srcLeft[index])) * g;
        const auto r = (srcRight[index] + t * (srcRight[next] - srcRight[index])) * g;
        const auto o = firstSample + i;

        if (mono)
        {
            left[o] += 0.5f * (l + r);
        }
        else
        {
            left[o] += l;
            right[o] += r;
        }
    }

    backingLoopGain = target;
    loopBeat = std::fmod (loopBeat + count / samplesPerBeat, loopBeats);
}

void JamTrack::setSoundFont (std::unique_ptr<jam::SoundFont> font)
{
    collectGarbage();
    soundFontFile = font != nullptr ? font->getFile() : juce::File();
    delete pendingFont.exchange (font.release());
    fontRequested.store (true);
}

void JamTrack::swapSoundFont() noexcept
{
    if (! fontRequested.load() || retiredFont.load() != nullptr)
        return;

    fontRequested.store (false);
    soundFontBand.stopAll();
    retiredFont.store (currentFont.release());
    currentFont.reset (pendingFont.exchange (nullptr));

    for (int i = 0; i < jam::numInstruments; ++i)
        soundFontBand.setSoundOverride ((Instrument) i, appliedSounds[(size_t) i]);

    soundFontBand.use (currentFont.get(), current.get());
}

void JamTrack::prepare (double newSampleRate)
{
    sampleRate = newSampleRate;

    drums.prepare (sampleRate);
    bass.prepare (sampleRate);
    guitar.prepare (sampleRate);
    keys.prepare (sampleRate);
    organ.prepare (sampleRate);
    soundFontBand.prepare (sampleRate);

    room.setSampleRate (sampleRate);
    juce::Reverb::Parameters params;
    params.roomSize = 0.45f;
    params.damping = 0.55f;
    params.wetLevel = 1.0f;
    params.dryLevel = 0.0f;
    params.width = 1.0f;
    room.setParameters (params);
    room.reset();

    for (auto& eq : partEq)
        eq.prepare (sampleRate, 180.0f, 3000.0f);

    bandEq.prepare (sampleRate, 220.0f, 5000.0f);
    appliedRoomSize = -1.0f;

    gains.fill (0.0f);
    fade = 1.0f;
    stopping = false;

    if (current != nullptr)
    {
        applySounds();
    }
}

void JamTrack::setLevelDb (Instrument instrument, float db) noexcept
{
    levelsDb[(size_t) instrument].store (juce::jlimit (minLevelDb, maxLevelDb, db));
}

void JamTrack::setArrangement (jam::Arrangement arrangement)
{
    collectGarbage();
    lengthBeats.store (arrangement.lengthBeats);
    looping.store (arrangement.loops);
    delete pending.exchange (new jam::Arrangement (std::move (arrangement)));
}

void JamTrack::queueArrangement (jam::Arrangement arrangement, bool atNextBar)
{
    collectGarbage();
    queuedAtBar.store (atNextBar);
    delete queued.exchange (new jam::Arrangement (std::move (arrangement)));
}

void JamTrack::cancelQueued()
{
    delete queued.exchange (nullptr);
}

void JamTrack::collectGarbage()
{
    delete retired.exchange (nullptr);
    delete retiredFont.exchange (nullptr);
    delete retiredLoop.exchange (nullptr);
}

//==============================================================================
void JamTrack::swapArrangement() noexcept
{
    // The old loop goes to `retired` for the message thread to free, so wait until that is empty.
    if (retired.load() != nullptr)
        return;

    auto* fresh = pending.exchange (nullptr);

    if (fresh == nullptr)
        return;

    retired.store (current.release());
    current.reset (fresh);
    playingTag.store (current->tag);

    applySounds();

    if (running && position >= startBeat)
        seekTo (std::fmod (position, current->lengthBeats));
    else if (running)
        seekTo (position);
}

void JamTrack::seekTo (double beat) noexcept
{
    position = beat;
    cursor = 0;

    if (current == nullptr)
        return;

    // During the count-in, the band is waiting to come in at startBeat.
    const auto target = beat < startBeat ? startBeat : beat;
    const auto it = std::lower_bound (current->events.begin(), current->events.end(), target,
                                      [] (const jam::NoteEvent& e, double b) { return e.beat < b; });
    cursor = (size_t) std::distance (current->events.begin(), it);
}

void JamTrack::stopAllVoices() noexcept
{
    numDelayed = 0;
    drums.stopAll();
    bass.stopAll();
    guitar.stopAll();
    keys.stopAll();
    organ.stopAll();
    soundFontBand.stopAll();
}

void JamTrack::applyRequests() noexcept
{
    switch (request.exchange (Request::none))
    {
        case Request::start:
            stopAllVoices();
            fade = 1.0f;
            stopping = false;
            running = true;
        {
            const auto from = current != nullptr && requestedFromBeat.load() < current->lengthBeats ? requestedFromBeat.load() : 0.0;
            startBeat = from;
            loopBeat = currentLoop != nullptr ? std::fmod (from, currentLoop->bars * 4.0) : from;
            backingLoopGain = 0.0f;
            seekTo (requestedCountIn.load() ? from - (double) countInBeats : from);
            playing.store (true);
            justStarted.store (true);
            break;
        }

        case Request::stop:
            if (running)
                stopping = true;   // fades out, then silences the voices

            running = false;
            playing.store (false);
            break;

        case Request::none:
            break;
    }
}

//==============================================================================
void JamTrack::fire (const jam::NoteEvent& e, double samplesPerBeat) noexcept
{
    if (! enabled[(size_t) e.instrument].load (std::memory_order_relaxed))
        return;

    const auto length = (int) (e.lengthBeats * samplesPerBeat);
    const auto amount = feel.load (std::memory_order_relaxed);

    if (amount <= 0.001f)
    {
        play (e, length);
        return;
    }

    // Each player's own pocket: the drums drive, the bass and chords sit a
    // touch behind them, by a slightly different amount on every note. Only
    // delays are possible here, so the time is measured from the beat.
    float laidBackMs = 0.0f, spreadMs = 0.0f, levelSpread = 0.0f;

    switch (e.instrument)
    {
        case Instrument::drums:
        {
            const auto drum = (jam::Drum) e.kind;
            const bool timekeeper = drum == jam::Drum::kick || drum == jam::Drum::snare || drum == jam::Drum::crash;
            laidBackMs = 0.0f;
            spreadMs = timekeeper ? 3.0f : 7.0f;
            levelSpread = timekeeper ? 0.06f : 0.16f;
            break;
        }
        case Instrument::bass:   laidBackMs = 5.0f; spreadMs = 7.0f;  levelSpread = 0.08f; break;
        case Instrument::guitar: laidBackMs = 6.0f; spreadMs = 10.0f; levelSpread = 0.12f; break;
        case Instrument::keys:   laidBackMs = 5.0f; spreadMs = 10.0f; levelSpread = 0.12f; break;
        case Instrument::organ:  laidBackMs = 4.0f; spreadMs = 6.0f;  levelSpread = 0.06f; break;
    }

    // 0.5 is a natural band; 1 is twice as loose.
    const auto scale = amount * 2.0f;
    auto event = e;
    event.velocity = juce::jlimit (0.05f, 1.0f, e.velocity * (1.0f + (feelRandom.nextFloat() * 2.0f - 1.0f) * levelSpread * scale));
    const auto ms = (laidBackMs + feelRandom.nextFloat() * spreadMs) * scale;
    const auto delay = (int) (ms * 0.001 * sampleRate);

    if (delay <= 0 || numDelayed >= maxDelayed)
    {
        play (event, length);
        return;
    }

    delayed[(size_t) numDelayed++] = { event, delay, juce::jmax (1, length - delay / 2) };
}

void JamTrack::runDelayed (int numSamples) noexcept
{
    for (int i = 0; i < numDelayed;)
    {
        auto& d = delayed[(size_t) i];
        d.samplesLeft -= numSamples;

        if (d.samplesLeft > 0)
        {
            ++i;
            continue;
        }

        const auto event = d.event;
        const auto length = d.length;
        delayed[(size_t) i] = delayed[(size_t) --numDelayed];
        play (event, length);
    }
}

void JamTrack::play (const jam::NoteEvent& e, int length) noexcept
{
    if (soundFontBand.isActive())
    {
        soundFontBand.play (e, length);
        return;
    }

    switch (e.instrument)
    {
        case Instrument::drums:
            drums.trigger ((jam::Drum) e.kind, e.velocity);
            break;

        case Instrument::bass:
            if (e.numNotes > 0)
                bass.noteOn (e.notes[0], e.velocity, length);
            break;

        case Instrument::guitar:
            guitar.play (e, length);
            break;

        case Instrument::keys:
            for (int i = 0; i < e.numNotes; ++i)
                keys.noteOn (e.notes[(size_t) i], e.velocity, length);
            break;

        case Instrument::organ:
            for (int i = 0; i < e.numNotes; ++i)
                organ.noteOn (e.notes[(size_t) i], e.velocity, length);
            break;
    }
}

void JamTrack::fireEvents (double from, double to, double samplesPerBeat, int chunkStart) noexcept
{
    // Note the first bar line in the block, for a looper that keeps in time with the band.
    if (barLineOffset < 0)
    {
        const auto line = std::ceil (from / 4.0) * 4.0;

        if (line >= startBeat && line < to)
            barLineOffset = chunkStart + (int) ((line - from) * samplesPerBeat);
    }

    // The count-in: a stick click on each beat before the loop starts.
    if (from < startBeat)
        for (auto beat = std::ceil (from - startBeat); beat < juce::jmin (to - startBeat, 0.0); beat += 1.0)
            if (enabled[(size_t) Instrument::drums].load (std::memory_order_relaxed))
                drums.trigger (jam::Drum::sideStick, beat <= -(double) countInBeats ? 1.0f : 0.8f);

    if (to <= startBeat || current == nullptr || current->lengthBeats <= 0.0)
    {
        position = to;
        return;
    }

    for (;;)
    {
        const auto& events = current->events;
        const auto length = current->lengthBeats;

        // A lined-up arrangement can take over at the next bar line.
        if (queuedAtBar.load (std::memory_order_relaxed) && queued.load (std::memory_order_relaxed) != nullptr)
        {
            const auto bar = std::ceil (juce::jmax (from, startBeat) / 4.0) * 4.0;

            if (bar < to && bar < length)
            {
                while (cursor < events.size() && events[cursor].beat < bar)
                    fire (events[cursor++], samplesPerBeat);

                if (takeQueued())
                {
                    to -= bar;
                    from = 0.0;
                    cursor = 0;
                    startBeat = 0.0;
                    continue;
                }
            }
        }

        const auto end = juce::jmin (to, length);

        while (cursor < events.size() && events[cursor].beat < end)
            fire (events[cursor++], samplesPerBeat);

        if (to < length)
            break;

        // At the end of the loop, a lined-up arrangement takes over.
        if (queued.load (std::memory_order_relaxed) != nullptr && takeQueued())
        {
            to -= length;
            from = 0.0;
            cursor = 0;
            startBeat = 0.0;

            if (to <= 0.0)
                break;

            continue;
        }

        if (! current->loops)
        {
            // A song that plays once: let the last notes ring and stop.
            running = false;
            playing.store (false);
            position = length;
            return;
        }

        // Round to the top of the loop.
        to -= length;
        from = 0.0;
        cursor = 0;
        startBeat = 0.0;

        if (to <= 0.0)
            break;
    }

    position = to;
}

bool JamTrack::takeQueued() noexcept
{
    // The old loop goes to `retired` for the message thread to free; if that is
    // still full, try again at the next chance.
    if (retired.load() != nullptr)
        return false;

    auto* next = queued.exchange (nullptr);

    if (next == nullptr)
        return false;

    retired.store (current.release());
    current.reset (next);
    lengthBeats.store (current->lengthBeats);
    looping.store (current->loops);
    playingTag.store (current->tag);

    applySounds();
    return true;
}

jam::BandTone JamTrack::getTone() const
{
    jam::BandTone tone;

    for (int i = 0; i < jam::numInstruments; ++i)
    {
        const auto instrument = (Instrument) i;
        tone.sounds[(size_t) i] = getSound (instrument);
        tone.bassDb[(size_t) i] = getBassDb (instrument);
        tone.trebleDb[(size_t) i] = getTrebleDb (instrument);
        tone.reverb[(size_t) i] = getReverb (instrument);
    }

    tone.roomSize = getRoomSize();
    tone.roomLevel = getRoomLevel();
    tone.warmthDb = getWarmthDb();
    tone.brightnessDb = getBrightnessDb();
    return tone;
}

void JamTrack::setTone (const jam::BandTone& tone)
{
    for (int i = 0; i < jam::numInstruments; ++i)
    {
        const auto instrument = (Instrument) i;
        setSound (instrument, tone.sounds[(size_t) i]);
        setBassDb (instrument, tone.bassDb[(size_t) i]);
        setTrebleDb (instrument, tone.trebleDb[(size_t) i]);
        setReverb (instrument, tone.reverb[(size_t) i]);
    }

    setRoomSize (tone.roomSize);
    setRoomLevel (tone.roomLevel);
    setWarmthDb (tone.warmthDb);
    setBrightnessDb (tone.brightnessDb);
}

void JamTrack::applySounds() noexcept
{
    // The player's choices of sound, over the style's.
    for (int i = 0; i < jam::numInstruments; ++i)
    {
        appliedSounds[(size_t) i] = sounds[(size_t) i].load (std::memory_order_relaxed);
        soundFontBand.setSoundOverride ((Instrument) i, appliedSounds[(size_t) i]);
    }

    if (current == nullptr)
        return;

    const auto choiceFor = [this] (Instrument i) -> const jam::SoundChoice*
    {
        const auto program = appliedSounds[(size_t) i];

        if (program < 0)
            return nullptr;

        for (const auto& choice : jam::getSoundChoices (i))
            if (choice.program == program)
                return &choice;

        return nullptr;
    };

    const auto* guitarChoice = choiceFor (Instrument::guitar);
    guitar.setDrive (guitarChoice != nullptr && guitarChoice->drive >= 0.0f ? guitarChoice->drive : current->guitarDrive);

    const auto bassProgram = appliedSounds[(size_t) Instrument::bass];
    bass.setUpright (bassProgram < 0 ? current->uprightBass : bassProgram == 32);

    const auto organProgram = appliedSounds[(size_t) Instrument::organ];
    organ.setPercussive (organProgram < 0 ? current->percussiveOrgan : organProgram == 17);

    soundFontBand.chooseSounds (*current);
}

void JamTrack::renderChunk (float* left, float* right, int numSamples, double samplesPerBeat, int chunkStart) noexcept
{
    for (auto& part : parts)
        std::fill (part.begin(), part.begin() + numSamples, 0.0f);

    std::fill (drumRight.begin(), drumRight.begin() + numSamples, 0.0f);
    std::fill (sendLeft.begin(), sendLeft.begin() + numSamples, 0.0f);
    std::fill (sendRight.begin(), sendRight.begin() + numSamples, 0.0f);

    // The backing loop plays from where the band comes in after the count-in.
    int loopFrom = numSamples;

    if (running && current != nullptr)
        loopFrom = juce::jlimit (0, numSamples, (int) std::ceil ((startBeat - position) * samplesPerBeat));

    if (running && current != nullptr)
        fireEvents (position, position + numSamples / samplesPerBeat, samplesPerBeat, chunkStart);

    if (numDelayed > 0)
        runDelayed (numSamples);

    drums.render (parts[(size_t) Instrument::drums].data(), drumRight.data(), numSamples);
    bass.render (parts[(size_t) Instrument::bass].data(), numSamples);
    guitar.render (parts[(size_t) Instrument::guitar].data(), numSamples);
    keys.render (parts[(size_t) Instrument::keys].data(), numSamples);
    organ.render (parts[(size_t) Instrument::organ].data(), numSamples);

    // Stopping fades the band out quickly instead of cutting it off.
    auto fadeEnd = fade;

    if (stopping)
    {
        fadeEnd = juce::jmax (0.0f, fade - (float) (numSamples / (stopFadeSeconds * sampleRate)));

        if (fadeEnd <= 0.0f)
        {
            stopAllVoices();
            stopping = false;
        }
    }

    const auto master = juce::Decibels::decibelsToGain (masterDb.load (std::memory_order_relaxed));
    const bool mono = left == right;

    for (size_t p = 0; p < parts.size(); ++p)
    {
        std::fill (partLeft[p].begin(), partLeft[p].begin() + numSamples, 0.0f);
        std::fill (partRight[p].begin(), partRight[p].begin() + numSamples, 0.0f);
    }

    // The built-in instruments, at their levels and places.
    for (size_t p = 0; p < parts.size(); ++p)
    {
        const auto target = enabled[p].load (std::memory_order_relaxed)
                                ? juce::Decibels::decibelsToGain (levelsDb[p].load (std::memory_order_relaxed)) * master
                                : 0.0f;
        const auto startGain = gains[p];
        const auto step = (target - startGain) / (float) numSamples;
        const auto fadeStep = (fadeEnd - fade) / (float) numSamples;
        const auto& part = parts[p];
        const auto pan = mix[p].pan;
        const auto panLeft = juce::jmin (1.0f, 1.0f - pan);
        const auto panRight = juce::jmin (1.0f, 1.0f + pan);
        auto* outLeft = partLeft[p].data();
        auto* outRight = partRight[p].data();

        for (int i = 0; i < numSamples; ++i)
        {
            const auto g = (startGain + step * (float) (i + 1)) * (fade + fadeStep * (float) (i + 1));

            if (p == (size_t) Instrument::drums)
            {
                outLeft[i] = part[(size_t) i] * g;
                outRight[i] = drumRight[(size_t) i] * g;
            }
            else
            {
                outLeft[i] = part[(size_t) i] * g * panLeft;
                outRight[i] = part[(size_t) i] * g * panRight;
            }
        }

        gains[p] = target;
    }

    // A SoundFont band plays each instrument into the same places, at the same levels.
    if (soundFontBand.isActive())
    {
        std::array<float, jam::numInstruments> fontGains {};
        std::array<float*, jam::numInstruments> lefts {}, rights {};

        for (size_t p = 0; p < fontGains.size(); ++p)
        {
            fontGains[p] = gains[p] * fade;
            lefts[p] = partLeft[p].data();
            rights[p] = partRight[p].data();
        }

        soundFontBand.render (lefts, rights, numSamples, fontGains);
    }

    // Each instrument's tone, then into the band and the room.
    const auto roomLevel = reverbAmount.load (std::memory_order_relaxed);
    std::fill (busLeft.begin(), busLeft.begin() + numSamples, 0.0f);
    std::fill (busRight.begin(), busRight.begin() + numSamples, 0.0f);

    for (size_t p = 0; p < parts.size(); ++p)
    {
        auto* l = partLeft[p].data();
        auto* r = partRight[p].data();
        partEq[p].process (l, r, numSamples, bassDb[p].load (std::memory_order_relaxed), trebleDb[p].load (std::memory_order_relaxed));
        const auto send = mix[p].reverb * partReverb[p].load (std::memory_order_relaxed) * roomLevel;

        for (int i = 0; i < numSamples; ++i)
        {
            busLeft[(size_t) i] += l[i];
            busRight[(size_t) i] += r[i];
            sendLeft[(size_t) i] += l[i] * send;
            sendRight[(size_t) i] += r[i] * send;
        }
    }

    fade = stopping || fadeEnd > 0.0f ? fadeEnd : 1.0f;

    if (! stopping && ! running)
        fade = 1.0f;

    // The room: its size can change while playing.
    if (const auto size = roomSize.load (std::memory_order_relaxed); ! juce::exactlyEqual (size, appliedRoomSize))
    {
        juce::Reverb::Parameters params;
        params.roomSize = juce::jlimit (0.0f, 1.0f, size);
        params.damping = 0.55f;
        params.wetLevel = 1.0f;
        params.dryLevel = 0.0f;
        params.width = 1.0f;
        room.setParameters (params);
        appliedRoomSize = size;
    }

    room.processStereo (sendLeft.data(), sendRight.data(), numSamples);

    for (int i = 0; i < numSamples; ++i)
    {
        busLeft[(size_t) i] += sendLeft[(size_t) i];
        busRight[(size_t) i] += sendRight[(size_t) i];
    }

    // The whole band's warmth and brightness.
    bandEq.process (busLeft.data(), busRight.data(), numSamples,
                    warmthDb.load (std::memory_order_relaxed), brightnessDb.load (std::memory_order_relaxed));

    for (int i = 0; i < numSamples; ++i)
    {
        if (mono)
        {
            left[i] += 0.5f * (busLeft[(size_t) i] + busRight[(size_t) i]);
        }
        else
        {
            left[i] += busLeft[(size_t) i];
            right[i] += busRight[(size_t) i];
        }
    }

    if (running || stopping)
        renderBackingLoop (left, right, numSamples, running ? loopFrom : 0, samplesPerBeat);
}

double JamTrack::tempoAt (double beat, double fallback) const noexcept
{
    if (current == nullptr || current->tempoMap.empty())
        return fallback;

    const auto& map = current->tempoMap;
    const auto it = std::upper_bound (map.begin(), map.end(), beat,
                                      [] (double b, const jam::Arrangement::TempoChange& t) { return b < t.beat; });

    return it == map.begin() ? map.front().bpm : std::prev (it)->bpm;
}

void JamTrack::process (float* left, float* right, int numSamples, double bpm) noexcept
{
    swapArrangement();
    swapSoundFont();
    swapBackingLoop();

    if (soundsChanged.exchange (false))
        applySounds();

    applyRequests();
    barLineOffset = -1;

    for (int offset = 0; offset < numSamples; offset += chunk)
    {
        const auto count = juce::jmin (chunk, numSamples - offset);
        const auto samplesPerBeat = 60.0 * sampleRate / juce::jlimit (20.0, 400.0, tempoAt (position, bpm));
        renderChunk (left + offset, right + offset, count, samplesPerBeat, offset);
    }

    positionBeats.store (position);
}

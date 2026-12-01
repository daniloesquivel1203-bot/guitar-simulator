#include "JamSoundFont.h"

#include <juce_audio_basics/juce_audio_basics.h>

JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE ("-Wall", "-Wextra", "-Wconversion", "-Wsign-conversion", "-Wshadow",
                                     "-Wfloat-equal", "-Wcast-align", "-Wimplicit-fallthrough", "-Wmissing-prototypes",
                                     "-Wzero-as-null-pointer-constant", "-Wold-style-cast", "-Wuseless-cast",
                                     "-Wdouble-promotion", "-Wfloat-conversion", "-Wsign-compare", "-Wunused-parameter",
                                     "-Wunused-function", "-Wcast-qual", "-Wredundant-decls", "-Wswitch-enum",
                                     "-Wshorten-64-to-32", "-Wcomma", "-Wextra-semi", "-Wmissing-field-initializers")
JUCE_BEGIN_IGNORE_WARNINGS_MSVC (4100 4127 4189 4244 4245 4267 4305 4456 4457 4701 4702 4706 4996)
#define TSF_IMPLEMENTATION
#include <tsf.h>
JUCE_END_IGNORE_WARNINGS_MSVC
JUCE_END_IGNORE_WARNINGS_GCC_LIKE

namespace jam
{
namespace
{
constexpr int drumChannel = 9;
constexpr int maxVoices = 128;
constexpr float outputGain = 0.6f;
constexpr double drumRingSeconds = 2.0;   // drum hits are let go after this, so their voices free up

int channelFor (Instrument instrument)
{
    switch (instrument)
    {
        case Instrument::drums:  return drumChannel;
        case Instrument::bass:   return 0;
        case Instrument::guitar: return 1;
        case Instrument::keys:   return 2;
        case Instrument::organ:  return 3;
    }

    return 0;
}

Instrument instrumentOnChannel (int channel)
{
    switch (channel)
    {
        case drumChannel: return Instrument::drums;
        case 1:  return Instrument::guitar;
        case 2:  return Instrument::keys;
        case 3:  return Instrument::organ;
        default: return Instrument::bass;
    }
}

/** General MIDI drum notes for the kit's pieces. */
int drumNote (Drum drum)
{
    switch (drum)
    {
        case Drum::kick:       return 36;
        case Drum::snare:      return 38;
        case Drum::sideStick:  return 37;
        case Drum::closedHat:  return 42;
        case Drum::openHat:    return 46;
        case Drum::pedalHat:   return 44;
        case Drum::ride:       return 51;
        case Drum::rideBell:   return 53;
        case Drum::crash:      return 49;
        case Drum::highTom:    return 50;
        case Drum::midTom:     return 47;
        case Drum::lowTom:     return 43;
    }

    return 38;
}

/** Ends every note at once. Unlike tsf_reset(), this keeps each channel's
    instrument and doesn't free or allocate memory, so it is safe on the audio
    thread. (tsf_reset() put every channel, drums included, back on a piano.) */
void silence (tsf* f) noexcept
{
    for (int channel = 0; channel < 16; ++channel)
        tsf_channel_sounds_off_all (f, channel);
}

// Matches JamTrack's built-in mix: guitar a little left, piano a little right.
constexpr std::array<float, numInstruments> pans { 0.5f, 0.5f, 0.33f, 0.65f, 0.55f };

// Level trims so a General MIDI SoundFont sits like the built-in band: its
// drums play about 6 dB quieter and its piano and guitar a little quieter.
constexpr std::array<float, numInstruments> trims { 2.0f, 1.0f, 1.25f, 1.4f, 1.0f };
}

//==============================================================================
std::unique_ptr<SoundFont> SoundFont::load (const juce::File& file, juce::String& error)
{
    juce::MemoryBlock data;

    if (! file.existsAsFile() || ! file.loadFileAsData (data) || data.getSize() < 12)
    {
        error = "Could not read \"" + file.getFileName() + "\".";
        return nullptr;
    }

    if (data.getSize() > (size_t) std::numeric_limits<int>::max())
    {
        error = "\"" + file.getFileName() + "\" is too big.";
        return nullptr;
    }

    auto* font = tsf_load_memory (data.getData(), (int) data.getSize());

    if (font == nullptr || tsf_get_presetcount (font) == 0)
    {
        if (font != nullptr)
            tsf_close (font);

        error = "\"" + file.getFileName() + "\" is not a SoundFont (.sf2) file, or it is damaged.";
        return nullptr;
    }

    std::unique_ptr<SoundFont> result (new SoundFont());
    result->font = font;
    result->file = file;

    // One player per instrument, sharing the samples. Copies are taken before
    // the original gets voices, as tsf_copy() expects.
    for (auto& part : result->parts)
    {
        part = tsf_copy (font);

        if (part == nullptr)
        {
            error = "Not enough memory for \"" + file.getFileName() + "\".";
            return nullptr;
        }
    }

    // Everything that can allocate memory happens here, before the audio thread sees it.
    for (auto* f : result->parts)
    {
        tsf_set_output (f, TSF_STEREO_INTERLEAVED, 48000, 0.0f);
        tsf_set_max_voices (f, maxVoices);

        for (int channel = 0; channel < 16; ++channel)
            tsf_channel_set_presetnumber (f, channel, 0, channel == drumChannel ? 1 : 0);
    }

    return result;
}

SoundFont::~SoundFont()
{
    for (auto* part : parts)
        if (part != nullptr)
            tsf_close (part);

    if (font != nullptr)
        tsf_close (font);
}

bool SoundFont::channelPlaysDrumKit (int channel) const noexcept
{
    auto* f = parts[(size_t) instrumentOnChannel (channel)];
    const auto index = tsf_channel_get_preset_index (f, channel);
    return index >= 0 && index < f->presetNum && f->presets[index].bank >= 128;
}

juce::File SoundFont::getDefaultFolder()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
        .getChildFile ("Guitar Simulator")
        .getChildFile ("SoundFonts");
}

//==============================================================================
void SoundFontBand::prepare (double newSampleRate)
{
    sampleRate = newSampleRate;
    numScheduled = 0;

    if (font != nullptr)
    {
        for (int i = 0; i < numInstruments; ++i)
        {
            tsf_set_output (font->get ((Instrument) i), TSF_STEREO_INTERLEAVED, (int) sampleRate, 0.0f);
            silence (font->get ((Instrument) i));
        }
    }
}

void SoundFontBand::use (SoundFont* newFont, const Arrangement* arrangement) noexcept
{
    stopAll();
    font = newFont;
    numScheduled = 0;

    if (font == nullptr)
        return;

    for (int i = 0; i < numInstruments; ++i)
    {
        auto* f = font->get ((Instrument) i);
        tsf_set_output (f, TSF_STEREO_INTERLEAVED, (int) sampleRate, 0.0f);
        silence (f);
        tsf_channel_set_pan (f, channelFor ((Instrument) i), pans[(size_t) i]);
    }

    // The standard drum kit (bank 128) on the drum channel.
    tsf_channel_set_presetnumber (font->get (Instrument::drums), drumChannel, 0, 1);

    if (arrangement != nullptr)
        chooseSounds (*arrangement);
}

void SoundFontBand::chooseSounds (const Arrangement& arrangement) noexcept
{
    if (font == nullptr)
        return;

    const auto pick = [&] (Instrument instrument, int fallback)
    {
        const auto chosen = arrangement.programs[(size_t) instrument];
        const auto mine = overrides[(size_t) instrument];
        const auto program = juce::isPositiveAndBelow (mine, 128) ? mine
                           : juce::isPositiveAndBelow (chosen, 128) ? chosen : fallback;
        const auto channel = channelFor (instrument);
        auto* f = font->get (instrument);

        if (tsf_channel_get_preset_number (f, channel) != program
            && ! tsf_channel_set_presetnumber (f, channel, program, 0))
            tsf_channel_set_presetnumber (f, channel, fallback, 0);
    };

    // The drum kit: the player's choice, or the standard kit. A kit the
    // SoundFont doesn't have falls back to the standard one.
    {
        auto* f = font->get (Instrument::drums);
        const auto kit = juce::isPositiveAndBelow (overrides[(size_t) Instrument::drums], 128) ? overrides[(size_t) Instrument::drums] : 0;

        if (tsf_channel_get_preset_number (f, drumChannel) != kit && ! tsf_channel_set_presetnumber (f, drumChannel, kit, 1))
            tsf_channel_set_presetnumber (f, drumChannel, 0, 1);
    }

    pick (Instrument::bass, arrangement.uprightBass ? 32 : 33);
    pick (Instrument::guitar, arrangement.guitarDrive > 0.8f ? 30 : arrangement.guitarDrive > 0.0f ? 29 : 27);
    pick (Instrument::keys, 0);
    pick (Instrument::organ, arrangement.percussiveOrgan ? 17 : 16);
}

void SoundFontBand::stopAll() noexcept
{
    numScheduled = 0;

    if (font != nullptr)
        for (int i = 0; i < numInstruments; ++i)
            silence (font->get ((Instrument) i));
}

void SoundFontBand::schedule (int delay, int channel, int key, float velocity, int id) noexcept
{
    if (numScheduled >= maxScheduled)
        return;

    scheduled[(size_t) numScheduled++] = { juce::jmax (0, delay), (std::int8_t) channel, (std::int8_t) key, velocity, id };
}

void SoundFontBand::startNote (int channel, int key, float velocity, int id) noexcept
{
    auto* f = font->get (instrumentOnChannel (channel));
    tsf_channel_note_off (f, channel, key);
    tsf_channel_note_on (f, channel, key, velocity);
    playingId[(size_t) channel][(size_t) key] = id;
}

void SoundFontBand::play (const NoteEvent& e, int lengthSamples) noexcept
{
    if (font == nullptr)
        return;

    if (e.instrument == Instrument::drums)
    {
        // Drums get a note-off too. Some kits' samples hold until they are let go,
        // and held notes would fill up every voice until the band went quiet.
        const auto key = drumNote ((Drum) e.kind);
        const auto id = nextId++;
        startNote (drumChannel, key, e.velocity, id);
        schedule ((int) (sampleRate * drumRingSeconds), drumChannel, key, 0.0f, id);
        return;
    }

    const auto channel = channelFor (e.instrument);
    auto velocity = e.velocity;
    auto length = lengthSamples;
    int gap = 0;

    if (e.instrument == Instrument::guitar)
    {
        // Strums spread the strings out; muted notes are short and soft.
        const auto articulation = (Articulation) e.kind;
        gap = e.numNotes > 1 ? (int) (sampleRate * (e.strumUp ? 0.007 : 0.010)) : 0;

        if (articulation == Articulation::palmMute)
        {
            length = juce::jmin (length, (int) (sampleRate * 0.12));
            velocity *= 0.85f;
        }
        else if (articulation == Articulation::dead)
        {
            length = (int) (sampleRate * 0.03);
            velocity *= 0.5f;
            gap /= 2;
        }
    }

    for (int i = 0; i < e.numNotes; ++i)
    {
        const auto order = e.strumUp ? e.numNotes - 1 - i : i;
        const auto key = (int) e.notes[(size_t) i];
        const auto delay = order * gap;
        const auto id = nextId++;

        if (! juce::isPositiveAndBelow (key, 128))
            continue;

        if (delay == 0)
            startNote (channel, key, velocity, id);
        else
            schedule (delay, channel, key, velocity, id);

        schedule (delay + juce::jmax (1, length), channel, key, 0.0f, id);
    }
}

void SoundFontBand::runScheduled (int numSamples) noexcept
{
    for (int i = 0; i < numScheduled;)
    {
        auto& s = scheduled[(size_t) i];
        s.samplesLeft -= numSamples;

        if (s.samplesLeft > 0)
        {
            ++i;
            continue;
        }

        if (s.velocity > 0.0f)
            startNote (s.channel, s.key, s.velocity, s.id);
        else if (playingId[(size_t) s.channel][(size_t) s.key] == s.id)
            tsf_channel_note_off (font->get (instrumentOnChannel (s.channel)), s.channel, s.key);

        scheduled[(size_t) i] = scheduled[(size_t) --numScheduled];
    }
}

void SoundFontBand::render (const std::array<float*, numInstruments>& lefts, const std::array<float*, numInstruments>& rights,
                            int numSamples, const std::array<float, numInstruments>& gains) noexcept
{
    if (font == nullptr)
        return;

    for (int p = 0; p < numInstruments; ++p)
        tsf_channel_set_volume (font->get ((Instrument) p), channelFor ((Instrument) p), gains[(size_t) p] * trims[(size_t) p]);

    for (int offset = 0; offset < numSamples; offset += maxChunk)
    {
        const auto count = juce::jmin (maxChunk, numSamples - offset);
        runScheduled (count);

        for (int p = 0; p < numInstruments; ++p)
        {
            tsf_render_float (font->get ((Instrument) p), interleaved.data(), count, 0);
            auto* left = lefts[(size_t) p] + offset;
            auto* right = rights[(size_t) p] + offset;

            for (int i = 0; i < count; ++i)
            {
                // SoundFonts play hotter than the built-in band; this keeps the two level.
                left[i] += interleaved[(size_t) (2 * i)] * outputGain;
                right[i] += interleaved[(size_t) (2 * i + 1)] * outputGain;
            }
        }
    }
}
}

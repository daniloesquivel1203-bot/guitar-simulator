#pragma once

#include "JamArranger.h"

#include <array>
#include <memory>

struct tsf;

/** Lets the backing band play recorded instruments from a SoundFont (.sf2)
    file instead of the built-in synthesised ones. SoundFonts are banks of
    real instrument samples; free General MIDI ones such as GeneralUser GS
    cover every instrument the band uses. Playback uses TinySoundFont (MIT). */
namespace jam
{
/** A loaded SoundFont. Loaded on the message thread; after it is handed to
    the audio thread, only that thread touches it until it is retired. */
class SoundFont
{
public:
    /** Reads a .sf2 file. Returns nullptr and sets `error` if it cannot. */
    static std::unique_ptr<SoundFont> load (const juce::File&, juce::String& error);

    ~SoundFont();

    tsf* get() const noexcept                       { return font; }

    /** The player for one instrument. Each instrument has its own, sharing the
        samples, so each can be shaped with its own tone controls. */
    tsf* get (Instrument i) const noexcept          { return parts[(size_t) i]; }
    const juce::File& getFile() const noexcept      { return file; }

    /** True when the channel's current sound is from the percussion bank. */
    bool channelPlaysDrumKit (int channel) const noexcept;

    /** Where SoundFonts are looked for by default: Documents\Guitar Simulator\SoundFonts. */
    static juce::File getDefaultFolder();

private:
    SoundFont() = default;

    tsf* font = nullptr;
    std::array<tsf*, numInstruments> parts {};
    juce::File file;
};

/** Plays a band's note events through a SoundFont, one General MIDI channel
    per instrument. Audio thread only, after prepare(). */
class SoundFontBand
{
public:
    void prepare (double sampleRate);

    /** Starts using `font` (or nothing). Picks each instrument's sound to suit
        the arrangement: a distorted guitar for the rock styles, an upright
        bass for jazz, and so on. */
    void use (SoundFont* font, const Arrangement* style) noexcept;
    void chooseSounds (const Arrangement&) noexcept;

    /** A sound chosen by the player for an instrument, overriding the style's:
        a General MIDI program (for the drums, a kit number), or -1 for the
        style's own. Takes effect at the next chooseSounds(). */
    void setSoundOverride (Instrument i, int program) noexcept   { overrides[(size_t) i] = program; }

    bool isActive() const noexcept   { return font != nullptr; }

    void play (const NoteEvent&, int lengthSamples) noexcept;
    void stopAll() noexcept;

    /** Adds each instrument to its own pair of buffers. `gains` are per instrument, linear. */
    void render (const std::array<float*, numInstruments>& lefts, const std::array<float*, numInstruments>& rights,
                 int numSamples, const std::array<float, numInstruments>& gains) noexcept;

private:
    struct Scheduled
    {
        int samplesLeft = 0;
        std::int8_t channel = 0;
        std::int8_t key = 0;
        float velocity = 0.0f;   // 0 for a note-off
        int id = 0;
    };

    void schedule (int delay, int channel, int key, float velocity, int id) noexcept;
    void startNote (int channel, int key, float velocity, int id) noexcept;
    void runScheduled (int numSamples) noexcept;

    static constexpr int maxScheduled = 512;
    static constexpr int maxChunk = 64;

    double sampleRate = 48000.0;
    SoundFont* font = nullptr;
    std::array<Scheduled, maxScheduled> scheduled {};
    int numScheduled = 0;

    // The newest note on each channel and key. A note-off only ends the note it
    // belongs to, so a note played again before the last one ended keeps sounding.
    std::array<std::array<int, 128>, 16> playingId {};
    int nextId = 1;
    std::array<int, numInstruments> overrides { -1, -1, -1, -1, -1 };
    std::array<float, maxChunk * 2> interleaved {};
};
}

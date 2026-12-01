#pragma once

#include "JamArranger.h"
#include "JamTone.h"

#include <array>
#include <vector>

/** A whole jam as it can be saved and loaded by name: the style, key and song
    sections with their chords, the tempo and count-in, and the band's mix.
    Saved jams are small JSON files in Documents\Guitar Simulator\Jams. */
namespace jam
{
struct JamSetup
{
    struct Section
    {
        juce::String name;
        Progression chords;
    };

    Style style = Style::rock;
    Key key;
    std::vector<Section> sections;
    double bpm = 100.0;
    bool countIn = true;
    std::array<float, numInstruments> levelsDb {};
    std::array<bool, numInstruments> on {};
    float masterDb = -6.0f;
    float feel = 0.5f;
    BandTone tone;

    // The player's own backing loop, if any.
    juce::String backingLoopPath;
    int backingLoopBars = 0;
    float backingLoopDb = -6.0f;
    bool backingLoopOn = true;

    juce::String toJson() const;

    /** Reads a jam back. Returns false, leaving `result` alone, if the text is
        not a jam (or has no chords in it). */
    static bool fromJson (const juce::String&, JamSetup& result);

    static juce::File getFolder();

    /** The names of the saved jams, sorted. */
    static juce::StringArray listSaved();

    static juce::File fileFor (const juce::String& name);

    /** A name that is safe as a file name, or empty if nothing is left. */
    static juce::String cleanName (const juce::String&);
};
}

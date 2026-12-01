#pragma once

#include "../engine/JamTrack.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

/** The pop-ups that shape the backing band's tone: one for each instrument
    (its sound, bass, treble and room) and one for the whole band (the room's
    size and level, warmth and brightness). Changes are heard straight away. */
namespace jamtone
{
/** Saves and restores the band's tone in the app's settings. */
void save (const JamTrack&, juce::PropertiesFile&);
void load (JamTrack&, juce::PropertiesFile&);

class PartEditor : public juce::Component
{
public:
    PartEditor (JamTrack&, jam::Instrument, std::function<void()> onChange);
    void resized() override;
    void paint (juce::Graphics&) override;

private:
    void refresh();

    JamTrack& track;
    jam::Instrument instrument;
    std::function<void()> changed;
    juce::Label title, soundLabel, bassLabel, trebleLabel, roomLabel;
    juce::ComboBox soundBox;
    juce::Slider bass, treble, room;
    juce::TextButton reset { "Reset" };
};

class BandEditor : public juce::Component
{
public:
    BandEditor (JamTrack&, std::function<void()> onChange);
    void resized() override;
    void paint (juce::Graphics&) override;

private:
    void refresh();

    JamTrack& track;
    std::function<void()> changed;
    juce::Label title, sizeLabel, levelLabel, warmthLabel, brightnessLabel;
    juce::Slider size, level, warmth, brightness;
    juce::TextButton reset { "Reset" };
};
}

#include "JamToneEditors.h"

namespace jamtone
{
namespace
{
const char* const toneKey = "jam.tone";
constexpr int labelWidth = 70;
constexpr int rowHeight = 28;

void styleLabel (juce::Label& label, const juce::String& text, juce::Component& owner)
{
    label.setText (text, juce::dontSendNotification);
    label.setFont (juce::FontOptions (13.0f));
    label.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.8f));
    owner.addAndMakeVisible (label);
}

void styleTitle (juce::Label& label, const juce::String& text, juce::Component& owner)
{
    label.setText (text, juce::dontSendNotification);
    label.setFont (juce::FontOptions (14.0f, juce::Font::bold));
    owner.addAndMakeVisible (label);
}

void styleDbSlider (juce::Slider& slider, juce::Component& owner)
{
    slider.setSliderStyle (juce::Slider::LinearHorizontal);
    slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 60, 22);
    slider.setRange (-JamTrack::maxToneDb, JamTrack::maxToneDb, 0.5);
    slider.setTextValueSuffix (" dB");
    slider.setDoubleClickReturnValue (true, 0.0);
    owner.addAndMakeVisible (slider);
}

void stylePercentSlider (juce::Slider& slider, double maximum, double resetValue, juce::Component& owner)
{
    slider.setSliderStyle (juce::Slider::LinearHorizontal);
    slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 60, 22);
    slider.setRange (0.0, maximum, 0.01);
    slider.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v * 100.0)) + "%"; };
    slider.valueFromTextFunction = [] (const juce::String& t) { return t.retainCharacters ("0123456789.").getDoubleValue() / 100.0; };
    slider.setDoubleClickReturnValue (true, resetValue);
    owner.addAndMakeVisible (slider);
}

void layoutRow (juce::Rectangle<int>& area, juce::Label& label, juce::Component& control)
{
    auto row = area.removeFromTop (rowHeight);
    label.setBounds (row.removeFromLeft (labelWidth));
    control.setBounds (row);
    area.removeFromTop (4);
}

void paintBackground (juce::Graphics& g, juce::Component& c)
{
    g.fillAll (juce::Colour (0xff2a3038));
    juce::ignoreUnused (c);
}
}

//==============================================================================
void save (const JamTrack& track, juce::PropertiesFile& settings)
{
    settings.setValue (toneKey, juce::JSON::toString (track.getTone().toVar(), true));
}

void load (JamTrack& track, juce::PropertiesFile& settings)
{
    if (settings.containsKey (toneKey))
        track.setTone (jam::BandTone::fromVar (juce::JSON::parse (settings.getValue (toneKey))));
}

//==============================================================================
PartEditor::PartEditor (JamTrack& t, jam::Instrument i, std::function<void()> onChange)
    : track (t), instrument (i), changed (std::move (onChange))
{
    styleTitle (title, jam::instrumentName (instrument) + " tone", *this);
    styleLabel (soundLabel, "Sound", *this);
    styleLabel (bassLabel, "Bass", *this);
    styleLabel (trebleLabel, "Treble", *this);
    styleLabel (roomLabel, "Room", *this);

    const auto& choices = jam::getSoundChoices (instrument);

    for (int c = 0; c < (int) choices.size(); ++c)
        soundBox.addItem (choices[(size_t) c].name, c + 1);

    soundBox.setTooltip ("The instrument's sound. With the built-in sounds only the guitar's drive and the upright "
                         "bass change; a SoundFont plays every choice.");
    soundBox.onChange = [this]
    {
        const auto index = soundBox.getSelectedId() - 1;
        const auto& list = jam::getSoundChoices (instrument);

        if (juce::isPositiveAndBelow (index, (int) list.size()))
        {
            track.setSound (instrument, list[(size_t) index].program);
            changed();
        }
    };
    addAndMakeVisible (soundBox);

    styleDbSlider (bass, *this);
    bass.setTooltip ("Low end: more boom or a leaner sound. Double-click for 0 dB.");
    bass.onValueChange = [this] { track.setBassDb (instrument, (float) bass.getValue()); changed(); };

    styleDbSlider (treble, *this);
    treble.setTooltip ("Top end: brighter or darker. Double-click for 0 dB.");
    treble.onValueChange = [this] { track.setTrebleDb (instrument, (float) treble.getValue()); changed(); };

    stylePercentSlider (room, 3.0, 1.0, *this);
    room.setTooltip ("How much of it goes into the room. 100% is the usual amount. Double-click to reset.");
    room.onValueChange = [this] { track.setReverb (instrument, (float) room.getValue()); changed(); };

    reset.setTooltip ("Back to the style's sound with no EQ.");
    reset.onClick = [this]
    {
        track.setSound (instrument, -1);
        track.setBassDb (instrument, 0.0f);
        track.setTrebleDb (instrument, 0.0f);
        track.setReverb (instrument, 1.0f);
        refresh();
        changed();
    };
    addAndMakeVisible (reset);

    refresh();
    setSize (300, 4 * rowHeight + 4 * 4 + 26 + 30 + 20);
}

void PartEditor::refresh()
{
    const auto& choices = jam::getSoundChoices (instrument);
    auto selected = 1;

    for (int c = 0; c < (int) choices.size(); ++c)
        if (choices[(size_t) c].program == track.getSound (instrument))
            selected = c + 1;

    soundBox.setSelectedId (selected, juce::dontSendNotification);
    bass.setValue (track.getBassDb (instrument), juce::dontSendNotification);
    treble.setValue (track.getTrebleDb (instrument), juce::dontSendNotification);
    room.setValue (track.getReverb (instrument), juce::dontSendNotification);
}

void PartEditor::paint (juce::Graphics& g)   { paintBackground (g, *this); }

void PartEditor::resized()
{
    auto area = getLocalBounds().reduced (10);
    title.setBounds (area.removeFromTop (22));
    area.removeFromTop (4);
    layoutRow (area, soundLabel, soundBox);
    layoutRow (area, bassLabel, bass);
    layoutRow (area, trebleLabel, treble);
    layoutRow (area, roomLabel, room);
    reset.setBounds (area.removeFromTop (26).removeFromRight (80));
}

//==============================================================================
BandEditor::BandEditor (JamTrack& t, std::function<void()> onChange)
    : track (t), changed (std::move (onChange))
{
    styleTitle (title, "Band sound", *this);
    styleLabel (sizeLabel, "Room size", *this);
    styleLabel (levelLabel, "Reverb", *this);
    styleLabel (warmthLabel, "Warmth", *this);
    styleLabel (brightnessLabel, "Brightness", *this);

    stylePercentSlider (size, 1.0, JamTrack::defaultRoomSize, *this);
    size.setTooltip ("From a small, dry room to a big hall. Double-click to reset.");
    size.onValueChange = [this] { track.setRoomSize ((float) size.getValue()); changed(); };

    stylePercentSlider (level, 3.0, 1.0, *this);
    level.setTooltip ("How much room the whole band is heard in. 0% is completely dry. Double-click to reset.");
    level.onValueChange = [this] { track.setRoomLevel ((float) level.getValue()); changed(); };

    styleDbSlider (warmth, *this);
    warmth.setTooltip ("The band's low end and body. Double-click for 0 dB.");
    warmth.onValueChange = [this] { track.setWarmthDb ((float) warmth.getValue()); changed(); };

    styleDbSlider (brightness, *this);
    brightness.setTooltip ("The band's sparkle and cymbals. Double-click for 0 dB.");
    brightness.onValueChange = [this] { track.setBrightnessDb ((float) brightness.getValue()); changed(); };

    reset.setTooltip ("Back to the usual room with no EQ.");
    reset.onClick = [this]
    {
        track.setRoomSize (JamTrack::defaultRoomSize);
        track.setRoomLevel (1.0f);
        track.setWarmthDb (0.0f);
        track.setBrightnessDb (0.0f);
        refresh();
        changed();
    };
    addAndMakeVisible (reset);

    refresh();
    setSize (300, 4 * rowHeight + 4 * 4 + 26 + 30 + 20);
}

void BandEditor::refresh()
{
    size.setValue (track.getRoomSize(), juce::dontSendNotification);
    level.setValue (track.getRoomLevel(), juce::dontSendNotification);
    warmth.setValue (track.getWarmthDb(), juce::dontSendNotification);
    brightness.setValue (track.getBrightnessDb(), juce::dontSendNotification);
}

void BandEditor::paint (juce::Graphics& g)   { paintBackground (g, *this); }

void BandEditor::resized()
{
    auto area = getLocalBounds().reduced (10);
    title.setBounds (area.removeFromTop (22));
    area.removeFromTop (4);
    layoutRow (area, sizeLabel, size);
    layoutRow (area, levelLabel, level);
    layoutRow (area, warmthLabel, warmth);
    layoutRow (area, brightnessLabel, brightness);
    reset.setBounds (area.removeFromTop (26).removeFromRight (80));
}
}

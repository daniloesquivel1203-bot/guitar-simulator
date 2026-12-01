#pragma once

#include "../engine/Practice.h"

#include <juce_gui_basics/juce_gui_basics.h>

/** Shows each layer of the loop as its own waveform lane, oldest at the top,
    with a line marking where the loop is playing. Each lane has an M button
    that mutes the layer, a level bar to drag (double-click for 0 dB), and an
    x button that removes it. */
class LooperLayersView final : public juce::Component,
                               public juce::SettableTooltipClient
{
public:
    explicit LooperLayersView (Looper& looperToShow);

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    enum class Part { none, mute, level, remove };

    struct Hit
    {
        int lane = -1;
        Part part = Part::none;
        bool operator== (const Hit& other) const noexcept   { return lane == other.lane && part == other.part; }
    };

    struct LaneParts
    {
        juce::Rectangle<int> label, mute, level, wave, remove;
    };

    juce::Rectangle<int> getLaneBounds (int lane, int lanes) const;
    LaneParts getLaneParts (int lane, int lanes) const;
    bool canRemoveLayers() const;
    bool showsLayers() const;
    Hit hitAt (juce::Point<int>) const;
    void setHovered (Hit);
    void setLevelFromX (int lane, int x);
    void paintLane (juce::Graphics&, juce::Rectangle<int> wave, int lane, juce::Colour, float gain) const;

    Looper& looper;
    Hit hovered;
    Hit pressed;
    int pressedLayerId = 0;
};

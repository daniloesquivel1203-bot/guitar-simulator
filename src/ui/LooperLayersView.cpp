#include "LooperLayersView.h"

#include "Theme.h"

#include <cmath>

namespace
{
constexpr int labelWidth = 30;
constexpr int removeWidth = 20;
constexpr int muteWidth = 20;
constexpr int levelWidth = 46;
constexpr int laneGap = 2;
constexpr int maxLaneHeight = 36;

juce::Colour laneColour (int lane)
{
    static const std::array<juce::Colour, 6> colours { Theme::good,
                                                       Theme::accent,
                                                       juce::Colour (0xffb48ef0),
                                                       juce::Colour (0xfff07fa8),
                                                       juce::Colour (0xff7fd6d0),
                                                       juce::Colour (0xffd8c76a) };
    return colours[(size_t) lane % colours.size()];
}

juce::String laneName (int lane, int folded)
{
    if (lane == 0)
        return folded > 0 ? "1-" + juce::String (folded + 1) : juce::String ("1");

    return juce::String (lane + folded + 1);
}
}

LooperLayersView::LooperLayersView (Looper& looperToShow) : looper (looperToShow)
{
}

juce::Rectangle<int> LooperLayersView::getLaneBounds (int lane, int lanes) const
{
    const auto area = getLocalBounds().reduced (3);
    const auto height = juce::jmin (maxLaneHeight, (area.getHeight() - (lanes - 1) * laneGap) / juce::jmax (1, lanes));
    return area.withY (area.getY() + lane * (height + laneGap)).withHeight (height);
}

LooperLayersView::LaneParts LooperLayersView::getLaneParts (int lane, int lanes) const
{
    auto row = getLaneBounds (lane, lanes);
    LaneParts parts;
    parts.label = row.removeFromLeft (labelWidth);
    parts.mute = row.removeFromLeft (muteWidth).reduced (1);
    row.removeFromLeft (3);
    parts.level = row.removeFromLeft (levelWidth);
    row.removeFromLeft (4);
    parts.remove = row.removeFromRight (removeWidth);
    parts.wave = row;
    return parts;
}

bool LooperLayersView::showsLayers() const
{
    const auto state = looper.getState();
    return state != Looper::State::empty && state != Looper::State::recording && looper.getNumLayerLanes() > 0;
}

bool LooperLayersView::canRemoveLayers() const
{
    return showsLayers() && looper.getNumLayerLanes() > 1;
}

LooperLayersView::Hit LooperLayersView::hitAt (juce::Point<int> point) const
{
    if (! showsLayers())
        return {};

    const auto lanes = looper.getNumLayerLanes();

    for (int lane = 0; lane < lanes; ++lane)
    {
        const auto parts = getLaneParts (lane, lanes);

        if (parts.mute.contains (point))                         return { lane, Part::mute };
        if (parts.level.contains (point))                        return { lane, Part::level };
        if (canRemoveLayers() && parts.remove.contains (point))  return { lane, Part::remove };
    }

    return {};
}

void LooperLayersView::setHovered (Hit hit)
{
    if (hit == hovered)
        return;

    hovered = hit;
    setMouseCursor (hit.part == Part::level  ? juce::MouseCursor::LeftRightResizeCursor
                    : hit.part != Part::none ? juce::MouseCursor::PointingHandCursor
                                             : juce::MouseCursor::NormalCursor);

    const auto name = hit.lane >= 0 ? laneName (hit.lane, looper.getNumFoldedLayers()) : juce::String();

    switch (hit.part)
    {
        case Part::mute:    setTooltip ("Mute or unmute layer " + name + "."); break;
        case Part::level:   setTooltip ("Drag to set layer " + name + "'s level. Double-click for 0 dB."); break;
        case Part::remove:  setTooltip ("Remove layer " + name + "."); break;
        case Part::none:    setTooltip ({}); break;
    }

    repaint();
}

void LooperLayersView::setLevelFromX (int lane, int x)
{
    const auto parts = getLaneParts (lane, looper.getNumLayerLanes());
    const auto fraction = juce::jlimit (0.0f, 1.0f, (float) (x - parts.level.getX()) / (float) juce::jmax (1, parts.level.getWidth()));
    const auto db = juce::jmap (fraction, Looper::minLayerDb, Looper::maxLayerDb);
    looper.setLayerGainDb (pressedLayerId, std::round (db * 2.0f) / 2.0f);
    repaint();
}

void LooperLayersView::mouseMove (const juce::MouseEvent& event)
{
    setHovered (hitAt (event.getPosition()));
}

void LooperLayersView::mouseExit (const juce::MouseEvent&)
{
    setHovered ({});
}

void LooperLayersView::mouseDown (const juce::MouseEvent& event)
{
    pressed = hitAt (event.getPosition());
    pressedLayerId = pressed.lane >= 0 ? looper.getLayerId (pressed.lane) : 0;

    if (pressed.part == Part::level && pressedLayerId != 0)
        setLevelFromX (pressed.lane, event.x);
}

void LooperLayersView::mouseDrag (const juce::MouseEvent& event)
{
    // The id, not the lane number, so the right layer changes even if the lanes move.
    if (pressed.part == Part::level && pressedLayerId != 0 && looper.getLayerId (pressed.lane) == pressedLayerId)
        setLevelFromX (pressed.lane, event.x);
}

void LooperLayersView::mouseUp (const juce::MouseEvent& event)
{
    const auto hit = hitAt (event.getPosition());
    const bool same = hit == pressed && pressedLayerId != 0 && looper.getLayerId (hit.lane) == pressedLayerId;

    if (same && hit.part == Part::remove)
        looper.removeLayer (pressedLayerId);
    else if (same && hit.part == Part::mute)
        looper.setLayerMuted (pressedLayerId, ! looper.isLayerMuted (pressedLayerId));

    pressed = {};
    pressedLayerId = 0;
    setHovered (hitAt (event.getPosition()));
    repaint();
}

void LooperLayersView::mouseDoubleClick (const juce::MouseEvent& event)
{
    const auto hit = hitAt (event.getPosition());

    if (hit.part == Part::level)
    {
        looper.setLayerGainDb (looper.getLayerId (hit.lane), 0.0f);
        repaint();
    }
}

void LooperLayersView::paint (juce::Graphics& g)
{
    const auto state = looper.getState();
    const auto lanes = looper.getNumLayerLanes();
    const auto bounds = getLocalBounds();

    g.setColour (Theme::sunken);
    g.fillRoundedRectangle (bounds.toFloat(), 4.0f);

    if (state == Looper::State::empty || lanes == 0)
    {
        g.setColour (juce::Colours::white.withAlpha (0.35f));
        g.setFont (juce::FontOptions (12.0f));
        g.drawText ("Layers appear here. Each gets mute (M), a level and remove (x).", bounds.reduced (8, 0),
                    juce::Justification::centred, true);
        return;
    }

    const auto laneHeight = getLaneBounds (0, lanes).getHeight();
    const auto folded = looper.getNumFoldedLayers();
    const auto removable = canRemoveLayers();
    const auto controls = showsLayers();
    juce::Rectangle<int> waves;
    const juce::FontOptions labelFont (juce::jlimit (9.0f, 11.0f, (float) laneHeight - 2.0f), juce::Font::bold);

    for (int lane = 0; lane < lanes; ++lane)
    {
        const auto parts = getLaneParts (lane, lanes);
        const auto layerId = looper.getLayerId (lane);
        const auto muted = looper.isLayerMuted (layerId);
        const auto db = looper.getLayerGainDb (layerId);

        const auto live = (state == Looper::State::recording && lane == 0)
                          || (state == Looper::State::overdubbing && lane == lanes - 1);
        auto colour = state == Looper::State::recording   ? Theme::danger
                      : live                              ? Theme::warning
                                                          : laneColour (lane + (lane > 0 ? folded : 0));

        if (state == Looper::State::stopped || muted)
            colour = colour.withMultipliedSaturation (0.45f).withMultipliedBrightness (0.75f);

        g.setFont (labelFont);
        g.setColour (live ? colour : juce::Colours::white.withAlpha (0.6f));
        g.drawText (laneName (lane, folded), parts.label, juce::Justification::centred, false);

        if (controls)
        {
            // Mute
            const auto muteHovered = hovered == Hit { lane, Part::mute };
            g.setColour (muted ? Theme::warning : Theme::raised.brighter (muteHovered ? 0.25f : 0.0f));
            g.fillRoundedRectangle (parts.mute.toFloat(), 3.0f);
            g.setColour (muted ? Theme::sunken : juce::Colours::white.withAlpha (0.75f));
            g.drawText ("M", parts.mute, juce::Justification::centred, false);

            // Level
            const auto level = parts.level.toFloat().withSizeKeepingCentre ((float) parts.level.getWidth(),
                                                                            juce::jmin (12.0f, (float) parts.level.getHeight() - 2.0f));
            const auto fraction = juce::jmap (db, Looper::minLayerDb, Looper::maxLayerDb, 0.0f, 1.0f);
            g.setColour (Theme::panel);
            g.fillRoundedRectangle (level, 2.0f);
            g.setColour (colour.withAlpha (hovered == Hit { lane, Part::level } ? 0.95f : 0.7f));
            g.fillRoundedRectangle (level.withWidth (level.getWidth() * fraction), 2.0f);

            // A tick at 0 dB.
            const auto zero = level.getX() + level.getWidth() * juce::jmap (0.0f, Looper::minLayerDb, Looper::maxLayerDb, 0.0f, 1.0f);
            g.setColour (juce::Colours::white.withAlpha (0.5f));
            g.drawVerticalLine (juce::roundToInt (zero), level.getY() - 1.0f, level.getBottom() + 1.0f);

            if (laneHeight >= 22)
            {
                g.setFont (juce::FontOptions (9.0f));
                g.setColour (juce::Colours::white.withAlpha (0.6f));
                g.drawText (juce::String (db, 1) + " dB", parts.level.withTrimmedTop (parts.level.getHeight() / 2 + 6),
                            juce::Justification::centred, false);
            }
        }

        if (removable)
        {
            const auto button = parts.remove;
            const auto removeHovered = hovered == Hit { lane, Part::remove };

            if (removeHovered)
            {
                g.setColour (Theme::danger);
                g.fillRect (button);
            }

            const auto size = juce::jmin (7.0f, (float) button.getHeight() - 4.0f);
            const auto cross = button.toFloat().withSizeKeepingCentre (size, size);

            g.setColour (juce::Colours::white.withAlpha (removeHovered ? 1.0f : 0.55f));
            g.drawLine ({ cross.getTopLeft(), cross.getBottomRight() }, 1.4f);
            g.drawLine ({ cross.getTopRight(), cross.getBottomLeft() }, 1.4f);
        }

        const auto gain = muted ? 0.0f : juce::Decibels::decibelsToGain (db);
        g.setColour (Theme::panel.withAlpha (live ? 0.95f : 0.6f));
        g.fillRect (parts.wave);
        paintLane (g, parts.wave, lane, colour, gain);
        waves = waves.isEmpty() ? parts.wave : waves.getUnion (parts.wave);
    }

    if (state != Looper::State::recording && looper.getLength() > 0)
    {
        const auto fraction = (float) looper.getPosition() / (float) looper.getLength();
        const auto x = waves.getX() + juce::roundToInt (fraction * (float) (waves.getWidth() - 1));

        g.setColour (juce::Colours::white.withAlpha (state == Looper::State::stopped ? 0.3f : 0.9f));
        g.drawVerticalLine (x, (float) waves.getY(), (float) waves.getBottom());
    }
}

void LooperLayersView::paintLane (juce::Graphics& g, juce::Rectangle<int> wave, int lane, juce::Colour colour, float gain) const
{
    const auto bins = looper.getNumLayerBinsFilled();
    const auto width = wave.getWidth();

    if (bins <= 0 || width <= 0)
        return;

    const auto centre = (float) wave.getCentreY();
    const auto halfHeight = (float) wave.getHeight() * 0.5f;

    g.setColour (colour);

    for (int x = 0; x < width; ++x)
    {
        const auto first = x * bins / width;
        const auto last = juce::jmin (bins, juce::jmax (first + 1, (x + 1) * bins / width));
        auto peak = 0.0f;

        for (int bin = first; bin < last; ++bin)
            peak = juce::jmax (peak, looper.getLayerPeak (lane, bin));

        // Drawn at the layer's own level; a muted layer shows small and faint.
        peak *= gain > 0.0f ? gain : 0.15f;

        if (peak <= 0.0005f)
            continue;

        // A gentle curve, so quiet playing is still easy to see.
        const auto extent = juce::jmax (0.5f, std::pow (juce::jmin (peak, 1.0f), 0.6f) * halfHeight);
        g.drawVerticalLine (wave.getX() + x, centre - extent, centre + extent);
    }
}

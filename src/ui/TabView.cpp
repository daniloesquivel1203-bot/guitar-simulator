#include "TabView.h"

#include "Theme.h"

#include <algorithm>
#include <cmath>

namespace
{
constexpr float labelWidth = 34.0f;
constexpr float rightMargin = 14.0f;
constexpr float stringGap = 17.0f;
constexpr float topMargin = 62.0f;    // room for section names, palm mutes and bar numbers
constexpr float stemGap = 10.0f;
constexpr float stemLength = 18.0f;
constexpr float lineGap = 22.0f;
constexpr float barPad = 14.0f;       // space between a bar line and the first or last note
constexpr float minBarWidth = 90.0f;
constexpr juce::uint32 followPauseMs = 3000;

constexpr double eps = 1.0e-6;

bool isBeamable (const tab::Beat& b)   { return ! b.notes.empty() && b.length <= 0.5 + eps; }

/** Eighths and shorter are beamed together within each quarter-note beat. */
bool beamedTogether (const tab::Beat& a, const tab::Beat& b)
{
    return isBeamable (a) && isBeamable (b)
           && (int) std::floor (a.position + eps) == (int) std::floor (b.position + eps);
}
}

//==============================================================================
class TabView::Page final : public juce::Component
{
public:
    explicit Page (TabView& o) : owner (o)
    {
        setOpaque (true);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void paint (juce::Graphics& g) override   { owner.paintPage (g, g.getClipBounds()); }

    void mouseUp (const juce::MouseEvent& e) override
    {
        // A drag is a scroll, not a choice.
        if (e.mouseWasDraggedSinceMouseDown() || owner.song == nullptr || owner.lines.empty())
            return;

        const double beat = owner.beatAtPagePoint (e.position);

        if (beat < 0.0)
            return;

        owner.setStart (beat);

        if (owner.onStartChosen != nullptr)
            owner.onStartChosen (beat);
    }

private:
    TabView& owner;
};

class TabView::Scroller final : public juce::Viewport
{
public:
    explicit Scroller (TabView& o) : owner (o)
    {
        setScrollBarsShown (true, false);
        setScrollOnDragMode (juce::Viewport::ScrollOnDragMode::nonHover);
    }

    void visibleAreaChanged (const juce::Rectangle<int>&) override
    {
        if (! owner.scrollingOurselves)
            owner.lastManualScroll = juce::Time::getMillisecondCounter();
    }

private:
    TabView& owner;
};

//==============================================================================
TabView::TabView()
{
    page = std::make_unique<Page> (*this);
    viewport = std::make_unique<Scroller> (*this);
    viewport->setViewedComponent (page.get(), false);
    addAndMakeVisible (*viewport);
}

TabView::~TabView()
{
    viewport->setViewedComponent (nullptr, false);
}

void TabView::setSong (const tab::Song* newSong, const std::vector<tab::PlayedBar>* newOrder, int trackIndex)
{
    song = newSong;
    order = newOrder;
    track = trackIndex;
    position = 0.0;
    startBeat = 0.0;
    layout();

    scrollingOurselves = true;
    viewport->setViewPosition (0, 0);
    scrollingOurselves = false;
}

void TabView::setTrack (int trackIndex)
{
    track = trackIndex;
    layout();
}

void TabView::setPosition (double beats)
{
    if (std::abs (beats - position) < 1.0e-6)
        return;

    position = beats;

    if (playing)
        follow();

    page->repaint();
}

void TabView::setPlaying (bool shouldPlay)
{
    if (playing == shouldPlay)
        return;

    playing = shouldPlay;
    lastManualScroll = 0;

    if (playing)
        follow();

    page->repaint();
}

void TabView::setStart (double beats)
{
    startBeat = juce::jmax (0.0, beats);
    page->repaint();
}

void TabView::resized()
{
    viewport->setBounds (getLocalBounds());
    layout();
}

float TabView::lineHeight() const
{
    int numStrings = 1;

    if (song != nullptr && track >= 0 && track < (int) song->tracks.size() && song->tracks[(size_t) track].hasTab())
        numStrings = (int) song->tracks[(size_t) track].tuning.size();

    return topMargin + stringGap * (float) (numStrings - 1) + stemGap + stemLength + lineGap;
}

float TabView::staffTop (const Line& line) const
{
    return line.y + topMargin;
}

void TabView::layout()
{
    lines.clear();

    const int width = juce::jmax (200, viewport->getMaximumVisibleWidth());

    if (song == nullptr || order == nullptr || order->empty() || track < 0 || track >= (int) song->tracks.size())
    {
        page->setSize (width, juce::jmax (1, viewport->getHeight()));
        page->repaint();
        return;
    }

    // Size the bars so the busiest common passages stay readable: the
    // shortest tenth of the notes get about 20 pixels each.
    {
        std::vector<double> lengths;

        for (const auto& bar : song->tracks[(size_t) track].bars)
            for (const auto& beat : bar.beats)
                if (! beat.notes.empty())
                    lengths.push_back (beat.length);

        pixelsPerBeat = 50.0f;

        if (! lengths.empty())
        {
            const auto tenth = lengths.begin() + (std::ptrdiff_t) (lengths.size() / 10);
            std::nth_element (lengths.begin(), tenth, lengths.end());
            pixelsPerBeat = juce::jlimit (36.0f, 130.0f, (float) (20.0 / juce::jmax (0.0625, *tenth)));
        }
    }

    const float available = (float) width - labelWidth - rightMargin;
    const float height = lineHeight();

    Line current;
    float used = 0.0f;

    auto finishLine = [&] (bool stretch)
    {
        if (current.bars.empty())
            return;

        // Every line but the last fills the width, like a printed page.
        const float scale = stretch && used > 0.0f ? available / used : 1.0f;
        float x = labelWidth;

        for (auto& slot : current.bars)
        {
            slot.width *= scale;
            slot.x = x;
            x += slot.width;
        }

        current.y = (float) lines.size() * height;
        lines.push_back (std::move (current));
        current = {};
        used = 0.0f;
    };

    for (int i = 0; i < (int) order->size(); ++i)
    {
        const auto& mb = song->masterBars[(size_t) (*order)[(size_t) i].masterBar];
        const float natural = juce::jmin (available,
                                          juce::jmax (minBarWidth, (float) mb.length * pixelsPerBeat + barPad * 2.0f));

        if (! current.bars.empty() && used + natural > available)
            finishLine (true);

        current.bars.push_back ({ i, 0.0f, natural });
        used += natural;
    }

    finishLine (false);

    page->setSize (width, juce::jmax (viewport->getHeight(), (int) std::ceil ((float) lines.size() * height + 10.0f)));
    page->repaint();
}

float TabView::noteX (const BarSlot& slot, double positionInBar) const
{
    const auto& mb = song->masterBars[(size_t) (*order)[(size_t) slot.played].masterBar];
    const float inner = juce::jmax (1.0f, slot.width - barPad * 2.0f);
    return slot.x + barPad + (float) (positionInBar / juce::jmax (0.01, mb.length)) * inner;
}

const TabView::Line* TabView::lineForBeat (double beat, const BarSlot** slotOut) const
{
    if (lines.empty() || order == nullptr || order->empty())
        return nullptr;

    auto it = std::upper_bound (order->begin(), order->end(), beat,
                                [] (double b, const tab::PlayedBar& p) { return b < p.startBeat; });
    const int played = it == order->begin() ? 0 : (int) (it - order->begin()) - 1;

    for (const auto& line : lines)
        for (const auto& slot : line.bars)
            if (slot.played == played)
            {
                *slotOut = &slot;
                return &line;
            }

    return nullptr;
}

juce::Point<float> TabView::pagePointForBeat (double beat) const
{
    const BarSlot* slot = nullptr;
    const auto* line = lineForBeat (juce::jmax (0.0, beat), &slot);

    if (line == nullptr)
        return {};

    const auto& played = (*order)[(size_t) slot->played];
    return { noteX (*slot, juce::jmax (0.0, beat) - played.startBeat), staffTop (*line) };
}

double TabView::beatAtPagePoint (juce::Point<float> p) const
{
    if (lines.empty())
        return -1.0;

    const float height = lineHeight();
    const int lineIndex = juce::jlimit (0, (int) lines.size() - 1, (int) std::floor (p.y / height));
    const auto& line = lines[(size_t) lineIndex];

    if (line.bars.empty())
        return -1.0;

    // The bar under the point, or the nearest one at either end of the line.
    const BarSlot* slot = &line.bars.front();

    for (const auto& s : line.bars)
        if (p.x >= s.x)
            slot = &s;

    const auto& played = (*order)[(size_t) slot->played];
    const auto& mb = song->masterBars[(size_t) played.masterBar];

    if (p.x <= slot->x + barPad * 0.5f)
        return played.startBeat;

    // Snap to the nearest beat that starts in this bar (notes or rests), or the bar's start.
    double best = 0.0;
    float bestDistance = std::abs (p.x - noteX (*slot, 0.0));

    if ((size_t) played.masterBar < song->tracks[(size_t) track].bars.size())
    {
        for (const auto& beat : song->tracks[(size_t) track].bars[(size_t) played.masterBar].beats)
        {
            const float d = std::abs (p.x - noteX (*slot, beat.position));

            if (d < bestDistance && beat.position < mb.length - eps)
            {
                bestDistance = d;
                best = beat.position;
            }
        }
    }

    return played.startBeat + best;
}

void TabView::follow()
{
    if (! playing || lines.empty()
        || juce::Time::getMillisecondCounter() - lastManualScroll < followPauseMs)
        return;

    const BarSlot* slot = nullptr;
    const auto* line = lineForBeat (juce::jmax (0.0, position), &slot);

    if (line == nullptr)
        return;

    const auto view = viewport->getViewArea();
    const int top = (int) line->y;
    const int bottom = (int) (line->y + lineHeight());

    // Keep the current line in view, with the line before it above when there is room.
    if (top < view.getY() || bottom > view.getBottom())
    {
        const int target = juce::jmax (0, top - (view.getHeight() > (int) (lineHeight() * 2.5f) ? (int) lineHeight() : 0));
        scrollingOurselves = true;
        viewport->setViewPosition (0, target);
        scrollingOurselves = false;
    }
}

void TabView::paintPage (juce::Graphics& g, juce::Rectangle<int> clip)
{
    g.fillAll (Theme::sunken);

    if (song == nullptr || order == nullptr || order->empty() || track < 0 || track >= (int) song->tracks.size())
    {
        g.setColour (juce::Colours::white.withAlpha (0.5f));
        g.setFont (juce::FontOptions (15.0f));
        g.drawFittedText ("Open a Guitar Pro or MusicXML file to see its tab here.",
                          viewport->getViewArea().reduced (20), juce::Justification::centred, 2);
        return;
    }

    const auto& t = song->tracks[(size_t) track];
    const int numStrings = t.hasTab() ? (int) t.tuning.size() : 1;
    const float height = lineHeight();

    for (const auto& line : lines)
    {
        if (line.y > (float) clip.getBottom() || line.y + height < (float) clip.getY() || line.bars.empty())
            continue;

        const float top = staffTop (line);
        const float bottom = top + stringGap * (float) (numStrings - 1);
        const float right = line.bars.back().x + line.bars.back().width;

        // Strings, string names and the closing bar line.
        g.setColour (juce::Colours::white.withAlpha (0.28f));

        for (int s = 0; s < numStrings; ++s)
            g.drawHorizontalLine (juce::roundToInt (top + stringGap * (float) s), labelWidth, right);

        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.drawVerticalLine (juce::roundToInt (right), top, bottom + 1.0f);

        if (t.hasTab())
        {
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            g.setColour (juce::Colours::white.withAlpha (0.6f));

            for (int s = 0; s < numStrings; ++s)
                g.drawText (tab::noteName (t.tuning[(size_t) s] + t.capo),
                            juce::Rectangle<float> (2.0f, top + stringGap * (float) (numStrings - 1 - s) - 8.0f, labelWidth - 8.0f, 16.0f),
                            juce::Justification::centredRight);
        }

        if (t.capo > 0 && &line == &lines.front())
        {
            g.setFont (juce::FontOptions (11.0f));
            g.setColour (Theme::warning);
            g.drawText ("Capo " + juce::String (t.capo), juce::Rectangle<float> (4.0f, line.y + 4.0f, 120.0f, 14.0f),
                        juce::Justification::centredLeft);
        }

        for (size_t i = 0; i < line.bars.size(); ++i)
            paintBar (g, line, line.bars[i], i + 1 < line.bars.size() ? &line.bars[i + 1] : nullptr);
    }

    // Start marker
    {
        const auto p = pagePointForBeat (startBeat);
        const float bottom = p.y + stringGap * (float) (numStrings - 1);
        g.setColour (Theme::good.withAlpha (0.9f));
        g.fillRect (juce::Rectangle<float> (p.x - 1.0f, p.y - 12.0f, 2.0f, bottom - p.y + 24.0f));

        juce::Path flag;
        flag.addTriangle (p.x - 6.0f, p.y - 20.0f, p.x + 6.0f, p.y - 20.0f, p.x, p.y - 11.0f);
        g.fillPath (flag);
    }

    // Playing cursor
    if (playing)
    {
        const auto p = pagePointForBeat (juce::jmax (0.0, position));
        const float bottom = p.y + stringGap * (float) (numStrings - 1);
        g.setColour (Theme::accent);
        g.fillRect (juce::Rectangle<float> (p.x - 1.0f, p.y - 14.0f, 2.0f, bottom - p.y + 28.0f + stemLength));
    }
}

void TabView::paintBar (juce::Graphics& g, const Line& line, const BarSlot& slot, const BarSlot*)
{
    const auto& t = song->tracks[(size_t) track];
    const int numStrings = t.hasTab() ? (int) t.tuning.size() : 1;
    const auto& played = (*order)[(size_t) slot.played];
    const auto& mb = song->masterBars[(size_t) played.masterBar];

    const float top = staffTop (line);
    const float bottom = top + stringGap * (float) (numStrings - 1);
    auto yForString = [&] (int string) { return top + stringGap * (float) (numStrings - 1 - string); };

    const juce::FontOptions fretFont (14.0f, juce::Font::bold);
    const juce::FontOptions smallFont (11.0f);

    // Bar line, number and section name
    g.setColour (juce::Colours::white.withAlpha (0.55f));
    g.drawVerticalLine (juce::roundToInt (slot.x), top, bottom + 1.0f);

    g.setFont (smallFont);
    g.setColour (juce::Colours::white.withAlpha (0.45f));
    g.drawText (juce::String (played.masterBar + 1), juce::Rectangle<float> (slot.x + 3.0f, top - 18.0f, 40.0f, 14.0f),
                juce::Justification::centredLeft);

    const bool firstOfSection = mb.section.isNotEmpty()
                                && (slot.played == 0 || (*order)[(size_t) slot.played - 1].masterBar != played.masterBar);

    if (firstOfSection)
    {
        g.setColour (Theme::warning);
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        g.drawText (mb.section, juce::Rectangle<float> (slot.x + 3.0f, top - 58.0f, 220.0f, 18.0f),
                    juce::Justification::centredLeft);
    }

    if (mb.repeatStart)
    {
        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.fillRect (slot.x + 2.0f, top, 2.0f, bottom - top);
    }

    if (mb.repeatCount > 0)
    {
        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.fillRect (slot.x + slot.width - 4.0f, top, 2.0f, bottom - top);
    }

    if ((size_t) played.masterBar >= t.bars.size())
        return;

    const auto& beats = t.bars[(size_t) played.masterBar].beats;

    for (size_t bi = 0; bi < beats.size(); ++bi)
    {
        const auto& beat = beats[bi];

        if (beat.notes.empty())
            continue;

        const double beatStart = played.startBeat + beat.position;
        const float x = noteX (slot, beat.position);

        const bool now = playing && position >= beatStart && position < beatStart + beat.length;
        const bool past = playing && position >= beatStart + beat.length;
        const auto ink = now ? Theme::accent.brighter (0.4f)
                             : juce::Colours::white.withAlpha (past ? 0.45f : 0.95f);

        if (now)
        {
            g.setColour (Theme::accent.withAlpha (0.18f));
            g.fillRect (juce::Rectangle<float> (x - 12.0f, top - 10.0f, 24.0f, bottom - top + 20.0f));
        }

        bool palmMuted = false;

        for (const auto& note : beat.notes)
        {
            palmMuted = palmMuted || note.palmMuted;

            if (! t.hasTab() || note.string < 0)
                continue;

            juce::String text = note.dead ? juce::String ("x") : juce::String (note.fret);

            if (note.tiedFromPrevious)
                text = "(" + text + ")";

            g.setFont (fretFont);
            const float w = juce::GlyphArrangement::getStringWidth (juce::Font (fretFont), text) + 4.0f;
            const auto box = juce::Rectangle<float> (w, 15.0f).withCentre ({ x, yForString (note.string) });

            g.setColour (Theme::sunken);
            g.fillRect (box);
            g.setColour (ink);
            g.drawText (text, box, juce::Justification::centred, false);
        }

        if (palmMuted)
        {
            g.setFont (smallFont);
            g.setColour (juce::Colours::white.withAlpha (0.55f));
            g.drawText ("PM", juce::Rectangle<float> (x - 12.0f, top - 34.0f, 24.0f, 12.0f), juce::Justification::centred);
        }

        // Rhythm stem
        if (beat.length < 4.0 - eps)
        {
            const float stemTop = bottom + stemGap;
            const float stemEnd = stemTop + stemLength;
            g.setColour (ink.withMultipliedAlpha (0.8f));
            g.drawLine (x, stemTop, x, stemEnd, beat.length >= 2.0 - eps ? 1.0f : 1.6f);

            const bool toNext = bi + 1 < beats.size() && beamedTogether (beat, beats[bi + 1]);
            const bool fromPrevious = bi > 0 && beamedTogether (beats[bi - 1], beat);
            const int numBeams = beat.length <= 0.25 + eps ? 2 : beat.length <= 0.5 + eps ? 1 : 0;

            if (toNext)
            {
                const auto& next = beats[bi + 1];
                const float nextX = noteX (slot, next.position);
                const int shared = juce::jmin (numBeams, next.length <= 0.25 + eps ? 2 : 1);

                for (int b = 0; b < shared; ++b)
                    g.fillRect (juce::Rectangle<float> (x, stemEnd - 3.0f - (float) b * 5.0f, nextX - x, 3.0f));

                // A sixteenth next to an eighth gets a short second beam.
                if (numBeams > shared && ! fromPrevious)
                    g.fillRect (juce::Rectangle<float> (x, stemEnd - 8.0f, 7.0f, 3.0f));
            }
            else if (fromPrevious)
            {
                if (numBeams == 2 && beats[bi - 1].length > 0.25 + eps)
                    g.fillRect (juce::Rectangle<float> (x - 7.0f, stemEnd - 8.0f, 7.0f, 3.0f));
            }
            else
            {
                for (int f = 0; f < numBeams; ++f)
                {
                    const float fy = stemEnd - (float) f * 5.0f;
                    g.drawLine (x, fy, x + 7.0f, fy - 6.0f, 1.6f);
                }
            }
        }
    }
}

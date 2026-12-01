#pragma once

#include "../engine/TabSong.h"

#include <juce_gui_basics/juce_gui_basics.h>

/** One track of a song drawn as tab, laid out like a printed page.

    Bars run left to right and wrap onto new lines, in the order they are
    played (a repeated section appears once for each time through). The page
    scrolls freely with the mouse wheel or the scroll bar. While the song
    plays, a cursor moves through the notes and the page keeps the current
    line in view, unless the page was scrolled by hand in the last few seconds.

    Clicking a note or a bar picks where playback starts; a green marker shows
    the spot. Below the strings, a short stem shows each note's length, and
    eighths and sixteenths are beamed within each beat.
*/
class TabView final : public juce::Component
{
public:
    TabView();
    ~TabView() override;

    /** The song stays owned by the caller and must outlive this view or be
        replaced with nullptr first. */
    void setSong (const tab::Song*, const std::vector<tab::PlayedBar>*, int trackIndex);
    void setTrack (int trackIndex);

    /** Where the music is, in beats from the start of the song. Negative
        during a count-in. */
    void setPosition (double beats);
    double getPosition() const noexcept   { return position; }

    /** Turns the moving cursor on or off. When on, the page follows it. */
    void setPlaying (bool);

    /** Where playback starts, shown with a marker. */
    void setStart (double beats);
    double getStart() const noexcept   { return startBeat; }

    /** Called when the player clicks a spot to start from. */
    std::function<void (double beats)> onStartChosen;

    void resized() override;

    /** For tests: the beat a click at this point on the page would choose. */
    double beatAtPagePoint (juce::Point<float>) const;

    /** For tests: where a beat is drawn on the page. */
    juce::Point<float> pagePointForBeat (double beat) const;

    int getNumLines() const noexcept   { return (int) lines.size(); }

private:
    struct BarSlot
    {
        int played = 0;        // index into the play order
        float x = 0.0f;        // left edge
        float width = 0.0f;
    };

    struct Line
    {
        float y = 0.0f;        // top of the line
        std::vector<BarSlot> bars;
    };

    class Page;
    class Scroller;

    void layout();
    void paintPage (juce::Graphics&, juce::Rectangle<int> clip);
    void paintBar (juce::Graphics&, const Line&, const BarSlot&, const BarSlot* nextSlot);
    void follow();
    float lineHeight() const;
    float staffTop (const Line&) const;
    float noteX (const BarSlot&, double positionInBar) const;
    const Line* lineForBeat (double beat, const BarSlot** slot) const;

    const tab::Song* song = nullptr;
    const std::vector<tab::PlayedBar>* order = nullptr;
    int track = 0;
    double position = 0.0;
    double startBeat = 0.0;
    bool playing = false;
    juce::uint32 lastManualScroll = 0;
    bool scrollingOurselves = false;

    std::vector<Line> lines;
    float pixelsPerBeat = 50.0f;

    std::unique_ptr<Page> page;
    std::unique_ptr<Scroller> viewport;

    friend class Page;
    friend class Scroller;
};

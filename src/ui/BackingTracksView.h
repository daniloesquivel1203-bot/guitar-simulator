#pragma once

#include "../engine/AudioEngine.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <map>

/** The Jam panel's Backing tracks view: a library of the player's own tracks
    (MP3, WAV, FLAC...) kept in Documents\Guitar Simulator\Backing Tracks, and
    a player for the picked one with a waveform to seek and set an A-B loop,
    and speed and pitch.

    Its controls are added straight to the Jam panel (`parent`), so the panel
    can place them around its own loop strip and take recorder: the library
    in the left column, the player in the middle and its mix (level, speed,
    pitch) in the right column. */
class BackingTracksView final : private juce::Timer
{
public:
    BackingTracksView (juce::Component& parent, AudioEngine&);
    ~BackingTracksView() override;

    void setVisible (bool);
    void layout (juce::Rectangle<int> libraryArea, juce::Rectangle<int> playerArea, juce::Rectangle<int> mixArea);

    /** Asked to use a library file as the band's backing loop ("My loop"). */
    std::function<void (const juce::File&)> onUseAsLoop;

    /** Called before the track starts, so the band can be stopped. */
    std::function<void()> onPlay;

    /** Loads `file` and shows it, ready to play. */
    void load (const juce::File&, bool playWhenLoaded = false);

    /** Restores the track level from the settings file. Call once at start-up. */
    static void applySettings (AudioEngine&);

private:
    class Library;
    class Waveform;

    void timerCallback() override;
    void refreshTransport();
    void refreshLoopButtons();
    void finishLoad (std::shared_ptr<const backing::TrackAudio>, const juce::String& error, const juce::File&, bool play);
    void rememberTrackSettings();
    void restoreTrackSettings();
    void importFiles (const juce::Array<juce::File>&, bool playFirst);
    void chooseFilesToImport();
    void togglePlay();
    void nudge (double seconds);
    void applyPitch();

    juce::Component& parent;
    AudioEngine& engine;
    BackingTrackPlayer& player;
    juce::File libraryFolder;

    std::unique_ptr<Library> library;
    std::unique_ptr<Waveform> waveform;

    // Player
    juce::Label trackName, timeLabel, hint;
    juce::TextButton playButton { "Play" }, startButton { "|<" }, backButton { "-5 s" }, forwardButton { "+5 s" };
    juce::TextButton loopButton { "Loop A-B" }, setAButton { "Set A" }, setBButton { "Set B" }, clearLoopButton { "Clear loop" };

    // Mix column
    juce::Label levelLabel { {}, "Track" }, speedLabel { {}, "Speed" }, pitchLabel { {}, "Pitch" }, fineLabel { {}, "Fine" };
    juce::Slider level, speed, pitch, fine;
    juce::Label mixNote;

    std::unique_ptr<juce::FileChooser> chooser;
    juce::ThreadPool loader { juce::ThreadPoolOptions{}.withThreadName ("Track loader").withNumberOfThreads (1) };
    std::shared_ptr<std::atomic<bool>> cancelLoad = std::make_shared<std::atomic<bool>> (false);
    juce::File loading;
    bool visible = true;
    bool wasPlaying = false;

    std::vector<juce::Component*> allControls;

    JUCE_DECLARE_WEAK_REFERENCEABLE (BackingTracksView)
};

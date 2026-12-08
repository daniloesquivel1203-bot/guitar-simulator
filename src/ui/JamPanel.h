#pragma once

#include "../engine/AudioEngine.h"
#include "../engine/JamSetup.h"
#include "BackingTracksView.h"
#include "LooperLayersView.h"
#include "TonePanels.h"

/** Jam tracks and the practice tools: pick a style, a key and a chord
    progression, and a backing band plays it on a loop while you play over it.
    The metronome, the looper and the take recorder live here too. All of them
    keep running when the panel is closed. */
class JamPanel final : public TonePanel,
                       private juce::Timer
{
public:
    explicit JamPanel (AudioEngine& engineToUse);
    ~JamPanel() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void refreshPower() override {}

    /** Restores the band's mix, the metronome and the looper level from the
        settings file. Call once at start-up. */
    static void applySettings (AudioEngine&);

    /** Sets the metronome's tempo, which the band and synced delays follow, and remembers it. */
    static void setTempo (AudioEngine&, double bpm);

    /** Where takes are saved: Documents\Guitar Simulator\Recordings. */
    static juce::File getRecordingsFolder();

    /** True while the band, the metronome, the looper or the recorder is
        running, so the header can show it when the panel is closed. */
    static bool isAnythingRunning (AudioEngine&);

    /** True while a jam (not a song) is playing. */
    static bool isBusy (AudioEngine& engine)
    {
        auto& track = engine.getPractice().getJamTrack();
        return track.isPlaying() && track.isLooping();
    }

private:
    /** The progression drawn as a chord chart, four bars to a row. Click a
        chord to change it. */
    class ChordChart final : public juce::Component,
                             public juce::SettableTooltipClient
    {
    public:
        explicit ChordChart (JamPanel& ownerToUse) : owner (ownerToUse) {}

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;

        /** Pieces of a chord's box: a chord that crosses the end of a row is drawn in two. */
        struct Piece
        {
            int slot;   // -1 for the add box
            juce::Rectangle<float> area;
            bool first;
        };

        std::vector<Piece> layoutPieces() const;

        int playingSlot = -1;
        double playingBeat = -1.0;

    private:
        int slotAt (juce::Point<float>) const;

        JamPanel& owner;
        int hoverSlot = -2;
    };

    void timerCallback() override;

    void loadSettings();
    void saveProgression();
    void rebuild();
    void refreshTransport();
    void refreshInfo();
    void refreshProgressionBox();
    void refreshLooper();
    void refreshRecorder();
    void toggleRecording();
    void layoutLoopStrip();
    void refreshSoundBox();
    void chooseSound();

    /** Loads a SoundFont for the band, or the built-in sounds for an empty file,
        and remembers the choice. Returns an error message, or an empty string. */
    static juce::String useSoundFont (AudioEngine&, const juce::File&);

    void chooseStyle (int index);
    void chooseMode (jam::Mode);
    void choosePreset (int index);
    void showChordMenu (int slot, juce::Rectangle<int> screenArea);
    void addChord();

    // Song sections (verse, chorus...), each with its own chords. The chart
    // shows and edits one of them; `progression` is that one's chords.
    struct Section
    {
        juce::String name;
        jam::Progression slots;
    };

    static constexpr int maxSections = 6;
    static constexpr int endingTag = -1;

    // Saved jams
    jam::JamSetup captureSetup() const;
    void applySetup (const jam::JamSetup&);
    void refreshJamsBox();
    void chooseJam();
    void saveJam (const juce::String& name);
    void saveJamAs();

    juce::ComboBox jamsBox;
    juce::TextButton saveJamButton { "Save" };
    juce::String currentJam;

    void refreshSectionTabs();
    void showSection (int index);
    void pickSection (int index);
    void showSectionMenu (int index);
    void addSection();
    void endSong();
    jam::Arrangement arrangementFor (int section) const;
    int getPlayingSection() const;

    jam::Key key;
    jam::Style style = jam::Style::rock;
    jam::Progression progression;
    std::vector<Section> sections;
    int shownSection = 0;
    int queuedSection = -1;     // the section lined up to play next, or -1
    int followedTag = 0;        // the playing section the chart last followed
    juce::OwnedArray<juce::TextButton> sectionTabs;
    juce::TextButton addSectionButton { "+" };
    juce::TextButton endButton { "End" };

    AudioEngine& engine;
    JamTrack& track;
    TapTempo tapTempo;

    juce::Rectangle<int> setupArea, metronomeArea, chartArea, mixArea, loopArea, loopBarArea, recordArea;

    // Setup
    juce::TextButton playButton { "Play" };
    juce::ToggleButton countIn { "Count in" };
    juce::ComboBox feelBox;
    void showFeel();
    juce::Slider bpm;
    juce::TextButton tapButton { "Tap" };
    juce::Label styleLabel { {}, "Style" }, keyLabel { {}, "Key" }, progressionLabel { {}, "Chords" };
    juce::ComboBox styleBox, rootBox, modeBox, progressionBox;

    // Chords
    ChordChart chart { *this };
    juce::Label nowPlaying;
    juce::Label scales;

    // Mix
    std::array<juce::ToggleButton, jam::numInstruments> partButtons;
    std::array<juce::Slider, jam::numInstruments> partLevels;
    std::array<juce::TextButton, jam::numInstruments> toneButtons;
    juce::TextButton bandToneButton { "Band tone" };
    void showTone (juce::Component& anchor, int instrument);   // -1 for the whole band
    juce::Label soundLabel { {}, "Sound" };
    juce::ComboBox soundBox;
    juce::Array<juce::File> soundFiles;   // soundBox item -> file, from id 2
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Label masterLabel { {}, "Band" };
    juce::Slider master;
    juce::Label loopLevelLabel { {}, "Loops" };
    juce::Slider loopLevel;

    // The player's own backing loop (an audio file), part of the band
    juce::ToggleButton backingLoopButton { "My loop" };
    juce::Slider backingLoopLevel;
    juce::TextButton backingLoopFile { "Add a loop..." };
    juce::ComboBox backingLoopBars;
    juce::TextButton removeBackingLoop { "x" };
    void chooseBackingLoop();
    /** Loads `file` as the backing loop with `bars` bars (0: as near the
        tempo as can be), and sets the tempo to fit it if `fitTempo`. */
    bool useBackingLoop (const juce::File& file, int bars, bool fitTempo, bool quiet = false);
    void clearBackingLoop();
    void refreshBackingLoop();

    // Metronome, in its own box under the band setup
    juce::ToggleButton clickButton { "On" };
    juce::Slider clickVolume;
    juce::ComboBox beatsPerBar;
    juce::ToggleButton accent { "Accent 1" };

    // Loops (under the chords) and take recording (under the mix): the same
    // looper and recorder as the Practice panel
    juce::TextButton loopButton { "Record loop" };
    juce::TextButton overdubButton { "Overdub" };
    juce::TextButton stopLoopButton { "Stop" };
    juce::TextButton undoLoopButton { "Undo" };
    juce::TextButton clearLoopButton { "Clear" };
    juce::ToggleButton lockLoop { "Lock to bars" };
    juce::ComboBox loopBars;
    juce::Label loopStatus;
    LooperLayersView layersView { engine.getPractice().getLooper() };   // one lane per layer, each with an x to remove it
    juce::TextButton recordButton { "Record take" };
    juce::Label recordTime;
    juce::TextButton openFolderButton { "Open folder" };

    // Band or Backing tracks: the panel shows one or the other. The loops and
    // take recording are shared by both.
    juce::TextButton bandViewButton { "Band" }, tracksViewButton { "Backing tracks" };
    bool showingTracks = false;
    std::unique_ptr<BackingTracksView> tracksView;
    juce::Rectangle<int> libraryArea, playerArea;
    void showView (bool tracks);
    void layoutTracks();
    void stopBand();

    std::vector<int> presetIndexes;   // progression box item -> getProgressionPresets() index
    int shownSlot = -2;
};

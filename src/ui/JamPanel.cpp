#include "JamPanel.h"
#include "JamToneEditors.h"

#include "Dialogs.h"
#include "Theme.h"

using namespace jam;

namespace
{
const char* const styleKey = "jam.style";
const char* const rootKey = "jam.keyRoot";
const char* const modeKey = "jam.mode";
const char* const progressionKey = "jam.progression";
const char* const sectionsKey = "jam.sections";
const char* const shownSectionKey = "jam.shownSection";
const char* const currentJamKey = "jam.current";
const char* const backingLoopFileKey = "jam.backingLoopFile";
const char* const backingLoopBarsKey = "jam.backingLoopBars";
const char* const backingLoopDbKey = "jam.backingLoopDb";
const char* const backingLoopOnKey = "jam.backingLoopOn";
const char* const viewKey = "jam.view";
constexpr int saveJamAsId = 1000;
constexpr int deleteJamId = 1001;
constexpr int openJamsFolderId = 1002;

/** A section's tab: click to pick it, right-click for its menu. */
struct SectionTab final : public juce::TextButton
{
    std::function<void()> onRightClick;

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            if (onRightClick != nullptr)
                onRightClick();

            return;
        }

        juce::TextButton::mouseDown (e);
    }
};

const juce::StringArray sectionNames { "Verse", "Chorus", "Bridge", "Solo", "Intro", "Outro" };
const char* const countInKey = "jam.countIn";
const char* const feelKey = "jam.feel";
const std::array<float, 4> feelAmounts { 0.0f, 0.25f, 0.5f, 0.9f };
const char* const masterKey = "jam.masterDb";
const char* const lockKey = "jam.loopLock";
const char* const loopBarsKey = "jam.loopBars";
const char* const soundFontKey = "jam.soundFont";

// The metronome and looper settings keep the names from the old Practice panel,
// so nothing set there is lost.
const char* const bpmKey = "practice.bpm";
const char* const beatsKey = "practice.beatsPerBar";
const char* const clickVolumeKey = "practice.clickVolumeDb";
const char* const accentKey = "practice.accent";
const char* const loopLevelKey = "practice.loopLevelDb";
constexpr int loadSoundId = 1000;
constexpr int openFolderId = 1001;

juce::String levelKey (int part)   { return "jam.levelDb." + juce::String (part); }
juce::String onKey (int part)      { return "jam.on." + juce::String (part); }

constexpr int rowHeight = 28;
constexpr int bigRowHeight = 40;
constexpr int gap = 8;
constexpr int beatsPerRow = 16;

const std::array<juce::String, numInstruments> partTips {
    "Drums: the beat for the style, with a fill at the end of the loop.",
    "Bass: follows the root of each chord. Jazz walks a line through the changes.",
    "Rhythm guitar: strums, chugs or picks the chords, depending on the style.",
    "Piano: an electric piano playing the chords.",
    "Organ: a held organ chord under the band. Off to start with.",
};

void styleCaption (juce::Label& label)
{
    label.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    label.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.7f));
}

void styleNoteLabel (juce::Label& label)
{
    label.setFont (juce::FontOptions (13.0f));
    label.setJustificationType (juce::Justification::topLeft);
    label.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.7f));
}

void styleLevelSlider (juce::Slider& slider, double value, double resetValue)
{
    slider.setSliderStyle (juce::Slider::LinearHorizontal);
    slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 22);
    slider.setRange (JamTrack::minLevelDb, JamTrack::maxLevelDb, 0.5);
    slider.setTextValueSuffix (" dB");
    slider.setDoubleClickReturnValue (true, resetValue);
    slider.setValue (value, juce::dontSendNotification);
}

int qualityIndex (Quality q)
{
    return (int) q;
}

constexpr std::array<Quality, 9> allQualities { Quality::major, Quality::minor, Quality::dominant7, Quality::major7,
                                                Quality::minor7, Quality::sus4, Quality::power, Quality::diminished,
                                                Quality::halfDiminished7 };

}

//==============================================================================
void JamPanel::applySettings (AudioEngine& engine)
{
    auto& settings = engine.getSettings();
    auto& track = engine.getPractice().getJamTrack();

    for (int i = 0; i < numInstruments; ++i)
    {
        const auto instrument = (Instrument) i;

        if (settings.containsKey (levelKey (i)))
            track.setLevelDb (instrument, (float) settings.getDoubleValue (levelKey (i)));

        if (settings.containsKey (onKey (i)))
            track.setOn (instrument, settings.getBoolValue (onKey (i)));
    }

    if (settings.containsKey (masterKey))
        track.setMasterDb ((float) settings.getDoubleValue (masterKey));

    jamtone::load (track, settings);

    // The band's sound: a SoundFont chosen before, or the first one in the
    // SoundFonts folder, or the built-in instruments.
    {
        juce::File font;

        if (settings.containsKey (soundFontKey))
            font = juce::File (settings.getValue (soundFontKey));
        else if (const auto found = jam::SoundFont::getDefaultFolder().findChildFiles (juce::File::findFiles, false, "*.sf2"); ! found.isEmpty())
            font = found.getFirst();

        if (font != juce::File() && font.existsAsFile())
            useSoundFont (engine, font);
    }

    engine.getPractice().setLoopsLockedToBand (settings.getBoolValue (lockKey, true));
    engine.getPractice().setLockedLoopBars (settings.getIntValue (loopBarsKey, 0));

    // The band follows the metronome's tempo, so bring back the last one used.
    auto& metronome = engine.getPractice().getMetronome();
    metronome.setBpm (settings.getDoubleValue (bpmKey, 100.0));
    metronome.setBeatsPerBar (settings.getIntValue (beatsKey, 4));
    metronome.setVolumeDb ((float) settings.getDoubleValue (clickVolumeKey, -12.0));
    metronome.setAccentFirstBeat (settings.getBoolValue (accentKey, true));
    engine.getPractice().getLooper().setLevelDb ((float) settings.getDoubleValue (loopLevelKey, 0.0));
    BackingTracksView::applySettings (engine);
}

void JamPanel::setTempo (AudioEngine& engine, double newBpm)
{
    auto& metronome = engine.getPractice().getMetronome();
    metronome.setBpm (newBpm);
    engine.getSettings().setValue (bpmKey, metronome.getBpm());
}

juce::File JamPanel::getRecordingsFolder()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
        .getChildFile ("Guitar Simulator")
        .getChildFile ("Recordings");
}

bool JamPanel::isAnythingRunning (AudioEngine& engine)
{
    auto& tools = engine.getPractice();
    const auto loopState = tools.getLooper().getState();

    return isBusy (engine)
           || tools.getBackingTrack().isPlaying()
           || tools.getMetronome().isRunning()
           || tools.getRecorder().isRecording()
           || loopState == Looper::State::recording
           || loopState == Looper::State::playing
           || loopState == Looper::State::overdubbing;
}

JamPanel::JamPanel (AudioEngine& engineToUse)
    : TonePanel ("JAM TRACKS"), engine (engineToUse), track (engine.getPractice().getJamTrack())
{
    loadSettings();
    auto& settings = engine.getSettings();

    // Setup
    playButton.setClickingTogglesState (false);
    playButton.setColour (juce::TextButton::buttonOnColourId, Theme::good.darker (0.3f));
    playButton.setTooltip ("Starts or stops the band. It keeps playing while you use the rest of the app.");
    playButton.onClick = [this]
    {
        if (track.isPlaying())
        {
            stopBand();
        }
        else
        {
            // The band and a backing track don't play together.
            engine.getPractice().getBackingTrack().pause();
            rebuild();
            track.start (countIn.getToggleState());
        }

        refreshTransport();
    };
    addAndMakeVisible (playButton);

    countIn.setToggleState (settings.getBoolValue (countInKey, true), juce::dontSendNotification);
    countIn.setTooltip ("Clicks four beats before the band comes in, so you can get ready.");
    countIn.onClick = [this] { engine.getSettings().setValue (countInKey, countIn.getToggleState()); };
    addAndMakeVisible (countIn);

    feelBox.addItem ("On the grid", 1);
    feelBox.addItem ("Tight", 2);
    feelBox.addItem ("Natural", 3);
    feelBox.addItem ("Loose", 4);
    feelBox.setTooltip ("How the band plays together. Natural sits each player a little behind the beat with "
                        "every hit a bit different, like real players; Loose more so; On the grid is exact.");
    track.setFeel ((float) settings.getDoubleValue (feelKey, 0.5));
    showFeel();
    feelBox.onChange = [this]
    {
        const auto amount = feelAmounts[(size_t) juce::jlimit (0, 3, feelBox.getSelectedId() - 1)];
        track.setFeel (amount);
        engine.getSettings().setValue (feelKey, amount);
    };
    addAndMakeVisible (feelBox);

    bpm.setSliderStyle (juce::Slider::LinearHorizontal);
    bpm.setTextBoxStyle (juce::Slider::TextBoxRight, false, 72, 22);
    bpm.setRange (Metronome::minBpm, Metronome::maxBpm, 1.0);
    bpm.setTextValueSuffix (" BPM");
    bpm.setValue (engine.getPractice().getMetronome().getBpm(), juce::dontSendNotification);
    bpm.setTooltip ("Tempo in beats per minute, shared with the metronome and synced delays. "
                    "Drag, or click the number to type one.");
    bpm.onValueChange = [this] { setTempo (engine, bpm.getValue()); };
    addAndMakeVisible (bpm);

    tapButton.setTooltip ("Tap along with the beat, four times or more, to set the tempo.");
    tapButton.onClick = [this]
    {
        if (const auto tapped = tapTempo.tap (juce::Time::getMillisecondCounterHiRes() / 1000.0))
            bpm.setValue (std::round (*tapped), juce::sendNotificationSync);
    };
    addAndMakeVisible (tapButton);

    for (auto* label : { &styleLabel, &keyLabel, &progressionLabel })
    {
        styleCaption (*label);
        addAndMakeVisible (*label);
    }

    const auto& styles = getStyles();

    for (int i = 0; i < (int) styles.size(); ++i)
        styleBox.addItem (styles[(size_t) i].name, i + 1);

    styleBox.setTooltip ("How the band plays: the drum beat, bass line and the way the chords are played. "
                         "Picking a style also picks a typical tempo and progression for it, unless you have edited the chords.");
    styleBox.onChange = [this] { chooseStyle (styleBox.getSelectedId() - 1); };
    addAndMakeVisible (styleBox);


    for (int pc = 0; pc < 12; ++pc)
        rootBox.addItem (noteName (pc, false) + (noteName (pc, false) != noteName (pc, true) ? "/" + noteName (pc, true) : juce::String()), pc + 1);

    rootBox.setTooltip ("The key's home note. The chords move with it, so the progression keeps its shape.");
    rootBox.onChange = [this]
    {
        key.root = rootBox.getSelectedId() - 1;
        engine.getSettings().setValue (rootKey, key.root);
        rebuild();
    };
    addAndMakeVisible (rootBox);

    modeBox.addItem ("Major", 1);
    modeBox.addItem ("Minor", 2);
    modeBox.setTooltip ("Major sounds bright, minor sounds darker. Changes the chords that fit the key.");
    modeBox.onChange = [this] { chooseMode (modeBox.getSelectedId() == 2 ? Mode::minor : Mode::major); };
    addAndMakeVisible (modeBox);

    progressionBox.setTooltip ("Common chord progressions for the key. Click a chord in the chart to change it.");
    progressionBox.onChange = [this]
    {
        const auto id = progressionBox.getSelectedId();

        if (id > 0 && id <= (int) presetIndexes.size())
            choosePreset (presetIndexes[(size_t) id - 1]);
    };
    addAndMakeVisible (progressionBox);

    // Chords
    chart.setTooltip ("Click a chord to change it, set its length, add one after it or remove it.");
    addAndMakeVisible (chart);

    nowPlaying.setFont (juce::FontOptions (15.0f, juce::Font::bold));
    nowPlaying.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (nowPlaying);

    styleNoteLabel (scales);
    addAndMakeVisible (scales);

    // Mix
    styleCaption (soundLabel);
    addAndMakeVisible (soundLabel);
    soundBox.setTooltip ("Built-in: instruments made in the app. A SoundFont (.sf2 file) plays recorded instruments and "
                         "sounds more real. Put .sf2 files in Documents\\Guitar Simulator\\SoundFonts, or load one from anywhere.");
    soundBox.onChange = [this] { chooseSound(); };
    addAndMakeVisible (soundBox);
    refreshSoundBox();

    for (int i = 0; i < numInstruments; ++i)
    {
        const auto instrument = (Instrument) i;
        auto& button = partButtons[(size_t) i];
        auto& level = partLevels[(size_t) i];

        button.setButtonText (instrumentName (instrument));
        button.setToggleState (track.isOn (instrument), juce::dontSendNotification);
        button.setTooltip (partTips[(size_t) i] + " Click to switch it on or off.");
        button.onClick = [this, i, instrument]
        {
            const auto on = partButtons[(size_t) i].getToggleState();
            track.setOn (instrument, on);
            engine.getSettings().setValue (onKey (i), on);
            partLevels[(size_t) i].setEnabled (on);
        };
        addAndMakeVisible (button);

        styleLevelSlider (level, track.getLevelDb (instrument), -4.0);
        level.setEnabled (track.isOn (instrument));
        level.setTooltip ("How loud the " + instrumentName (instrument).toLowerCase() + " is. Double-click to reset.");
        level.onValueChange = [this, i, instrument]
        {
            track.setLevelDb (instrument, (float) partLevels[(size_t) i].getValue());
            engine.getSettings().setValue (levelKey (i), partLevels[(size_t) i].getValue());
        };
        addAndMakeVisible (level);

        auto& tone = toneButtons[(size_t) i];
        tone.setButtonText ("Tone");
        tone.setTooltip ("The " + instrumentName (instrument).toLowerCase() + "'s sound, bass, treble and room.");
        tone.onClick = [this, i] { showTone (toneButtons[(size_t) i], i); };
        addAndMakeVisible (tone);
    }

    bandToneButton.setTooltip ("The whole band's sound: the room's size and reverb, warmth and brightness.");
    bandToneButton.onClick = [this] { showTone (bandToneButton, -1); };
    addAndMakeVisible (bandToneButton);

    styleCaption (masterLabel);
    addAndMakeVisible (masterLabel);
    styleLevelSlider (master, track.getMasterDb(), -6.0);
    master.setTooltip ("How loud the whole band is against your guitar. Double-click to reset.");
    master.onValueChange = [this]
    {
        track.setMasterDb ((float) master.getValue());
        engine.getSettings().setValue (masterKey, master.getValue());
    };
    addAndMakeVisible (master);

    // The player's own backing loop
    track.setBackingLoopDb ((float) settings.getDoubleValue (backingLoopDbKey, -6.0));
    track.setBackingLoopOn (settings.getBoolValue (backingLoopOnKey, true));
    backingLoopButton.setToggleState (track.isBackingLoopOn(), juce::dontSendNotification);
    backingLoopButton.setTooltip ("A recording of your own (a drum loop, say) that plays with the band. "
                                  "Click to switch it on or off.");
    backingLoopButton.onClick = [this]
    {
        track.setBackingLoopOn (backingLoopButton.getToggleState());
        engine.getSettings().setValue (backingLoopOnKey, backingLoopButton.getToggleState());
        refreshBackingLoop();
    };
    addAndMakeVisible (backingLoopButton);

    styleLevelSlider (backingLoopLevel, track.getBackingLoopDb(), -6.0);
    backingLoopLevel.setTooltip ("How loud your loop is. Double-click to reset.");
    backingLoopLevel.onValueChange = [this]
    {
        track.setBackingLoopDb ((float) backingLoopLevel.getValue());
        engine.getSettings().setValue (backingLoopDbKey, backingLoopLevel.getValue());
    };
    addAndMakeVisible (backingLoopLevel);

    backingLoopFile.setTooltip ("Choose a loop (MP3, WAV, FLAC, Ogg or AIFF) that starts on beat 1. It repeats with the band, "
                                "and the tempo is set so it plays at its own speed. Turn the band's drums off to "
                                "use your own drum loop instead.");
    backingLoopFile.onClick = [this] { chooseBackingLoop(); };
    addAndMakeVisible (backingLoopFile);

    for (int bars = 1; bars <= 32; ++bars)
        backingLoopBars.addItem (juce::String (bars) + (bars == 1 ? " bar" : " bars"), bars);

    backingLoopBars.setTooltip ("How many bars of 4 beats the loop holds. Changing it sets the tempo to match.");
    backingLoopBars.onChange = [this]
    {
        if (const auto* loop = track.getBackingLoop(); loop != nullptr && backingLoopBars.getSelectedId() != loop->bars)
            useBackingLoop (loop->file, backingLoopBars.getSelectedId(), true);
    };
    addAndMakeVisible (backingLoopBars);

    removeBackingLoop.setTooltip ("Takes your loop out of the band.");
    removeBackingLoop.onClick = [this] { clearBackingLoop(); };
    addAndMakeVisible (removeBackingLoop);

    if (const auto saved = settings.getValue (backingLoopFileKey); saved.isNotEmpty() && track.getBackingLoop() == nullptr)
        useBackingLoop (juce::File (saved), settings.getIntValue (backingLoopBarsKey, 0), false, true);

    refreshBackingLoop();

    // Loop playback level
    styleCaption (loopLevelLabel);
    addAndMakeVisible (loopLevelLabel);
    styleLevelSlider (loopLevel, engine.getPractice().getLooper().getLevelDb(), 0.0);
    loopLevel.setRange (Looper::minLevelDb, Looper::maxLevelDb, 0.5);
    loopLevel.setValue (engine.getPractice().getLooper().getLevelDb(), juce::dontSendNotification);
    loopLevel.setTooltip ("How loud your loops play back. Loops hold only your guitar, not the band.");
    loopLevel.onValueChange = [this]
    {
        engine.getPractice().getLooper().setLevelDb ((float) loopLevel.getValue());
        engine.getSettings().setValue (loopLevelKey, loopLevel.getValue());
    };
    addAndMakeVisible (loopLevel);

    // Metronome: its own on/off and level, like a band member. It is never recorded or looped.
    {
        auto& metronome = engine.getPractice().getMetronome();

        clickButton.setToggleState (metronome.isRunning(), juce::dontSendNotification);
        clickButton.setTooltip ("Starts or stops the click, with or without the band. It is never recorded or looped.");
        clickButton.onClick = [this]
        {
            engine.getPractice().getMetronome().setRunning (clickButton.getToggleState());
            clickVolume.setEnabled (clickButton.getToggleState());
        };
        addAndMakeVisible (clickButton);

        styleLevelSlider (clickVolume, metronome.getVolumeDb(), -12.0);
        clickVolume.setRange (Metronome::minVolumeDb, Metronome::maxVolumeDb, 0.5);
        clickVolume.setValue (metronome.getVolumeDb(), juce::dontSendNotification);
        clickVolume.setEnabled (metronome.isRunning());
        clickVolume.setTooltip ("How loud the click is. Double-click to reset.");
        clickVolume.onValueChange = [this]
        {
            engine.getPractice().getMetronome().setVolumeDb ((float) clickVolume.getValue());
            engine.getSettings().setValue (clickVolumeKey, clickVolume.getValue());
        };
        addAndMakeVisible (clickVolume);

        for (int beats = 1; beats <= Metronome::maxBeatsPerBar; ++beats)
            beatsPerBar.addItem (juce::String (beats) + (beats == 1 ? " beat" : " beats"), beats);

        beatsPerBar.setSelectedId (metronome.getBeatsPerBar(), juce::dontSendNotification);
        beatsPerBar.setTooltip ("Beats in each bar of the click. The band always plays four to a bar.");
        beatsPerBar.onChange = [this]
        {
            engine.getPractice().getMetronome().setBeatsPerBar (beatsPerBar.getSelectedId());
            engine.getSettings().setValue (beatsKey, beatsPerBar.getSelectedId());
        };
        addAndMakeVisible (beatsPerBar);

        accent.setToggleState (metronome.getAccentFirstBeat(), juce::dontSendNotification);
        accent.setTooltip ("Plays a higher click on the first beat of each bar.");
        accent.onClick = [this]
        {
            engine.getPractice().getMetronome().setAccentFirstBeat (accent.getToggleState());
            engine.getSettings().setValue (accentKey, accent.getToggleState());
        };
        addAndMakeVisible (accent);
    }

    styleBox.setSelectedId ((int) style + 1, juce::dontSendNotification);
    rootBox.setSelectedId (key.root + 1, juce::dontSendNotification);
    modeBox.setSelectedId (key.mode == Mode::minor ? 2 : 1, juce::dontSendNotification);

    // Saved jams
    currentJam = settings.getValue (currentJamKey);
    jamsBox.setTooltip ("Saved jams: the style, key, sections and chords, tempo and mix, under a name. "
                        "Pick one to load it.");
    jamsBox.onChange = [this] { chooseJam(); };
    addAndMakeVisible (jamsBox);
    refreshJamsBox();

    saveJamButton.setTooltip ("Saves this jam under its name, or asks for a name if it has none.");
    saveJamButton.onClick = [this]
    {
        if (currentJam.isNotEmpty())
            saveJam (currentJam);
        else
            saveJamAs();
    };
    addAndMakeVisible (saveJamButton);

    // Sections
    addSectionButton.setTooltip ("Adds a section (a chorus, a bridge...) with its own chords, starting as a copy of this one.");
    addSectionButton.onClick = [this] { addSection(); };
    addAndMakeVisible (addSectionButton);

    endButton.setTooltip ("Ends the song: on the next bar the band plays the key's home chord, lets it ring and stops.");
    endButton.onClick = [this] { endSong(); };
    addAndMakeVisible (endButton);

    rebuild();
    refreshTransport();
    // Loop and record
    auto& tools = engine.getPractice();
    auto& looper = tools.getLooper();

    loopButton.setTooltip ("Records a loop of your playing over the band. Locked to bars, it starts on the next bar "
                           "(starting the band first if it isn't playing) and stops by itself after the loop length; "
                           "otherwise press again to start it looping.");
    loopButton.onClick = [this, &tools]
    {
        // Locked to bars with the band stopped, Record loop starts the band too.
        if (tools.areLoopsLockedToBand() && tools.getLooper().getState() == Looper::State::empty && ! track.isPlaying())
            rebuild();

        tools.pressLooperMain (countIn.getToggleState());
        refreshTransport();
    };
    addAndMakeVisible (loopButton);

    overdubButton.setTooltip ("Adds a new layer on top of the loop. Each press starts another layer; "
                              "Record loop or Stop ends it. Locked to bars, it starts on the next bar line "
                              "and ends by itself after one pass of the loop.");
    overdubButton.onClick = [&tools] { tools.pressLooperOverdub(); };
    addAndMakeVisible (overdubButton);

    stopLoopButton.setTooltip ("Stops the loop. The band keeps playing.");
    stopLoopButton.onClick = [&looper] { looper.pressStop(); };
    addAndMakeVisible (stopLoopButton);

    undoLoopButton.setTooltip ("Takes back the newest layer.");
    undoLoopButton.onClick = [&looper] { looper.pressUndo(); };
    addAndMakeVisible (undoLoopButton);

    clearLoopButton.setTooltip ("Throws the loop away so you can record a new one.");
    clearLoopButton.onClick = [&looper] { looper.pressClear(); };
    addAndMakeVisible (clearLoopButton);

    lockLoop.setToggleState (tools.areLoopsLockedToBand(), juce::dontSendNotification);
    lockLoop.setTooltip ("While the band plays, loops start on a bar line and last a whole number of bars, "
                         "so they stay in time with the band.");
    lockLoop.onClick = [this, &tools]
    {
        tools.setLoopsLockedToBand (lockLoop.getToggleState());
        engine.getSettings().setValue (lockKey, lockLoop.getToggleState());
        loopBars.setEnabled (lockLoop.getToggleState());
    };
    addAndMakeVisible (lockLoop);

    loopBars.addItem ("Whole progression", 1);
    loopBars.addItem ("1 bar", 2);
    loopBars.addItem ("2 bars", 3);
    loopBars.addItem ("4 bars", 4);
    loopBars.addItem ("8 bars", 5);
    {
        const auto bars = tools.getLockedLoopBars();
        loopBars.setSelectedId (bars == 1 ? 2 : bars == 2 ? 3 : bars == 4 ? 4 : bars == 8 ? 5 : 1, juce::dontSendNotification);
    }
    loopBars.setTooltip ("How long a locked loop is.");
    loopBars.setEnabled (tools.areLoopsLockedToBand());
    loopBars.onChange = [this, &tools]
    {
        static const std::array<int, 5> bars { 0, 1, 2, 4, 8 };
        const auto value = bars[(size_t) juce::jlimit (0, 4, loopBars.getSelectedId() - 1)];
        tools.setLockedLoopBars (value);
        engine.getSettings().setValue (loopBarsKey, value);
    };
    addAndMakeVisible (loopBars);

    layersView.setTooltip ("Each layer of the loop, oldest at the top. Press a layer's x to remove it; "
                           "Overdub adds another.");
    addAndMakeVisible (layersView);

    styleNoteLabel (loopStatus);
    loopStatus.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (loopStatus);

    recordButton.setColour (juce::TextButton::buttonOnColourId, Theme::danger);
    recordButton.setTooltip ("Records what you hear (guitar, loop and band) plus the plain guitar to WAV files, "
                             "in the same folder as the Practice panel's takes.");
    recordButton.onClick = [this] { toggleRecording(); };
    addAndMakeVisible (recordButton);

    recordTime.setFont (juce::FontOptions (20.0f, juce::Font::bold));
    recordTime.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (recordTime);

    openFolderButton.setTooltip ("Opens " + getRecordingsFolder().getFullPathName() + ", where takes are saved.");
    openFolderButton.onClick = []
    {
        const auto folder = getRecordingsFolder();
        folder.createDirectory();
        folder.startAsProcess();
    };
    addAndMakeVisible (openFolderButton);

    // Band or Backing tracks
    for (auto* b : { &bandViewButton, &tracksViewButton })
    {
        b->setClickingTogglesState (false);
        b->setColour (juce::TextButton::buttonOnColourId, Theme::accent.darker (0.2f));
        addAndMakeVisible (*b);
    }

    bandViewButton.setTooltip ("The backing band: pick a style, key and chords.");
    bandViewButton.onClick = [this] { showView (false); };
    tracksViewButton.setTooltip ("Your own backing tracks (MP3, WAV...): a library to import them into, and a player "
                                 "with loops, speed and pitch.");
    tracksViewButton.onClick = [this] { showView (true); };

    tracksView = std::make_unique<BackingTracksView> (*this, engine);
    tracksView->onPlay = [this]
    {
        if (track.isPlaying())
            stopBand();
    };
    tracksView->onUseAsLoop = [this] (const juce::File& file)
    {
        if (useBackingLoop (file, 0, true))
            showView (false);
    };

    refreshLooper();
    refreshRecorder();
    showView (settings.getValue (viewKey) == "tracks");
    startTimerHz (30);
}

JamPanel::~JamPanel() = default;

void JamPanel::stopBand()
{
    track.stop();
    track.cancelQueued();
    queuedSection = -1;
    engine.getPractice().cancelLooperWaitForBand();
    refreshTransport();
}

void JamPanel::showView (bool tracks)
{
    showingTracks = tracks;
    engine.getSettings().setValue (viewKey, tracks ? "tracks" : "band");
    bandViewButton.setToggleState (! tracks, juce::dontSendNotification);
    tracksViewButton.setToggleState (tracks, juce::dontSendNotification);
    tracksView->setVisible (tracks);

    // A backing track has no bar lines for loops to lock to.
    engine.getPractice().setLoopsLockedToBand (! tracks && lockLoop.getToggleState());

    resized();
    repaint();
}

juce::String JamPanel::useSoundFont (AudioEngine& engine, const juce::File& file)
{
    auto& track = engine.getPractice().getJamTrack();

    if (file == juce::File())
    {
        track.setSoundFont (nullptr);
        engine.getSettings().setValue (soundFontKey, juce::String());
        return {};
    }

    juce::String error;
    auto font = jam::SoundFont::load (file, error);

    if (font == nullptr)
        return error;

    track.setSoundFont (std::move (font));
    engine.getSettings().setValue (soundFontKey, file.getFullPathName());
    return {};
}

void JamPanel::refreshSoundBox()
{
    soundBox.clear (juce::dontSendNotification);
    soundFiles.clear();
    soundBox.addItem ("Built-in", 1);

    auto found = jam::SoundFont::getDefaultFolder().findChildFiles (juce::File::findFiles, false, "*.sf2");
    const auto current = track.getSoundFontFile();

    if (current != juce::File() && ! found.contains (current))
        found.add (current);

    for (const auto& file : found)
    {
        soundFiles.add (file);
        soundBox.addItem (file.getFileNameWithoutExtension(), soundFiles.size() + 1);
    }

    soundBox.addSeparator();
    soundBox.addItem ("Load a SoundFont file...", loadSoundId);
    soundBox.addItem ("Open the SoundFonts folder", openFolderId);

    const auto index = soundFiles.indexOf (current);
    soundBox.setSelectedId (index >= 0 ? index + 2 : 1, juce::dontSendNotification);
}

void JamPanel::showTone (juce::Component& anchor, int instrument)
{
    const auto onChange = [this] { jamtone::save (track, engine.getSettings()); };
    std::unique_ptr<juce::Component> editor;

    if (instrument < 0)
        editor = std::make_unique<jamtone::BandEditor> (track, onChange);
    else
        editor = std::make_unique<jamtone::PartEditor> (track, (Instrument) instrument, onChange);

    juce::CallOutBox::launchAsynchronously (std::move (editor), anchor.getScreenBounds(), nullptr);
}

void JamPanel::showFeel()
{
    // The nearest of the choices to the stored amount.
    const auto amount = track.getFeel();
    int best = 0;

    for (int i = 1; i < (int) feelAmounts.size(); ++i)
        if (std::abs (feelAmounts[(size_t) i] - amount) < std::abs (feelAmounts[(size_t) best] - amount))
            best = i;

    feelBox.setSelectedId (best + 1, juce::dontSendNotification);
}

void JamPanel::chooseBackingLoop()
{
    const auto* loop = track.getBackingLoop();
    const auto start = loop != nullptr ? loop->file : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);

    chooser = std::make_unique<juce::FileChooser> ("Choose a loop to play with the band", start, backing::getFilePatterns());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe = juce::Component::SafePointer<JamPanel> (this)] (const juce::FileChooser& c)
                          {
                              if (safe != nullptr && c.getResult() != juce::File())
                                  safe->useBackingLoop (c.getResult(), 0, true);
                          });
}

bool JamPanel::useBackingLoop (const juce::File& file, int bars, bool fitTempo, bool quiet)
{
    juce::String error;
    auto loop = jam::BackingLoop::load (file, error);

    if (loop == nullptr)
    {
        if (! quiet)
            dialogs::showMessage ("Could not use that loop", file.getFileName() + ": " + error);

        return false;
    }

    loop->bars = bars > 0 ? bars : jam::BackingLoop::barsNear (loop->getSeconds(), engine.getPractice().getMetronome().getBpm());

    if (fitTempo)
    {
        auto natural = loop->naturalBpm();

        // Keep the tempo in the metronome's range by counting more or fewer bars.
        while (natural > 240.0 && loop->bars > 1)
            natural = (--loop->bars) * 4.0 * 60.0 / loop->getSeconds();

        while (natural < 40.0 && loop->bars < 64)
            natural = (++loop->bars) * 4.0 * 60.0 / loop->getSeconds();

        setTempo (engine, natural);
    }

    auto& settings = engine.getSettings();
    settings.setValue (backingLoopFileKey, file.getFullPathName());
    settings.setValue (backingLoopBarsKey, loop->bars);
    track.setBackingLoop (std::move (loop));
    refreshBackingLoop();
    return true;
}

void JamPanel::clearBackingLoop()
{
    track.setBackingLoop (nullptr);
    engine.getSettings().removeValue (backingLoopFileKey);
    engine.getSettings().removeValue (backingLoopBarsKey);
    refreshBackingLoop();
}

void JamPanel::refreshBackingLoop()
{
    const auto* loop = track.getBackingLoop();
    const bool has = loop != nullptr;

    backingLoopFile.setButtonText (has ? loop->file.getFileNameWithoutExtension() : "Add a loop...");
    backingLoopFile.setTooltip (has ? loop->file.getFullPathName() + "\n" + juce::String (loop->getSeconds(), 2)
                                          + " s, plays at its own speed at " + juce::String (loop->naturalBpm(), 1)
                                          + " BPM. Click to choose another."
                                    : "Choose a loop (MP3, WAV, FLAC, Ogg or AIFF) that starts on beat 1. It repeats with the band, "
                                      "and the tempo is set so it plays at its own speed. Turn the band's drums off to "
                                      "use your own drum loop instead.");
    backingLoopBars.setVisible (has);
    removeBackingLoop.setVisible (has);
    backingLoopButton.setEnabled (has);
    backingLoopLevel.setEnabled (has && track.isBackingLoopOn());

    if (has)
        backingLoopBars.setSelectedId (loop->bars, juce::dontSendNotification);

    resized();
}

void JamPanel::chooseSound()
{
    const auto id = soundBox.getSelectedId();

    if (id == openFolderId)
    {
        const auto folder = jam::SoundFont::getDefaultFolder();
        folder.createDirectory();
        folder.startAsProcess();
        refreshSoundBox();
        return;
    }

    if (id == loadSoundId)
    {
        chooser = std::make_unique<juce::FileChooser> ("Choose a SoundFont", jam::SoundFont::getDefaultFolder(), "*.sf2");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe = juce::Component::SafePointer<JamPanel> (this)] (const juce::FileChooser& c)
                              {
                                  if (safe == nullptr)
                                      return;

                                  if (const auto file = c.getResult(); file != juce::File())
                                  {
                                      const auto error = useSoundFont (safe->engine, file);

                                      if (error.isNotEmpty())
                                          dialogs::showMessage ("Could not use that SoundFont", error);
                                  }

                                  safe->refreshSoundBox();
                              });
        return;
    }

    const auto error = useSoundFont (engine, id >= 2 && id - 2 < soundFiles.size() ? soundFiles[id - 2] : juce::File());

    if (error.isNotEmpty())
        dialogs::showMessage ("Could not use that SoundFont", error);

    refreshSoundBox();
}

void JamPanel::refreshLooper()
{
    auto& tools = engine.getPractice();
    auto& looper = tools.getLooper();
    const auto state = looper.getState();
    const auto rate = looper.getSampleRate();
    const auto seconds = rate > 0.0 ? looper.getLength() / rate : 0.0;
    const auto waiting = tools.isLooperWaitingForBar();

    juce::String action, text;
    auto colour = Theme::raised;

    switch (state)
    {
        case Looper::State::empty:
            action = waiting ? "Waiting..." : "Record loop";
            colour = Theme::danger.withMultipliedSaturation (0.7f);
            text = waiting ? (track.getPositionBeats() < 0.0 ? "Recording starts when the band comes in."
                                                             : "Recording starts on the next bar.")
                 : ! tools.areLoopsLockedToBand() ? "Press Record loop, play, then press Play to loop it."
                 : track.isPlaying()              ? "Press Record loop and it starts on the next bar."
                                                  : "Record loop starts the band and records from its first bar.";
            break;

        case Looper::State::recording:
            action = waiting ? "Waiting..." : tools.isLooperRecordingLocked() ? "Recording" : "Play";
            colour = Theme::good.darker (0.3f);
            text = "Recording  " + juce::String (seconds, 1) + " s"
                   + (tools.isLooperRecordingLocked() ? juce::String (". It loops by itself at the end.") : juce::String());
            break;

        case Looper::State::playing:
            action = "Playing";
            colour = Theme::good.darker (0.3f);
            text = waiting ? juce::String ("Overdub starts on the next bar.") : "Looping " + juce::String (seconds, 1) + " s, " + juce::String (looper.getNumLayers())
                   + (looper.getNumLayers() == 1 ? " layer." : " layers.") + " Overdub adds another.";
            break;

        case Looper::State::overdubbing:
            action = "Play";
            colour = Theme::good.darker (0.3f);
            text = waiting ? "Overdubbing. It stops at the next bar."
                           : "Overdubbing. Press Overdub or Play to keep it, Undo to drop it.";
            break;

        case Looper::State::stopped:
            action = "Play";
            colour = Theme::good.darker (0.3f);
            text = "Loop stopped and kept.";
            break;
    }

    if (loopButton.getButtonText() != action)
        loopButton.setButtonText (action);

    loopButton.setColour (juce::TextButton::buttonColourId, colour);
    loopButton.setEnabled (state != Looper::State::playing && ! (state == Looper::State::recording && tools.isLooperRecordingLocked() && waiting));

    if (loopStatus.getText() != text)
        loopStatus.setText (text, juce::dontSendNotification);

    const bool hasLoop = state != Looper::State::empty;
    overdubButton.setEnabled (hasLoop);
    overdubButton.setColour (juce::TextButton::buttonColourId,
                             state == Looper::State::overdubbing ? Theme::warning : Theme::warning.darker (0.75f));
    overdubButton.setColour (juce::TextButton::textColourOffId,
                             state == Looper::State::overdubbing ? Theme::sunken : juce::Colours::white);
    stopLoopButton.setEnabled (hasLoop && state != Looper::State::stopped);
    clearLoopButton.setEnabled (hasLoop);
    undoLoopButton.setEnabled (looper.canUndo());
}

void JamPanel::refreshRecorder()
{
    auto& recorder = engine.getPractice().getRecorder();

    if (recorder.isRecording() && recorder.wasInterrupted())
        recorder.stop();

    const bool recording = recorder.isRecording();
    recordButton.setToggleState (recording, juce::dontSendNotification);
    recordButton.setButtonText (recording ? "Stop recording" : "Record take");

    const auto seconds = recording ? (int) recorder.getSecondsRecorded() : 0;
    const auto time = juce::String (seconds / 60) + ":" + juce::String (seconds % 60).paddedLeft ('0', 2);

    if (recordTime.getText() != time)
        recordTime.setText (time, juce::dontSendNotification);

    recordTime.setColour (juce::Label::textColourId, recording ? Theme::danger : juce::Colours::white.withAlpha (0.4f));
}

void JamPanel::toggleRecording()
{
    auto& recorder = engine.getPractice().getRecorder();

    if (recorder.isRecording())
    {
        const auto take = recorder.stop();
        loopStatus.setText ("Saved \"" + take.processed.getFileName() + "\" in Documents\\Guitar Simulator\\Recordings.",
                            juce::dontSendNotification);
    }
    else
    {
        const auto name = "Jam " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S");
        const auto error = recorder.start (getRecordingsFolder(), name);

        if (error.isNotEmpty())
            dialogs::showMessage ("Could not start recording", error);
    }

    refreshRecorder();
}

void JamPanel::loadSettings()
{
    auto& settings = engine.getSettings();
    style = (Style) juce::jlimit (0, numStyles - 1, settings.getIntValue (styleKey, (int) Style::blues));
    const auto& info = getStyleInfo (style);

    key.root = juce::jlimit (0, 11, settings.getIntValue (rootKey, 9));
    key.mode = settings.getIntValue (modeKey, (int) info.suggestedMode) == (int) Mode::minor ? Mode::minor : Mode::major;
    progression = progressionFromString (settings.getValue (progressionKey));

    if (progression.empty())
    {
        for (const auto& p : getProgressionPresets())
            if (p.name == info.suggestedProgression)
                progression = p.slots;

        key.mode = info.suggestedMode;
    }

    // The song's sections, each with its own chords.
    sections.clear();

    if (const auto saved = juce::JSON::parse (settings.getValue (sectionsKey)); saved.isArray())
    {
        for (const auto& item : *saved.getArray())
        {
            auto slots = progressionFromString (item["chords"].toString());

            if (! slots.empty() && (int) sections.size() < maxSections)
                sections.push_back ({ item["name"].toString(), std::move (slots) });
        }
    }

    if (sections.empty())
        sections.push_back ({ sectionNames[0], progression });

    shownSection = juce::jlimit (0, (int) sections.size() - 1, settings.getIntValue (shownSectionKey, 0));
    progression = sections[(size_t) shownSection].slots;
}

void JamPanel::saveProgression()
{
    auto& settings = engine.getSettings();
    settings.setValue (progressionKey, progressionToString (progression));
    settings.setValue (modeKey, (int) key.mode);
    settings.setValue (styleKey, (int) style);

    juce::Array<juce::var> list;

    for (const auto& section : sections)
    {
        auto* item = new juce::DynamicObject();
        item->setProperty ("name", section.name);
        item->setProperty ("chords", progressionToString (section.slots));
        list.add (juce::var (item));
    }

    settings.setValue (sectionsKey, juce::JSON::toString (juce::var (list), true));
    settings.setValue (shownSectionKey, shownSection);
}

jam::Arrangement JamPanel::arrangementFor (int section) const
{
    auto arrangement = arrange (sections[(size_t) section].slots, key, style);
    arrangement.tag = section + 1;
    return arrangement;
}

int JamPanel::getPlayingSection() const
{
    const auto tag = track.getPlayingTag();
    return track.isPlaying() && tag >= 1 && tag <= (int) sections.size() ? tag - 1 : -1;
}

void JamPanel::rebuild()
{
    sections[(size_t) shownSection].slots = progression;

    // The section playing changes straight away (a new key or chord is heard at
    // once); one lined up to play next is lined up again with the change.
    const auto playingSection = getPlayingSection();
    track.setArrangement (arrangementFor (playingSection >= 0 ? playingSection : shownSection));

    if (queuedSection >= 0 && queuedSection < (int) sections.size() && track.isPlaying())
        track.queueArrangement (arrangementFor (queuedSection), false);

    saveProgression();
    refreshSectionTabs();
    refreshProgressionBox();
    refreshInfo();
    chart.repaint();
}

//==============================================================================
void JamPanel::chooseStyle (int index)
{
    if (! juce::isPositiveAndBelow (index, numStyles))
        return;

    // A stock progression follows the style; one you have edited stays.
    bool stock = false;

    for (const auto& p : getProgressionPresets())
        stock = stock || (p.slots == progression && p.mode == key.mode);

    style = (Style) index;
    const auto& info = getStyleInfo (style);

    if (stock)
    {
        for (const auto& p : getProgressionPresets())
            if (p.name == info.suggestedProgression)
                progression = p.slots;

        key.mode = info.suggestedMode;
        modeBox.setSelectedId (key.mode == Mode::minor ? 2 : 1, juce::dontSendNotification);
    }

    bpm.setValue (info.suggestedBpm, juce::sendNotificationSync);
    rebuild();
}

void JamPanel::chooseMode (Mode mode)
{
    if (mode == key.mode)
        return;

    // A stock progression is swapped for one written for the new mode.
    const auto& presets = getProgressionPresets();
    bool stock = false;

    for (const auto& p : presets)
        stock = stock || (p.slots == progression && p.mode == key.mode);

    key.mode = mode;

    if (stock)
    {
        const auto& info = getStyleInfo (style);
        const ProgressionPreset* replacement = nullptr;

        for (const auto& p : presets)
            if (p.mode == mode && (replacement == nullptr || (info.suggestedMode == mode && p.name == info.suggestedProgression)))
                replacement = &p;

        if (replacement != nullptr)
            progression = replacement->slots;
    }

    rebuild();
}

void JamPanel::choosePreset (int index)
{
    const auto& presets = getProgressionPresets();

    if (! juce::isPositiveAndBelow (index, (int) presets.size()))
        return;

    progression = presets[(size_t) index].slots;
    key.mode = presets[(size_t) index].mode;
    modeBox.setSelectedId (key.mode == Mode::minor ? 2 : 1, juce::dontSendNotification);
    rebuild();
}

void JamPanel::refreshProgressionBox()
{
    progressionBox.clear (juce::dontSendNotification);
    presetIndexes.clear();

    const auto& presets = getProgressionPresets();
    int selected = 0;

    for (int i = 0; i < (int) presets.size(); ++i)
    {
        if (presets[(size_t) i].mode != key.mode)
            continue;

        presetIndexes.push_back (i);
        progressionBox.addItem (presets[(size_t) i].name, (int) presetIndexes.size());

        if (presets[(size_t) i].slots == progression)
            selected = (int) presetIndexes.size();
    }

    if (selected > 0)
        progressionBox.setSelectedId (selected, juce::dontSendNotification);
    else
        progressionBox.setText ("Your own chords", juce::dontSendNotification);
}

//==============================================================================
void JamPanel::showChordMenu (int slot, juce::Rectangle<int> screenArea)
{
    if (! juce::isPositiveAndBelow (slot, (int) progression.size()))
        return;

    const auto current = progression[(size_t) slot];
    const auto choices = chordsForKey (key.mode);

    juce::PopupMenu menu;
    juce::String group;

    for (int i = 0; i < (int) choices.size(); ++i)
    {
        const auto& choice = choices[(size_t) i];

        if (choice.group != group)
        {
            group = choice.group;
            menu.addSectionHeader (group == "In the key" ? "Chords in " + keyName (key) : group);
        }

        menu.addItem (1000 + i, chordName (choice.chord, key) + "    " + romanNumeral (choice.chord, key.mode),
                      true, choice.chord == current.chord);
    }

    juce::PopupMenu anyChord;

    for (int pc = 0; pc < 12; ++pc)
    {
        juce::PopupMenu forRoot;
        const auto degree = ((pc - key.root) % 12 + 12) % 12;

        for (auto q : allQualities)
        {
            const Chord chord { degree, q };
            forRoot.addItem (2000 + degree * 16 + qualityIndex (q),
                             chordName (chord, key) + "  (" + qualityName (q) + ")", true, chord == current.chord);
        }

        anyChord.addSubMenu (noteName (pc, keyUsesFlats (key)), forRoot);
    }

    menu.addSeparator();
    menu.addSubMenu ("Any chord", anyChord);

    juce::PopupMenu length;
    const auto room = maxProgressionBeats - totalBeats (progression) + current.beats;

    for (auto [beats, name] : { std::pair { 2, "Half a bar" }, std::pair { 4, "1 bar" }, std::pair { 8, "2 bars" }, std::pair { 16, "4 bars" } })
        length.addItem (3000 + beats, name, beats <= room, beats == current.beats);

    menu.addSubMenu ("Length", length);
    menu.addSeparator();
    menu.addItem (4000, "Add a chord after this one", totalBeats (progression) + 4 <= maxProgressionBeats);
    menu.addItem (4001, "Remove this chord", progression.size() > 1);

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (screenArea),
                        [safe = juce::Component::SafePointer<JamPanel> (this), slot, choices] (int result)
                        {
                            if (safe == nullptr || result == 0 || ! juce::isPositiveAndBelow (slot, (int) safe->progression.size()))
                                return;

                            auto& p = safe->progression;

                            if (result >= 1000 && result < 2000)
                                p[(size_t) slot].chord = choices[(size_t) (result - 1000)].chord;
                            else if (result >= 2000 && result < 3000)
                                p[(size_t) slot].chord = { (result - 2000) / 16, (Quality) ((result - 2000) % 16) };
                            else if (result >= 3000 && result < 4000)
                                p[(size_t) slot].beats = result - 3000;
                            else if (result == 4000)
                                p.insert (p.begin() + slot + 1, Slot { p[(size_t) slot].chord, 4 });
                            else if (result == 4001 && p.size() > 1)
                                p.erase (p.begin() + slot);

                            safe->rebuild();
                        });
}

void JamPanel::addChord()
{
    if (totalBeats (progression) + 4 > maxProgressionBeats)
        return;

    progression.push_back ({ { 0, key.mode == Mode::minor ? Quality::minor : Quality::major }, 4 });
    rebuild();

    // Open the menu on the new chord straight away, so it can be picked.
    for (const auto& piece : chart.layoutPieces())
        if (piece.slot == (int) progression.size() - 1)
            showChordMenu (piece.slot, chart.localAreaToGlobal (piece.area.toNearestInt()));
}

//==============================================================================
std::vector<JamPanel::ChordChart::Piece> JamPanel::ChordChart::layoutPieces() const
{
    const auto& chords = owner.progression;
    const auto total = totalBeats (chords) + 4;   // with room for the add box
    const auto rows = juce::jmax (1, (total + beatsPerRow - 1) / beatsPerRow);
    const auto bounds = getLocalBounds().toFloat();
    const auto rowHeightPx = juce::jmin (72.0f, bounds.getHeight() / (float) rows);
    const auto beatWidth = bounds.getWidth() / (float) beatsPerRow;

    std::vector<Piece> pieces;
    int beat = 0;

    const auto place = [&] (int slot, int beats)
    {
        bool first = true;

        while (beats > 0)
        {
            const auto row = beat / beatsPerRow;
            const auto inRow = beat % beatsPerRow;
            const auto take = juce::jmin (beats, beatsPerRow - inRow);
            pieces.push_back ({ slot, { bounds.getX() + inRow * beatWidth, bounds.getY() + row * rowHeightPx,
                                        take * beatWidth, rowHeightPx }, first });
            first = false;
            beat += take;
            beats -= take;
        }
    };

    for (int i = 0; i < (int) chords.size(); ++i)
        place (i, chords[(size_t) i].beats);

    if (totalBeats (chords) + 4 <= maxProgressionBeats)
        place (-1, juce::jmin (4, beatsPerRow - beat % beatsPerRow));

    return pieces;
}

int JamPanel::ChordChart::slotAt (juce::Point<float> position) const
{
    for (const auto& piece : layoutPieces())
        if (piece.area.contains (position))
            return piece.slot;

    return -2;
}

void JamPanel::ChordChart::paint (juce::Graphics& g)
{
    const auto& chords = owner.progression;
    const auto chartKey = owner.key;

    for (const auto& piece : layoutPieces())
    {
        const auto box = piece.area.reduced (3.0f);

        if (piece.slot < 0)
        {
            g.setColour (juce::Colours::white.withAlpha (hoverSlot == -1 ? 0.5f : 0.25f));
            g.drawRoundedRectangle (box, 6.0f, 1.5f);
            g.setFont (juce::FontOptions (22.0f));
            g.drawText ("+", box, juce::Justification::centred);
            continue;
        }

        const auto& slot = chords[(size_t) piece.slot];
        const bool playing = piece.slot == playingSlot;
        // Sevenths are judged by their triad, so a blues I7 or IV7 counts as in the key.
        auto triad = slot.chord;

        if (triad.quality == Quality::dominant7 || triad.quality == Quality::major7)  triad.quality = Quality::major;
        if (triad.quality == Quality::minor7)                                          triad.quality = Quality::minor;
        if (triad.quality == Quality::halfDiminished7)                                 triad.quality = Quality::diminished;

        const bool fits = chordFitsKey (triad, chartKey.mode);

        g.setColour (playing ? Theme::accent.darker (0.2f) : piece.slot == hoverSlot ? Theme::raised.brighter (0.15f) : Theme::raised);
        g.fillRoundedRectangle (box, 6.0f);

        // Chords from outside the key get a coloured edge.
        if (! fits)
        {
            g.setColour (Theme::warning.withAlpha (0.7f));
            g.drawRoundedRectangle (box.reduced (0.5f), 6.0f, 1.5f);
        }

        // Beat ticks along the bottom, and how far through the chord the band is.
        const auto beatWidth = getWidth() / (float) beatsPerRow;
        const auto beatsHere = juce::roundToInt (piece.area.getWidth() / beatWidth);

        // On short rows the ticks would run into the numeral, so they go.
        for (int b = 0; b < (box.getHeight() >= 50.0f ? beatsHere : 0); ++b)
        {
            const auto tick = juce::Rectangle<float> (box.getX() + 8.0f + b * beatWidth, box.getBottom() - 8.0f, 4.0f, 4.0f);
            g.setColour (juce::Colours::white.withAlpha (0.25f));
            g.fillEllipse (tick);
        }

        if (playing && playingBeat >= 0.0)
        {
            const auto rowStart = piece.area.getX() / beatWidth;
            const auto rowOfPiece = (int) (piece.area.getY() / juce::jmax (1.0f, piece.area.getHeight()) + 0.5f);
            const auto beatInRow = playingBeat - rowOfPiece * beatsPerRow;

            if (beatInRow >= rowStart && beatInRow < rowStart + beatsHere)
            {
                const auto x = (float) (piece.area.getX() + (beatInRow - rowStart) * beatWidth);
                g.setColour (juce::Colours::white.withAlpha (0.8f));
                g.fillRect (juce::Rectangle<float> (x + 3.0f, box.getY() + 4.0f, 2.0f, box.getHeight() - 8.0f));
            }
        }

        auto text = box.reduced (10.0f, 6.0f);

        if (! piece.first)
        {
            g.setColour (juce::Colours::white.withAlpha (0.35f));
            g.setFont (juce::FontOptions (18.0f));
            g.drawText ("%", text, juce::Justification::centredLeft);
            continue;
        }

        const auto big = juce::jlimit (13.0f, 22.0f, box.getHeight() * 0.36f);
        g.setColour (juce::Colours::white);
        g.setFont (juce::FontOptions (big, juce::Font::bold));
        g.drawFittedText (chordName (slot.chord, chartKey), text.removeFromTop (big + 4.0f).toNearestInt(),
                          juce::Justification::topLeft, 1, 0.7f);

        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.setFont (juce::FontOptions (12.0f));
        g.drawFittedText (romanNumeral (slot.chord, chartKey.mode), text.toNearestInt(), juce::Justification::topLeft, 1, 0.7f);
    }
}

void JamPanel::ChordChart::mouseDown (const juce::MouseEvent& e)
{
    const auto slot = slotAt (e.position);

    if (slot == -1)
    {
        owner.addChord();
        return;
    }

    for (const auto& piece : layoutPieces())
        if (piece.slot == slot && piece.slot >= 0)
            return owner.showChordMenu (slot, localAreaToGlobal (piece.area.toNearestInt()));
}

void JamPanel::ChordChart::mouseMove (const juce::MouseEvent& e)
{
    const auto slot = slotAt (e.position);

    if (slot != hoverSlot)
    {
        hoverSlot = slot;
        repaint();
    }
}

void JamPanel::ChordChart::mouseExit (const juce::MouseEvent&)
{
    hoverSlot = -2;
    repaint();
}

//==============================================================================
void JamPanel::refreshTransport()
{
    const auto playing = track.isPlaying();
    playButton.setToggleState (playing, juce::dontSendNotification);
    playButton.setButtonText (playing ? "Stop" : "Play");
    playButton.setColour (juce::TextButton::buttonColourId, playing ? Theme::good.darker (0.3f) : Theme::accent.darker (0.3f));
    endButton.setEnabled (playing && track.isLooping() && track.getPlayingTag() != endingTag);
}

void JamPanel::refreshInfo()
{
    const auto& info = getStyleInfo (style);
    styleBox.setTooltip (info.description);

    juce::String text = "Scales to play:\n";

    for (const auto& scale : scalesForKey (key, info.bluesScales))
        text << scale.name << ": " << scale.notes << "\n";

    scales.setText (text.trimEnd(), juce::dontSendNotification);
}

void JamPanel::timerCallback()
{
    track.collectGarbage();
    refreshLooper();
    refreshRecorder();
    repaint (loopBarArea);
    layersView.repaint();

    const auto clicking = engine.getPractice().getMetronome().isRunning();

    if (clickButton.getToggleState() != clicking)
    {
        clickButton.setToggleState (clicking, juce::dontSendNotification);
        clickVolume.setEnabled (clicking);
    }

    const auto tempo = engine.getPractice().getMetronome().getBpm();

    if (! bpm.isMouseButtonDown() && ! juce::exactlyEqual (bpm.getValue(), tempo))
        bpm.setValue (tempo, juce::dontSendNotification);

    refreshTransport();

    // Which chord the band is on, from its place in the loop.
    const auto playing = track.isPlaying();
    const auto position = track.getPositionBeats();
    int slot = -1;

    // The section the band is on; the chart follows it when it moves on, unless
    // you were looking at another one.
    const auto playingSection = getPlayingSection();
    const auto tag = track.getPlayingTag();

    if (playing && tag != followedTag)
    {
        if (playingSection >= 0 && (followedTag - 1 == shownSection || followedTag <= 0))
            showSection (playingSection);

        if (playingSection == queuedSection)
            queuedSection = -1;

        followedTag = tag;
        refreshSectionTabs();
    }
    else if (! playing && followedTag != 0)
    {
        followedTag = 0;
        queuedSection = -1;
        refreshSectionTabs();
    }

    if (playing && position >= 0.0 && playingSection == shownSection)
    {
        int beat = 0;

        for (int i = 0; i < (int) progression.size(); ++i)
        {
            if (position < beat + progression[(size_t) i].beats)
            {
                slot = i;
                break;
            }

            beat += progression[(size_t) i].beats;
        }

        // The loop is padded to whole bars; the padding keeps the last chord.
        if (slot < 0 && ! progression.empty())
            slot = (int) progression.size() - 1;
    }

    chart.playingSlot = slot;
    chart.playingBeat = playing ? position : -1.0;
    chart.repaint();

    juce::String now;

    if (playing && position < 0.0)
    {
        now = "Count-in: " + juce::String ((int) std::floor (position) + JamTrack::countInBeats + 1);
    }
    else if (playing && tag == endingTag)
    {
        now = "Ending.";
    }
    else if (playing && playingSection != shownSection && playingSection >= 0)
    {
        now = "The band is playing " + sections[(size_t) playingSection].name + ". Click its tab to see it.";
    }
    else if (slot >= 0)
    {
        const auto& chord = progression[(size_t) slot].chord;
        const auto& next = progression[(size_t) ((slot + 1) % (int) progression.size())].chord;
        juce::StringArray notes;

        for (auto pc : chordPitchClasses (chord, key))
            notes.add (noteName (pc, keyUsesFlats (key)));

        now = "Now: " + chordName (chord, key) + "  (" + notes.joinIntoString (" ") + ")      Next: " + chordName (next, key);
    }
    else
    {
        now = keyName (key) + ", " + juce::String (totalBeats (progression) / 4.0, totalBeats (progression) % 4 == 0 ? 0 : 1)
              + " bars. Press Play to start the band.";
    }

    if (nowPlaying.getText() != now)
        nowPlaying.setText (now, juce::dontSendNotification);

    if (slot != shownSlot)
        shownSlot = slot;
}

//==============================================================================
jam::JamSetup JamPanel::captureSetup() const
{
    jam::JamSetup setup;
    setup.style = style;
    setup.key = key;

    for (int i = 0; i < (int) sections.size(); ++i)
        setup.sections.push_back ({ sections[(size_t) i].name, i == shownSection ? progression : sections[(size_t) i].slots });

    setup.bpm = engine.getPractice().getMetronome().getBpm();
    setup.countIn = countIn.getToggleState();
    setup.feel = track.getFeel();
    setup.tone = track.getTone();
    setup.masterDb = track.getMasterDb();

    if (const auto* loop = track.getBackingLoop())
    {
        setup.backingLoopPath = loop->file.getFullPathName();
        setup.backingLoopBars = loop->bars;
    }

    setup.backingLoopDb = track.getBackingLoopDb();
    setup.backingLoopOn = track.isBackingLoopOn();

    for (int i = 0; i < numInstruments; ++i)
    {
        setup.levelsDb[(size_t) i] = track.getLevelDb ((Instrument) i);
        setup.on[(size_t) i] = track.isOn ((Instrument) i);
    }

    return setup;
}

void JamPanel::applySetup (const jam::JamSetup& setup)
{
    auto& settings = engine.getSettings();

    style = setup.style;
    key = setup.key;
    sections.clear();

    for (const auto& section : setup.sections)
        sections.push_back ({ section.name, section.chords });

    shownSection = 0;
    progression = sections.front().slots;
    track.cancelQueued();
    queuedSection = -1;

    track.setBackingLoopDb (setup.backingLoopDb);
    track.setBackingLoopOn (setup.backingLoopOn);
    backingLoopLevel.setValue (setup.backingLoopDb, juce::dontSendNotification);
    backingLoopButton.setToggleState (setup.backingLoopOn, juce::dontSendNotification);
    settings.setValue (backingLoopDbKey, setup.backingLoopDb);
    settings.setValue (backingLoopOnKey, setup.backingLoopOn);

    if (setup.backingLoopPath.isEmpty())
        clearBackingLoop();
    else if (! useBackingLoop (juce::File (setup.backingLoopPath), setup.backingLoopBars, false, true))
    {
        clearBackingLoop();
        dialogs::showMessage ("Load jam", "This jam's loop is missing: " + setup.backingLoopPath);
    }

    refreshBackingLoop();
    setTempo (engine, setup.bpm);
    countIn.setToggleState (setup.countIn, juce::dontSendNotification);
    track.setFeel (setup.feel);
    track.setTone (setup.tone);
    jamtone::save (track, settings);
    settings.setValue (feelKey, setup.feel);
    showFeel();
    settings.setValue (countInKey, setup.countIn);

    track.setMasterDb (setup.masterDb);
    master.setValue (setup.masterDb, juce::dontSendNotification);
    settings.setValue (masterKey, setup.masterDb);

    for (int i = 0; i < numInstruments; ++i)
    {
        const auto instrument = (Instrument) i;
        track.setLevelDb (instrument, setup.levelsDb[(size_t) i]);
        track.setOn (instrument, setup.on[(size_t) i]);
        partLevels[(size_t) i].setValue (setup.levelsDb[(size_t) i], juce::dontSendNotification);
        partLevels[(size_t) i].setEnabled (setup.on[(size_t) i]);
        partButtons[(size_t) i].setToggleState (setup.on[(size_t) i], juce::dontSendNotification);
        settings.setValue (levelKey (i), setup.levelsDb[(size_t) i]);
        settings.setValue (onKey (i), setup.on[(size_t) i]);
    }

    styleBox.setSelectedId ((int) style + 1, juce::dontSendNotification);
    rootBox.setSelectedId (key.root + 1, juce::dontSendNotification);
    modeBox.setSelectedId (key.mode == Mode::minor ? 2 : 1, juce::dontSendNotification);
    settings.setValue (rootKey, key.root);
    rebuild();
}

void JamPanel::refreshJamsBox()
{
    jamsBox.clear (juce::dontSendNotification);
    const auto names = jam::JamSetup::listSaved();

    if (! names.contains (currentJam))
        currentJam.clear();

    for (int i = 0; i < names.size(); ++i)
    {
        jamsBox.addItem (names[i], i + 1);

        if (names[i] == currentJam)
            jamsBox.setSelectedId (i + 1, juce::dontSendNotification);
    }

    if (! names.isEmpty())
        jamsBox.addSeparator();

    jamsBox.addItem ("Save as a new jam...", saveJamAsId);
    jamsBox.addItem ("Delete this jam", deleteJamId);
    jamsBox.setItemEnabled (deleteJamId, currentJam.isNotEmpty());
    jamsBox.addItem ("Open the Jams folder", openJamsFolderId);

    if (currentJam.isEmpty())
        jamsBox.setText ("Unsaved jam", juce::dontSendNotification);

    engine.getSettings().setValue (currentJamKey, currentJam);
}

void JamPanel::chooseJam()
{
    const auto id = jamsBox.getSelectedId();

    if (id == saveJamAsId)
    {
        refreshJamsBox();
        saveJamAs();
        return;
    }

    if (id == openJamsFolderId)
    {
        refreshJamsBox();
        const auto folder = jam::JamSetup::getFolder();
        folder.createDirectory();
        folder.startAsProcess();
        return;
    }

    if (id == deleteJamId)
    {
        refreshJamsBox();

        if (currentJam.isEmpty())
            return;

        juce::Component::SafePointer<JamPanel> safe (this);
        const auto name = currentJam;
        dialogs::confirm ("Delete jam", "Delete the saved jam \"" + name + "\"? The jam playing now is not changed.", "Delete",
                          [safe, name]
                          {
                              jam::JamSetup::fileFor (name).deleteFile();

                              if (safe != nullptr)
                              {
                                  safe->currentJam.clear();
                                  safe->refreshJamsBox();
                              }
                          });
        return;
    }

    const auto name = jamsBox.getText();
    jam::JamSetup setup;

    if (jam::JamSetup::fromJson (jam::JamSetup::fileFor (name).loadFileAsString(), setup))
    {
        currentJam = name;
        applySetup (setup);
    }
    else
    {
        dialogs::showMessage ("Load jam", "\"" + name + "\" could not be read.");
    }

    refreshJamsBox();
}

void JamPanel::saveJam (const juce::String& name)
{
    const auto clean = jam::JamSetup::cleanName (name);

    if (clean.isEmpty())
        return;

    const auto file = jam::JamSetup::fileFor (clean);
    file.getParentDirectory().createDirectory();

    if (! file.replaceWithText (captureSetup().toJson()))
    {
        dialogs::showMessage ("Save jam", "Could not save to " + file.getFullPathName() + ".");
        return;
    }

    currentJam = clean;
    refreshJamsBox();
}

void JamPanel::saveJamAs()
{
    juce::Component::SafePointer<JamPanel> safe (this);
    const auto suggestion = currentJam.isNotEmpty() ? currentJam
                                                    : getStyleInfo (style).name + " in " + keyName (key);

    dialogs::askForText ("Save jam", "A name for this jam:", suggestion, [safe] (juce::String name)
    {
        if (safe == nullptr || jam::JamSetup::cleanName (name).isEmpty())
            return;

        const auto existing = jam::JamSetup::fileFor (name);

        if (existing.existsAsFile() && jam::JamSetup::cleanName (name) != safe->currentJam)
        {
            dialogs::confirm ("Save jam", "There is already a jam called \"" + jam::JamSetup::cleanName (name) + "\". Replace it?",
                              "Replace", [safe, name] { if (safe != nullptr) safe->saveJam (name); });
            return;
        }

        safe->saveJam (name);
    });
}

//==============================================================================
void JamPanel::refreshSectionTabs()
{
    // Tabs are made again only when the number of sections changes.
    while (sectionTabs.size() > (int) sections.size())
        sectionTabs.removeLast();

    while (sectionTabs.size() < (int) sections.size())
    {
        const auto index = sectionTabs.size();
        auto* tab = new SectionTab();
        sectionTabs.add (tab);
        tab->setColour (juce::TextButton::buttonOnColourId, Theme::accent.darker (0.2f));
        tab->onClick = [this, index] { pickSection (index); };
        tab->onRightClick = [this, index] { showSectionMenu (index); };
        tab->setTooltip ("Click to see and edit this section's chords; while the band plays, it plays this "
                         "section next. Right-click to rename or delete it.");
        addAndMakeVisible (tab);
    }

    const auto playingSection = getPlayingSection();

    for (int i = 0; i < sectionTabs.size(); ++i)
    {
        auto* tab = sectionTabs[i];
        auto text = sections[(size_t) i].name;

        if (i == playingSection)
            text = juce::String::fromUTF8 ("\xe2\x96\xb6 ") + text;   // a play triangle
        else if (i == queuedSection)
            text << " (next)";

        tab->setButtonText (text);
        tab->setToggleState (i == shownSection, juce::dontSendNotification);
        tab->setColour (juce::TextButton::buttonColourId, i == queuedSection ? Theme::warning.darker (0.6f) : Theme::raised);
    }

    addSectionButton.setEnabled ((int) sections.size() < maxSections);
    endButton.setEnabled (track.isPlaying() && track.isLooping());
    resized();
}

void JamPanel::showSection (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) sections.size()))
        return;

    sections[(size_t) shownSection].slots = progression;
    shownSection = index;
    progression = sections[(size_t) index].slots;
    refreshProgressionBox();
    refreshSectionTabs();
    chart.repaint();
}

void JamPanel::pickSection (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) sections.size()))
        return;

    const auto playingSection = getPlayingSection();
    showSection (index);

    if (! track.isPlaying())
    {
        rebuild();
        return;
    }

    // While playing: line up this section to come in at the end of the loop, or
    // take back the one lined up by picking the section that is playing.
    if (index == playingSection)
    {
        track.cancelQueued();
        queuedSection = -1;
    }
    else
    {
        queuedSection = index;
        track.queueArrangement (arrangementFor (index), false);
    }

    followedTag = track.getPlayingTag();
    saveProgression();
    refreshSectionTabs();
}

void JamPanel::addSection()
{
    if ((int) sections.size() >= maxSections)
        return;

    // The next name not used yet.
    juce::String name;

    for (const auto& candidate : sectionNames)
    {
        bool used = false;

        for (const auto& section : sections)
            used = used || section.name == candidate;

        if (! used)
        {
            name = candidate;
            break;
        }
    }

    if (name.isEmpty())
        name = "Part " + juce::String (sections.size() + 1);

    sections[(size_t) shownSection].slots = progression;
    sections.push_back ({ name, progression });
    showSection ((int) sections.size() - 1);

    if (! track.isPlaying())
        rebuild();
    else
        saveProgression();
}

void JamPanel::showSectionMenu (int index)
{
    juce::PopupMenu menu;
    menu.addSectionHeader (sections[(size_t) index].name);
    menu.addItem (1, "Rename...");
    menu.addItem (2, "Move left", index > 0);
    menu.addItem (3, "Move right", index < (int) sections.size() - 1);
    menu.addItem (4, "Delete", sections.size() > 1 && index != getPlayingSection());

    juce::Component::SafePointer<JamPanel> safe (this);
    auto* tab = sectionTabs[index];

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (tab), [safe, index] (int result)
    {
        if (safe == nullptr || ! juce::isPositiveAndBelow (index, (int) safe->sections.size()))
            return;

        auto& self = *safe;
        self.sections[(size_t) self.shownSection].slots = self.progression;

        if (result == 1)
        {
            dialogs::askForText ("Rename section", "A name for this section:", self.sections[(size_t) index].name,
                                 [safe, index] (juce::String text)
                                 {
                                     text = text.trim().substring (0, 24);

                                     if (safe != nullptr && text.isNotEmpty() && juce::isPositiveAndBelow (index, (int) safe->sections.size()))
                                     {
                                         safe->sections[(size_t) index].name = text;
                                         safe->saveProgression();
                                         safe->refreshSectionTabs();
                                     }
                                 });
            return;
        }

        if (result == 2 || result == 3)
        {
            // Moving a section can't be done while the band plays one by number, so line-ups are dropped.
            const auto other = result == 2 ? index - 1 : index + 1;
            std::swap (self.sections[(size_t) index], self.sections[(size_t) other]);

            if (self.shownSection == index)       self.shownSection = other;
            else if (self.shownSection == other)  self.shownSection = index;

            self.progression = self.sections[(size_t) self.shownSection].slots;
            self.track.cancelQueued();
            self.queuedSection = -1;
            self.rebuild();
            return;
        }

        if (result == 4 && self.sections.size() > 1)
        {
            self.sections.erase (self.sections.begin() + index);
            self.track.cancelQueued();
            self.queuedSection = -1;
            self.shownSection = juce::jlimit (0, (int) self.sections.size() - 1, self.shownSection > index ? self.shownSection - 1 : self.shownSection);
            self.progression = self.sections[(size_t) self.shownSection].slots;
            self.refreshProgressionBox();
            self.rebuild();
        }
    });
}

void JamPanel::endSong()
{
    if (! track.isPlaying() || ! track.isLooping())
        return;

    auto ending = arrangeEnding (key, style, { 0, key.mode == Mode::minor ? Quality::minor : Quality::major });
    ending.tag = endingTag;
    track.queueArrangement (std::move (ending), true);
    queuedSection = -1;
    refreshSectionTabs();
}

//==============================================================================
void JamPanel::resized()
{
    auto content = getContentArea();

    // Saved jams sit on the panel's title row, at the right.
    {
        auto titleRow = getLocalBounds().reduced (14).removeFromTop (28).withTrimmedTop (2);
        saveJamButton.setBounds (titleRow.removeFromRight (64));
        titleRow.removeFromRight (6);
        jamsBox.setBounds (titleRow.removeFromRight (juce::jmin (260, titleRow.getWidth() / 3)));

        // Band or Backing tracks, after the panel's title.
        auto views = getLocalBounds().reduced (14).removeFromTop (28).withTrimmedTop (2).withTrimmedLeft (130);
        bandViewButton.setBounds (views.removeFromLeft (70));
        views.removeFromLeft (4);
        tracksViewButton.setBounds (views.removeFromLeft (130));
    }

    if (showingTracks)
    {
        layoutTracks();
        return;
    }

    const auto sideWidth = (content.getWidth() - 2 * 16) * 26 / 100;

    setupArea = content.removeFromLeft (sideWidth);
    content.removeFromLeft (16);

    // The metronome has its own small box under the band setup.
    metronomeArea = setupArea.removeFromBottom (104);
    setupArea.removeFromBottom (12);
    mixArea = content.removeFromRight (sideWidth);
    content.removeFromRight (16);

    // The loops sit right under the chords, so layers are easy to add and drop
    // while looking at the progression.
    loopArea = content.removeFromBottom (juce::jlimit (200, 330, content.getHeight() * 45 / 100));
    content.removeFromBottom (12);
    chartArea = content;

    const auto inner = [] (juce::Rectangle<int> column) { return column.reduced (12).withTrimmedTop (22); };

    // Metronome: on/off and level, then the bar settings.
    {
        auto area = inner (metronomeArea);
        auto row = area.removeFromTop (rowHeight - 4);
        clickButton.setBounds (row.removeFromLeft (54));
        row.removeFromLeft (4);
        clickVolume.setBounds (row);
        area.removeFromTop (6);
        auto beatsRow = area.removeFromTop (rowHeight - 4);
        accent.setBounds (beatsRow.removeFromRight (juce::jmin (96, beatsRow.getWidth() / 2)));
        beatsRow.removeFromRight (gap);
        beatsPerBar.setBounds (beatsRow);
    }

    // Setup
    {
        auto area = inner (setupArea);
        auto row = area.removeFromTop (bigRowHeight);
        tapButton.setBounds (row.removeFromRight (row.getWidth() / 3));
        row.removeFromRight (gap);
        playButton.setBounds (row);
        area.removeFromTop (gap);
        bpm.setBounds (area.removeFromTop (rowHeight));
        area.removeFromTop (4);
        {
            auto countRow = area.removeFromTop (rowHeight - 4);
            feelBox.setBounds (countRow.removeFromRight (juce::jmax (90, countRow.getWidth() / 2)).withSizeKeepingCentre (juce::jmax (90, countRow.getWidth() / 2), rowHeight - 4));
            countIn.setBounds (countRow);
        }
        area.removeFromTop (gap);

        // Each choice has its caption above it, so the boxes get the full width.
        const auto labelled = [&] (juce::Label& label, juce::Component& box, juce::Component* second)
        {
            label.setBounds (area.removeFromTop (18));
            auto line = area.removeFromTop (rowHeight - 2);

            if (second != nullptr)
            {
                const auto half = (line.getWidth() - gap) / 2;
                box.setBounds (line.removeFromLeft (half));
                line.removeFromLeft (gap);
                second->setBounds (line);
            }
            else
            {
                box.setBounds (line);
            }

            area.removeFromTop (gap);
        };

        labelled (styleLabel, styleBox, nullptr);
        labelled (keyLabel, rootBox, &modeBox);
        labelled (progressionLabel, progressionBox, nullptr);
        area.removeFromTop (4);

        // The scales to play over the key, under the setup, in smaller type when space is short.
        scales.setBounds (area);
        scales.setFont (juce::FontOptions (area.getHeight() < 110 || area.getWidth() < 200 ? 11.5f : 13.0f));
    }

    // Chords, with the section tabs above them.
    {
        auto area = inner (chartArea);
        auto tabs = area.removeFromTop (26);
        endButton.setBounds (tabs.removeFromRight (54));
        tabs.removeFromRight (gap);

        // Tabs share the row, up to a limit each, with the + after them.
        {
            auto row = tabs;
            const auto count = sectionTabs.size();
            const auto room = row.getWidth() - 26 - 4;
            const auto each = count > 0 ? juce::jmin (110, (room - (count - 1) * 4) / count) : 0;

            for (auto* tab : sectionTabs)
            {
                tab->setBounds (row.removeFromLeft (each));
                row.removeFromLeft (4);
            }

            addSectionButton.setBounds (row.removeFromLeft (26));
        }

        area.removeFromTop (6);
        nowPlaying.setBounds (area.removeFromBottom (22));
        area.removeFromBottom (4);
        chart.setBounds (area);
    }

    // Mix, with take recording at the bottom, and the band's tone by its title.
    {
        bandToneButton.setBounds (mixArea.reduced (12).removeFromTop (20).removeFromRight (84).translated (0, -3));
        auto area = inner (mixArea);
        auto soundRow = area.removeFromTop (rowHeight - 2);
        soundLabel.setBounds (soundRow.removeFromLeft (48));
        soundBox.setBounds (soundRow);
        area.removeFromTop (gap);

        for (int i = 0; i < numInstruments; ++i)
        {
            auto toggleRow = area.removeFromTop (rowHeight - 6);
            toneButtons[(size_t) i].setBounds (toggleRow.removeFromRight (46).reduced (0, 1));
            partButtons[(size_t) i].setBounds (toggleRow);
            partLevels[(size_t) i].setBounds (area.removeFromTop (rowHeight - 6));
            area.removeFromTop (2);
        }

        area.removeFromTop (4);
        const auto levelRow = [&] (juce::Label& label, juce::Slider& slider)
        {
            auto row = area.removeFromTop (rowHeight - 4);
            label.setBounds (row.removeFromLeft (48));
            slider.setBounds (row);
            area.removeFromTop (2);
        };

        levelRow (masterLabel, master);
        levelRow (loopLevelLabel, loopLevel);
        area.removeFromTop (gap - 2);

        // The player's own backing loop.
        backingLoopButton.setBounds (area.removeFromTop (rowHeight - 6));
        backingLoopLevel.setBounds (area.removeFromTop (rowHeight - 6));
        area.removeFromTop (2);
        auto fileRow = area.removeFromTop (24);

        if (removeBackingLoop.isVisible())
        {
            removeBackingLoop.setBounds (fileRow.removeFromRight (20));
            fileRow.removeFromRight (3);
            backingLoopBars.setBounds (fileRow.removeFromRight (66));
            fileRow.removeFromRight (3);
        }

        backingLoopFile.setBounds (fileRow);

        // Take recording at the bottom.
        auto folderRow = area.removeFromBottom (24);
        openFolderButton.setBounds (folderRow);
        area.removeFromBottom (4);
        recordArea = area.removeFromBottom (30);
        auto record = recordArea;
        recordTime.setBounds (record.removeFromRight (58));
        record.removeFromRight (4);
        recordButton.setBounds (record);
    }

    layoutLoopStrip();
}

void JamPanel::layoutTracks()
{
    // Everything that belongs to the band is put out of sight.
    {
        std::vector<juce::Component*> keep { &bandViewButton, &tracksViewButton, &loopButton, &overdubButton, &stopLoopButton,
                                             &undoLoopButton, &clearLoopButton, &loopStatus, &layersView, &loopLevelLabel,
                                             &loopLevel, &recordButton, &recordTime, &openFolderButton };

        for (auto* child : getChildren())
            if (std::find (keep.begin(), keep.end(), child) == keep.end())
                child->setBounds ({});
    }

    auto content = getContentArea();
    const auto sideWidth = (content.getWidth() - 2 * 16) * 26 / 100;

    libraryArea = content.removeFromLeft (sideWidth);
    content.removeFromLeft (16);
    mixArea = content.removeFromRight (sideWidth);
    content.removeFromRight (16);
    loopArea = content.removeFromBottom (juce::jlimit (180, 300, content.getHeight() * 40 / 100));
    content.removeFromBottom (12);
    playerArea = content;

    const auto inner = [] (juce::Rectangle<int> column) { return column.reduced (12).withTrimmedTop (22); };

    auto mix = inner (mixArea);
    auto trackMix = mix.removeFromTop (180);
    tracksView->layout (inner (libraryArea), inner (playerArea), trackMix);

    {
        auto row = mix.removeFromTop (rowHeight - 4);
        loopLevelLabel.setBounds (row.removeFromLeft (48));
        loopLevel.setBounds (row);
    }

    auto folderRow = mix.removeFromBottom (24);
    openFolderButton.setBounds (folderRow);
    mix.removeFromBottom (4);
    recordArea = mix.removeFromBottom (30);
    auto record = recordArea;
    recordTime.setBounds (record.removeFromRight (58));
    record.removeFromRight (4);
    recordButton.setBounds (record);

    layoutLoopStrip();
}

void JamPanel::layoutLoopStrip()
{
    auto area = loopArea.reduced (12).withTrimmedTop (22);

    auto top = area.removeFromTop (30);
    // Record loop and Overdub have the longest words, so they get a little more room.
    const auto unit = (float) (top.getWidth() - 4 * gap) / 5.0f;
    const std::array<std::pair<juce::Button*, float>, 5> buttons { { { &loopButton, 1.25f }, { &overdubButton, 1.15f },
                                                                   { &stopLoopButton, 0.87f }, { &undoLoopButton, 0.87f },
                                                                   { &clearLoopButton, 0.86f } } };

    for (const auto& [button, weight] : buttons)
    {
        button->setBounds (button == &clearLoopButton ? top : top.removeFromLeft (juce::roundToInt (unit * weight)));
        top.removeFromLeft (gap);
    }

    if (showingTracks)
    {
        // No bars to lock to with a backing track.
        lockLoop.setBounds ({});
        loopBars.setBounds ({});
    }
    else
    {
        area.removeFromTop (6);
        auto settings = area.removeFromTop (26);
        lockLoop.setBounds (settings.removeFromLeft (120));
        settings.removeFromLeft (gap);
        loopBars.setBounds (settings.removeFromLeft (juce::jmin (170, settings.getWidth() / 2)));
    }

    area.removeFromTop (4);
    auto status = area.removeFromTop (22);
    loopBarArea = juce::Rectangle<int> (status.getX(), status.getCentreY() - 3, juce::jmin (90, status.getWidth() / 4), 6);
    status.removeFromLeft (loopBarArea.getWidth() + gap);
    loopStatus.setBounds (status);

    area.removeFromTop (6);
    layersView.setBounds (area);
}

void JamPanel::paint (juce::Graphics& g)
{
    TonePanel::paint (g);

    // How far through the loop it is.
    {
        auto& looper = engine.getPractice().getLooper();
        const auto state = looper.getState();
        g.setColour (Theme::sunken);
        g.fillRoundedRectangle (loopBarArea.toFloat(), 3.0f);

        float fraction = 0.0f;
        auto colour = Theme::good;

        if (state == Looper::State::recording)
        {
            fraction = (float) looper.getLength() / (float) juce::jmax (1, looper.getCapacity());
            colour = Theme::danger;
        }
        else if (looper.getLength() > 0 && state != Looper::State::empty)
        {
            fraction = (float) looper.getPosition() / (float) looper.getLength();
            colour = state == Looper::State::overdubbing ? Theme::warning
                   : state == Looper::State::stopped     ? Theme::raised
                                                         : Theme::good;
        }

        if (fraction > 0.0f)
        {
            g.setColour (colour);
            g.fillRoundedRectangle (loopBarArea.toFloat().withWidth ((float) loopBarArea.getWidth() * juce::jlimit (0.0f, 1.0f, fraction)), 3.0f);
        }
    }

    const std::vector<std::pair<juce::Rectangle<int>, const char*>> boxes
        = showingTracks ? std::vector<std::pair<juce::Rectangle<int>, const char*>> {
                              { libraryArea, "LIBRARY" }, { playerArea, "PLAYER" }, { mixArea, "MIX" }, { loopArea, "LOOPS" } }
                        : std::vector<std::pair<juce::Rectangle<int>, const char*>> {
                              { setupArea, "BAND" }, { metronomeArea, "METRONOME" }, { chartArea, "CHORDS" },
                              { mixArea, "MIX" }, { loopArea, "LOOPS" } };

    for (const auto& [column, heading] : boxes)
    {
        g.setColour (Theme::sunken.withAlpha (0.6f));
        g.fillRoundedRectangle (column.toFloat(), 6.0f);

        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        g.drawText (heading, column.reduced (12, 8).removeFromTop (16), juce::Justification::centredLeft);
    }
}

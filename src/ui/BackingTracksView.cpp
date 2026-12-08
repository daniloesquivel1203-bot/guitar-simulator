#include "BackingTracksView.h"

#include "Dialogs.h"
#include "Theme.h"

#include <algorithm>

namespace
{
const char* const trackFileKey = "jam.trackFile";
const char* const trackLevelKey = "jam.trackLevelDb";
const char* const trackMemoryKey = "jam.trackMemory";
constexpr float defaultLevelDb = -8.0f;
constexpr int gap = 8;

void styleCaption (juce::Label& label)
{
    label.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    label.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.7f));
}

void styleNote (juce::Label& label)
{
    label.setFont (juce::FontOptions (12.5f));
    label.setJustificationType (juce::Justification::topLeft);
    label.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.6f));
}
}

//==============================================================================
/** The tracks in the library folder, with a search box and buttons to import,
    open the folder and use a track as the band's loop. Files dropped on it are
    imported. */
class BackingTracksView::Library final : public juce::Component,
                                         public juce::FileDragAndDropTarget,
                                         private juce::ListBoxModel,
                                         private juce::Timer
{
public:
    explicit Library (BackingTracksView& ownerToUse) : owner (ownerToUse)
    {
        search.setTextToShowWhenEmpty ("Search", juce::Colours::white.withAlpha (0.4f));
        search.onTextChange = [this] { refilter(); };
        addAndMakeVisible (search);

        list.setModel (this);
        list.setRowHeight (36);
        list.setColour (juce::ListBox::backgroundColourId, Theme::sunken);
        list.setOutlineThickness (0);
        addAndMakeVisible (list);

        importButton.setTooltip ("Copy MP3, WAV, FLAC, Ogg or AIFF files from anywhere into your library. "
                                 "You can also drop files on the list.");
        importButton.onClick = [this] { owner.chooseFilesToImport(); };
        addAndMakeVisible (importButton);

        folderButton.setTooltip ("Opens the library folder (Documents\\Guitar Simulator\\Backing Tracks). Files you put "
                                 "there yourself, in sub-folders too, show up here.");
        folderButton.onClick = [this]
        {
            owner.libraryFolder.createDirectory();
            owner.libraryFolder.startAsProcess();
        };
        addAndMakeVisible (folderButton);

        useAsLoopButton.setTooltip ("Use the picked track as the band's backing loop (My loop, in the Band view), "
                                    "for a drum loop or a short groove that should repeat with the chords.");
        useAsLoopButton.onClick = [this]
        {
            if (const auto* entry = selectedEntry(); entry != nullptr && owner.onUseAsLoop != nullptr)
                owner.onUseAsLoop (entry->file);
        };
        addAndMakeVisible (useAsLoopButton);

        rescan();
        startTimer (3000);
    }

    ~Library() override
    {
        alive->store (false);
        durationsPool.removeAllJobs (true, 4000);
    }

    void setCurrent (const juce::File& file)
    {
        current = file;
        list.repaint();
    }

    void rescan()
    {
        auto fresh = backing::scanLibrary (owner.libraryFolder);
        const auto same = fresh.size() == all.size()
                          && std::equal (fresh.begin(), fresh.end(), all.begin(),
                                         [] (const auto& a, const auto& b) { return a.file == b.file; });

        if (same)
            return;

        all = std::move (fresh);
        refilter();
        findDurations();
    }

    void resized() override
    {
        auto area = getLocalBounds();
        search.setBounds (area.removeFromTop (26));
        area.removeFromTop (6);
        auto buttons = area.removeFromBottom (24);
        useAsLoopButton.setBounds (buttons);
        area.removeFromBottom (4);
        auto row = area.removeFromBottom (26);
        folderButton.setBounds (row.removeFromRight ((row.getWidth() - gap) / 2));
        row.removeFromRight (gap);
        importButton.setBounds (row);
        area.removeFromBottom (6);
        list.setBounds (area);
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        if (dropHover)
        {
            g.setColour (Theme::accent);
            g.drawRoundedRectangle (list.getBounds().toFloat().reduced (1.0f), 4.0f, 2.0f);
        }

        if (shown.empty())
        {
            g.setColour (juce::Colours::white.withAlpha (0.5f));
            g.setFont (juce::FontOptions (13.0f));
            const auto text = all.empty() ? juce::String ("No tracks yet.\n\nClick Import, or drop MP3 or WAV files here. "
                                                          "They are copied into Documents\\Guitar Simulator\\Backing Tracks.")
                                          : juce::String ("No tracks match the search.");
            g.drawFittedText (text, list.getBounds().reduced (12), juce::Justification::centred, 8);
        }
    }

    // Dropping files imports them.
    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        for (const auto& f : files)
            if (backing::isAudioFile (juce::File (f)))
                return true;

        return false;
    }

    void fileDragEnter (const juce::StringArray&, int, int) override   { dropHover = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override              { dropHover = false; repaint(); }

    void filesDropped (const juce::StringArray& files, int, int) override
    {
        dropHover = false;
        repaint();
        juce::Array<juce::File> dropped;

        for (const auto& f : files)
            dropped.add (juce::File (f));

        owner.importFiles (dropped, false);
    }

    void select (const juce::File& file)
    {
        for (size_t i = 0; i < shown.size(); ++i)
            if (all[shown[i]].file == file)
            {
                list.selectRow ((int) i);
                list.scrollToEnsureRowIsOnscreen ((int) i);
            }
    }

private:
    int getNumRows() override   { return (int) shown.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (row < 0 || row >= (int) shown.size())
            return;

        const auto& entry = all[shown[(size_t) row]];
        const bool isCurrent = entry.file == current;
        auto area = juce::Rectangle<int> (0, 0, width, height).reduced (8, 3);

        if (selected)
        {
            g.setColour (Theme::raised);
            g.fillRoundedRectangle (juce::Rectangle<float> (2.0f, 1.0f, (float) width - 4.0f, (float) height - 2.0f), 4.0f);
        }

        if (isCurrent)
        {
            g.setColour (owner.player.isPlaying() ? Theme::good : Theme::accent);
            g.fillRoundedRectangle (juce::Rectangle<float> (2.0f, 6.0f, 3.0f, (float) height - 12.0f), 1.5f);
        }

        const auto duration = durations.find (entry.file.getFullPathName());
        const auto time = duration != durations.end() && duration->second > 0.0 ? backing::formatTime (duration->second) : juce::String();

        g.setColour (juce::Colours::white.withAlpha (isCurrent ? 1.0f : 0.88f));
        g.setFont (juce::FontOptions (13.5f, isCurrent ? juce::Font::bold : juce::Font::plain));
        auto top = area.removeFromTop (area.getHeight() / 2 + 2);
        g.drawText (time, top.removeFromRight (48), juce::Justification::centredRight);
        g.drawText (entry.name, top, juce::Justification::centredLeft, true);

        g.setColour (juce::Colours::white.withAlpha (0.45f));
        g.setFont (juce::FontOptions (11.5f));
        const auto type = entry.file.getFileExtension().substring (1).toUpperCase();
        const auto detail = entry.folder.isNotEmpty() ? entry.folder + juce::String::fromUTF8 ("  \xc2\xb7  ") + type : type;
        g.drawText (detail, area, juce::Justification::centredLeft, true);
    }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override
    {
        if (row >= 0 && row < (int) shown.size())
            owner.load (all[shown[(size_t) row]].file, true);
    }

    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        if (row < 0 || row >= (int) shown.size())
            return;

        const auto file = all[shown[(size_t) row]].file;

        if (! e.mods.isPopupMenu())
        {
            // One click picks the track for the player, unless it is already there.
            if (file != current)
                owner.load (file, false);

            return;
        }

        juce::PopupMenu menu;
        menu.addItem (1, "Play");
        menu.addItem (2, "Use as My loop");
        menu.addItem (3, "Show in folder");
        menu.addSeparator();
        menu.addItem (4, "Move to Recycle Bin");
        menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition(),
                            [safe = juce::Component::SafePointer<Library> (this), file] (int result)
                            {
                                if (safe == nullptr)
                                    return;

                                if (result == 1)
                                    safe->owner.load (file, true);
                                else if (result == 2 && safe->owner.onUseAsLoop != nullptr)
                                    safe->owner.onUseAsLoop (file);
                                else if (result == 3)
                                    file.revealToUser();
                                else if (result == 4)
                                    dialogs::confirm ("Move to Recycle Bin", "Move \"" + file.getFileName() + "\" out of the library and into the Recycle Bin?",
                                                      "Move", [safe, file]
                                                      {
                                                          const auto playing = safe != nullptr ? safe->owner.player.getTrack() : nullptr;

                                                          if (safe != nullptr && (playing == nullptr || file != playing->file))
                                                          {
                                                              file.moveToTrash();
                                                              safe->rescan();
                                                          }
                                                          else if (safe != nullptr)
                                                          {
                                                              dialogs::showMessage ("Track in use", "Pick another track first, then move this one.");
                                                          }
                                                      });
                            });
    }

    const backing::LibraryEntry* selectedEntry() const
    {
        const auto row = list.getSelectedRow();
        return row >= 0 && row < (int) shown.size() ? &all[shown[(size_t) row]] : nullptr;
    }

    void refilter()
    {
        const auto selected = selectedEntry() != nullptr ? selectedEntry()->file : current;
        const auto words = juce::StringArray::fromTokens (search.getText(), " ", "");
        shown.clear();

        for (size_t i = 0; i < all.size(); ++i)
        {
            const auto text = all[i].folder + " " + all[i].name;
            bool match = true;

            for (const auto& word : words)
                match = match && text.containsIgnoreCase (word);

            if (match)
                shown.push_back (i);
        }

        list.updateContent();
        list.deselectAllRows();
        select (selected);
        repaint();
    }

    void findDurations()
    {
        juce::Array<juce::File> missing;

        for (const auto& entry : all)
            if (durations.find (entry.file.getFullPathName()) == durations.end())
                missing.add (entry.file);

        if (missing.isEmpty())
            return;

        durationsPool.addJob ([missing, alive = alive, safe = juce::Component::SafePointer<Library> (this)]
        {
            for (const auto& file : missing)
            {
                if (! alive->load())
                    return;

                const auto seconds = backing::readLengthSeconds (file);
                juce::MessageManager::callAsync ([safe, path = file.getFullPathName(), seconds]
                {
                    if (safe != nullptr)
                    {
                        safe->durations[path] = seconds;
                        safe->list.repaint();
                    }
                });
            }
        });
    }

    void timerCallback() override
    {
        if (isShowing())
            rescan();
    }

    BackingTracksView& owner;
    juce::TextEditor search;
    juce::ListBox list;
    juce::TextButton importButton { "Import..." }, folderButton { "Open folder" }, useAsLoopButton { "Use as My loop" };
    std::vector<backing::LibraryEntry> all;
    std::vector<size_t> shown;
    std::map<juce::String, double> durations;
    juce::File current;
    bool dropHover = false;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    juce::ThreadPool durationsPool { juce::ThreadPoolOptions{}.withThreadName ("Track lengths").withNumberOfThreads (1) };
};

//==============================================================================
/** The track's waveform: click to jump there, drag across to loop that part. */
class BackingTracksView::Waveform final : public juce::Component,
                                          public juce::SettableTooltipClient
{
public:
    explicit Waveform (BackingTracksView& ownerToUse) : owner (ownerToUse)
    {
        setTooltip ("Click to jump there. Drag across a part to loop it.");
        setMouseCursor (juce::MouseCursor::IBeamCursor);
    }

    void paint (juce::Graphics& g) override
    {
        auto bounds = getLocalBounds().toFloat();
        g.setColour (Theme::sunken);
        g.fillRoundedRectangle (bounds, 5.0f);

        const auto track = owner.player.getTrack();

        if (track == nullptr)
        {
            g.setColour (juce::Colours::white.withAlpha (0.45f));
            g.setFont (juce::FontOptions (13.0f));
            g.drawText (owner.loading != juce::File() ? "Loading " + owner.loading.getFileNameWithoutExtension() + "..."
                                                       : juce::String ("Pick a track from the library."),
                        getLocalBounds(), juce::Justification::centred);
            return;
        }

        const auto length = track->getSeconds();
        const auto toX = [&] (double seconds) { return bounds.getX() + (float) (seconds / length) * bounds.getWidth(); };

        // The loop, shaded behind the waveform.
        const auto [loopFrom, loopTo] = dragging ? std::pair { juce::jmin (dragFrom, dragTo), juce::jmax (dragFrom, dragTo) }
                                                 : std::pair { owner.player.getLoopStart(), owner.player.getLoopEnd() };

        if (loopTo > loopFrom)
        {
            const bool on = owner.player.isLoopOn() || dragging;
            g.setColour (Theme::warning.withAlpha (on ? 0.22f : 0.08f));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (toX (loopFrom), bounds.getY(), toX (loopTo), bounds.getBottom()));
            g.setColour (Theme::warning.withAlpha (on ? 0.9f : 0.4f));
            g.fillRect (toX (loopFrom) - 1.0f, bounds.getY(), 2.0f, bounds.getHeight());
            g.fillRect (toX (loopTo) - 1.0f, bounds.getY(), 2.0f, bounds.getHeight());
            g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
            g.drawText ("A", juce::Rectangle<float> (toX (loopFrom) + 3.0f, bounds.getY() + 2.0f, 14.0f, 14.0f), juce::Justification::centredLeft);
            g.drawText ("B", juce::Rectangle<float> (toX (loopTo) - 15.0f, bounds.getY() + 2.0f, 12.0f, 14.0f), juce::Justification::centredRight);
        }

        // Bars for the peaks, the part already played brighter.
        const auto position = owner.player.getPositionSeconds();
        const auto playedX = toX (position);
        const auto columns = juce::jmax (1, (int) bounds.getWidth() / 2);
        const auto centre = bounds.getCentreY();
        const auto half = bounds.getHeight() * 0.45f;
        const auto& peaks = track->peaks;

        if (peaks.empty())
            return;

        const auto loudest = juce::jmax (0.05f, *std::max_element (peaks.begin(), peaks.end()));

        for (int c = 0; c < columns; ++c)
        {
            const auto from = (size_t) ((juce::int64) peaks.size() * c / columns);
            const auto to = juce::jmax (from + 1, (size_t) ((juce::int64) peaks.size() * (c + 1) / columns));
            float peak = 0.0f;

            for (auto p = from; p < juce::jmin (to, peaks.size()); ++p)
                peak = juce::jmax (peak, peaks[p]);

            const auto x = bounds.getX() + (float) c * bounds.getWidth() / (float) columns;
            const auto h = juce::jmax (1.0f, juce::jmin (1.0f, peak / loudest) * half);
            g.setColour (x < playedX ? Theme::accent : juce::Colours::white.withAlpha (0.35f));
            g.fillRect (x, centre - h, 1.2f, 2.0f * h);
        }

        g.setColour (juce::Colours::white);
        g.fillRect (playedX - 1.0f, bounds.getY(), 2.0f, bounds.getHeight());
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragFrom = dragTo = secondsAt (e.x);
        dragging = false;
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        dragTo = secondsAt (e.x);
        dragging = std::abs (e.getDistanceFromDragStartX()) > 4;
        repaint();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! owner.player.hasTrack())
            return;

        if (dragging)
        {
            dragging = false;
            owner.player.setLoop (dragFrom, secondsAt (e.x));
            owner.player.setLoopOn (true);
            owner.rememberTrackSettings();
            owner.refreshLoopButtons();
        }
        else
        {
            owner.player.seek (dragFrom);
        }

        repaint();
    }

private:
    double secondsAt (int x) const
    {
        return juce::jlimit (0.0, 1.0, (double) x / juce::jmax (1, getWidth())) * owner.player.getLengthSeconds();
    }

    BackingTracksView& owner;
    double dragFrom = 0.0, dragTo = 0.0;
    bool dragging = false;
};

//==============================================================================
void BackingTracksView::applySettings (AudioEngine& engine)
{
    engine.getPractice().getBackingTrack().setLevelDb ((float) engine.getSettings().getDoubleValue (trackLevelKey, defaultLevelDb));
}

BackingTracksView::BackingTracksView (juce::Component& parentToUse, AudioEngine& engineToUse)
    : parent (parentToUse), engine (engineToUse), player (engine.getPractice().getBackingTrack()),
      libraryFolder (backing::getLibraryFolder())
{
    library = std::make_unique<Library> (*this);
    waveform = std::make_unique<Waveform> (*this);

    trackName.setFont (juce::FontOptions (16.0f, juce::Font::bold));
    trackName.setJustificationType (juce::Justification::centredLeft);
    timeLabel.setFont (juce::FontOptions (15.0f));
    timeLabel.setJustificationType (juce::Justification::centredRight);
    styleNote (hint);
    hint.setText ("Double-click a track to play it. Click the waveform to jump, drag across it to loop a part. "
                  "Use Speed to slow a hard part down without changing its pitch, and Pitch to move a song to your tuning.",
                  juce::dontSendNotification);

    playButton.setColour (juce::TextButton::buttonColourId, Theme::accent.darker (0.2f));
    playButton.setTooltip ("Plays or pauses the track. It keeps playing while you use the rest of the app.");
    playButton.onClick = [this] { togglePlay(); };
    startButton.setTooltip ("Back to the start (of the loop, when it is on).");
    startButton.onClick = [this] { player.seek (player.isLoopOn() ? player.getLoopStart() : 0.0); };
    backButton.setTooltip ("Back 5 seconds.");
    backButton.onClick = [this] { nudge (-5.0); };
    forwardButton.setTooltip ("Forward 5 seconds.");
    forwardButton.onClick = [this] { nudge (5.0); };

    loopButton.setClickingTogglesState (false);
    loopButton.setColour (juce::TextButton::buttonOnColourId, Theme::warning.darker (0.35f));
    loopButton.setTooltip ("Plays the part between A and B round and round. Drag across the waveform to choose it, "
                           "or use Set A and Set B while it plays.");
    loopButton.onClick = [this]
    {
        if (! player.hasLoop())
        {
            // No part chosen yet: loop the next 8 seconds from here.
            const auto from = player.getPositionSeconds();
            player.setLoop (from, juce::jmin (player.getLengthSeconds(), from + 8.0));
        }

        player.setLoopOn (! player.isLoopOn());
        rememberTrackSettings();
        refreshLoopButtons();
    };
    setAButton.setTooltip ("Starts the loop here.");
    setAButton.onClick = [this]
    {
        const auto here = player.getPositionSeconds();
        const auto end = player.hasLoop() && player.getLoopEnd() > here + BackingTrackPlayer::minLoopSeconds
                             ? player.getLoopEnd() : juce::jmin (player.getLengthSeconds(), here + 8.0);
        player.setLoop (here, end);
        rememberTrackSettings();
        refreshLoopButtons();
    };
    setBButton.setTooltip ("Ends the loop here, and turns it on.");
    setBButton.onClick = [this]
    {
        const auto here = player.getPositionSeconds();
        const auto start = player.hasLoop() && player.getLoopStart() < here - BackingTrackPlayer::minLoopSeconds
                               ? player.getLoopStart() : juce::jmax (0.0, here - 8.0);
        player.setLoop (start, here);
        player.setLoopOn (true);
        rememberTrackSettings();
        refreshLoopButtons();
    };
    clearLoopButton.setTooltip ("Forgets the loop, so the track plays on to the end.");
    clearLoopButton.onClick = [this]
    {
        player.setLoop (0.0, 0.0);
        rememberTrackSettings();
        refreshLoopButtons();
    };

    // Mix column
    for (auto* label : { &levelLabel, &speedLabel, &pitchLabel, &fineLabel })
        styleCaption (*label);

    level.setSliderStyle (juce::Slider::LinearHorizontal);
    level.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 22);
    level.setRange (BackingTrackPlayer::minLevelDb, BackingTrackPlayer::maxLevelDb, 0.5);
    level.setTextValueSuffix (" dB");
    level.setDoubleClickReturnValue (true, defaultLevelDb);
    level.setValue (player.getLevelDb(), juce::dontSendNotification);
    level.setTooltip ("How loud the track is against your guitar. Double-click to reset.");
    level.onValueChange = [this]
    {
        player.setLevelDb ((float) level.getValue());
        engine.getSettings().setValue (trackLevelKey, level.getValue());
    };

    speed.setSliderStyle (juce::Slider::LinearHorizontal);
    speed.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 22);
    speed.setRange (BackingTrackPlayer::minSpeed * 100.0, BackingTrackPlayer::maxSpeed * 100.0, 1.0);
    speed.setTextValueSuffix (" %");
    speed.setDoubleClickReturnValue (true, 100.0);
    speed.setValue (player.getSpeed() * 100.0, juce::dontSendNotification);
    speed.setTooltip ("Slows the track down or speeds it up without changing its pitch. 100% is as recorded. "
                      "Double-click to reset.");
    speed.onValueChange = [this]
    {
        player.setSpeed (speed.getValue() / 100.0);
        rememberTrackSettings();
    };

    pitch.setSliderStyle (juce::Slider::LinearHorizontal);
    pitch.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 22);
    pitch.setRange (-BackingTrackPlayer::maxSemitones, BackingTrackPlayer::maxSemitones, 1.0);
    pitch.setTextValueSuffix (" st");
    pitch.setDoubleClickReturnValue (true, 0.0);
    pitch.setTooltip ("Moves the track up or down in semitones without changing its speed: -1 to play along in "
                      "E flat tuning with a song in standard, or the other way round. Double-click to reset.");
    pitch.onValueChange = [this] { applyPitch(); };

    fine.setSliderStyle (juce::Slider::LinearHorizontal);
    fine.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 22);
    fine.setRange (-50.0, 50.0, 1.0);
    fine.setTextValueSuffix (" ct");
    fine.setDoubleClickReturnValue (true, 0.0);
    fine.setTooltip ("Fine pitch in cents (hundredths of a semitone), for a recording that is a little sharp or flat "
                     "of your tuning. Double-click to reset.");
    fine.onValueChange = [this] { applyPitch(); };

    styleNote (mixNote);
    mixNote.setText ("Speed and pitch are remembered for each track.", juce::dontSendNotification);

    allControls = { library.get(), waveform.get(), &trackName, &timeLabel, &hint, &playButton, &startButton, &backButton,
                    &forwardButton, &loopButton, &setAButton, &setBButton, &clearLoopButton, &levelLabel, &speedLabel,
                    &pitchLabel, &fineLabel, &level, &speed, &pitch, &fine, &mixNote };

    for (auto* c : allControls)
        parent.addChildComponent (c);

    // Show the track that is already loaded (it keeps playing while the panel is closed),
    // or load the one used last.
    if (const auto track = player.getTrack())
    {
        restoreTrackSettings();
        library->setCurrent (track->file);
        library->select (track->file);
    }
    else if (const auto last = juce::File (engine.getSettings().getValue (trackFileKey)); last.existsAsFile())
    {
        load (last, false);
    }

    refreshTransport();
    refreshLoopButtons();
    startTimerHz (20);
}

BackingTracksView::~BackingTracksView()
{
    cancelLoad->store (true);
    loader.removeAllJobs (true, 4000);

    for (auto* c : allControls)
        parent.removeChildComponent (c);
}

void BackingTracksView::setVisible (bool shouldShow)
{
    visible = shouldShow;

    for (auto* c : allControls)
        c->setVisible (shouldShow);
}

void BackingTracksView::layout (juce::Rectangle<int> libraryArea, juce::Rectangle<int> playerArea, juce::Rectangle<int> mixArea)
{
    library->setBounds (libraryArea);

    {
        auto area = playerArea;
        auto top = area.removeFromTop (26);
        timeLabel.setBounds (top.removeFromRight (130));
        trackName.setBounds (top);
        area.removeFromTop (6);

        auto loopRow = area.removeFromBottom (28);
        const auto quarter = (loopRow.getWidth() - 3 * gap) / 4;
        loopButton.setBounds (loopRow.removeFromLeft (quarter));
        loopRow.removeFromLeft (gap);
        setAButton.setBounds (loopRow.removeFromLeft (quarter));
        loopRow.removeFromLeft (gap);
        setBButton.setBounds (loopRow.removeFromLeft (quarter));
        loopRow.removeFromLeft (gap);
        clearLoopButton.setBounds (loopRow);
        area.removeFromBottom (gap);

        auto transport = area.removeFromBottom (36);
        const auto small = juce::jmin (64, (transport.getWidth() - 3 * gap) / 6);
        startButton.setBounds (transport.removeFromLeft (small));
        transport.removeFromLeft (gap);
        backButton.setBounds (transport.removeFromLeft (small));
        transport.removeFromLeft (gap);
        forwardButton.setBounds (transport.removeFromRight (small));
        transport.removeFromRight (gap);
        playButton.setBounds (transport);
        area.removeFromBottom (gap);

        // A line of help under the waveform when there is room for it.
        if (area.getHeight() > 120)
        {
            hint.setBounds (area.removeFromBottom (juce::jmin (52, area.getHeight() - 90)));
            area.removeFromBottom (4);
        }
        else
        {
            hint.setBounds ({});
        }

        waveform->setBounds (area);
    }

    {
        auto area = mixArea;
        const auto row = [&] (juce::Label& label, juce::Slider& slider)
        {
            auto line = area.removeFromTop (24);
            label.setBounds (line.removeFromLeft (48));
            slider.setBounds (line);
            area.removeFromTop (6);
        };

        row (levelLabel, level);
        area.removeFromTop (6);
        row (speedLabel, speed);
        row (pitchLabel, pitch);
        row (fineLabel, fine);
        mixNote.setBounds (area.removeFromTop (34));
    }
}

void BackingTracksView::load (const juce::File& file, bool playWhenLoaded)
{
    cancelLoad->store (true);
    cancelLoad = std::make_shared<std::atomic<bool>> (false);
    loading = file;
    trackName.setText ("Loading " + file.getFileNameWithoutExtension() + "...", juce::dontSendNotification);
    waveform->repaint();

    loader.addJob ([file, playWhenLoaded, cancel = cancelLoad, safe = juce::WeakReference<BackingTracksView> (this)]
    {
        juce::String error;
        auto track = backing::loadTrack (file, error, cancel.get());

        if (cancel->load())
            return;

        juce::MessageManager::callAsync ([safe, track = std::move (track), error, file, playWhenLoaded, cancel]
        {
            if (safe != nullptr && ! cancel->load())
                safe->finishLoad (track, error, file, playWhenLoaded);
        });
    });
}

void BackingTracksView::finishLoad (std::shared_ptr<const backing::TrackAudio> track, const juce::String& error,
                                    const juce::File& file, bool play)
{
    loading = juce::File();

    if (track == nullptr)
    {
        refreshTransport();
        waveform->repaint();
        dialogs::showMessage ("Could not play that track", file.getFileName() + ": " + error);
        return;
    }

    player.setTrack (std::move (track));
    engine.getSettings().setValue (trackFileKey, file.getFullPathName());
    restoreTrackSettings();
    library->setCurrent (file);
    refreshTransport();
    refreshLoopButtons();
    waveform->repaint();

    if (play)
        togglePlay();
}

void BackingTracksView::rememberTrackSettings()
{
    const auto track = player.getTrack();

    if (track == nullptr)
        return;

    auto& settings = engine.getSettings();
    auto memory = juce::JSON::parse (settings.getValue (trackMemoryKey));

    if (! memory.isObject())
        memory = juce::var (new juce::DynamicObject());

    auto* entry = new juce::DynamicObject();
    entry->setProperty ("speed", speed.getValue());
    entry->setProperty ("semitones", pitch.getValue());
    entry->setProperty ("cents", fine.getValue());
    entry->setProperty ("loopStart", player.getLoopStart());
    entry->setProperty ("loopEnd", player.getLoopEnd());
    entry->setProperty ("loopOn", player.isLoopOn());
    memory.getDynamicObject()->setProperty (track->file.getFullPathName(), juce::var (entry));
    settings.setValue (trackMemoryKey, juce::JSON::toString (memory, true));
}

void BackingTracksView::restoreTrackSettings()
{
    const auto track = player.getTrack();

    if (track == nullptr)
        return;

    const auto memory = juce::JSON::parse (engine.getSettings().getValue (trackMemoryKey));
    const auto entry = memory.getProperty (track->file.getFullPathName(), {});
    const bool fresh = player.getPositionSeconds() <= 0.0 && ! player.isPlaying();

    speed.setValue ((double) entry.getProperty ("speed", 100.0), juce::dontSendNotification);
    pitch.setValue ((double) entry.getProperty ("semitones", 0.0), juce::dontSendNotification);
    fine.setValue ((double) entry.getProperty ("cents", 0.0), juce::dontSendNotification);
    player.setSpeed (speed.getValue() / 100.0);
    applyPitch();

    // A freshly loaded track gets its loop back; one already playing keeps what it has.
    if (fresh)
    {
        player.setLoop ((double) entry.getProperty ("loopStart", 0.0), (double) entry.getProperty ("loopEnd", 0.0));
        player.setLoopOn ((bool) entry.getProperty ("loopOn", false));
    }
}

void BackingTracksView::applyPitch()
{
    player.setSemitones (pitch.getValue() + fine.getValue() / 100.0);
    rememberTrackSettings();
}

void BackingTracksView::chooseFilesToImport()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose backing tracks to add to your library",
                                                   juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                   backing::getFilePatterns());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::canSelectMultipleItems,
                          [safe = juce::WeakReference<BackingTracksView> (this)] (const juce::FileChooser& c)
                          {
                              if (safe != nullptr && ! c.getResults().isEmpty())
                                  safe->importFiles (c.getResults(), false);
                          });
}

void BackingTracksView::importFiles (const juce::Array<juce::File>& files, bool playFirst)
{
    juce::StringArray errors;
    const auto added = backing::importFiles (files, libraryFolder, errors);
    library->rescan();

    if (! added.isEmpty())
    {
        library->select (added.getFirst());
        load (added.getFirst(), playFirst);
    }

    if (! errors.isEmpty())
        dialogs::showMessage (added.isEmpty() ? "Nothing was added" : "Some files were not added", errors.joinIntoString ("\n"));
}

void BackingTracksView::togglePlay()
{
    if (player.isPlaying())
    {
        player.pause();
    }
    else if (player.hasTrack())
    {
        if (onPlay != nullptr)
            onPlay();

        player.play();
    }

    refreshTransport();
}

void BackingTracksView::nudge (double seconds)
{
    auto target = player.getPositionSeconds() + seconds;

    if (player.isLoopOn())
        target = juce::jlimit (player.getLoopStart(), player.getLoopEnd() - 0.05, target);

    player.seek (target);
}

void BackingTracksView::refreshTransport()
{
    const auto track = player.getTrack();
    const bool has = track != nullptr;

    if (loading == juce::File())
        trackName.setText (has ? track->file.getFileNameWithoutExtension() : juce::String ("No track picked"),
                           juce::dontSendNotification);

    playButton.setButtonText (player.isPlaying() ? "Pause" : "Play");
    playButton.setColour (juce::TextButton::buttonColourId, player.isPlaying() ? Theme::good.darker (0.3f) : Theme::accent.darker (0.2f));

    timeLabel.setText (has ? backing::formatTime (player.getPositionSeconds()) + " / " + backing::formatTime (track->getSeconds())
                           : juce::String(),
                       juce::dontSendNotification);

    for (auto* b : { &playButton, &startButton, &backButton, &forwardButton, &loopButton, &setAButton, &setBButton })
        b->setEnabled (has);

    clearLoopButton.setEnabled (has && player.hasLoop());
}

void BackingTracksView::refreshLoopButtons()
{
    loopButton.setToggleState (player.isLoopOn(), juce::dontSendNotification);
    loopButton.setButtonText (player.isLoopOn() ? "Looping A-B" : "Loop A-B");
    clearLoopButton.setEnabled (player.hasTrack() && player.hasLoop());
    waveform->repaint();
}

void BackingTracksView::timerCallback()
{
    if (! visible)
        return;

    refreshTransport();
    waveform->repaint();

    if (wasPlaying != player.isPlaying())
    {
        wasPlaying = player.isPlaying();
        library->repaint();
    }
}

#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

/** Backing tracks: whole songs or long recordings from anywhere (MP3, WAV,
    FLAC, Ogg, AIFF, Opus, and WMA on Windows), kept in a library folder and
    played once from start to end, with seeking, an A-B loop, and speed and
    pitch that change independently. */
namespace backing
{
/** A decoded track, kept in memory. Shared between the UI and the player. */
struct TrackAudio
{
    juce::AudioBuffer<float> audio;   // 1 or 2 channels
    double sampleRate = 48000.0;
    juce::File file;
    std::vector<float> peaks;         // the loudest sample in each of `numPeaks` slices, for drawing

    static constexpr int numPeaks = 2048;

    double getSeconds() const noexcept   { return audio.getNumSamples() / sampleRate; }
};

/** The longest track that is loaded, in seconds. */
constexpr double maxTrackSeconds = 20.0 * 60.0;

/** Decodes a whole file. Returns null and fills `error` if it can't. Stops
    early (returning null, no error) when `shouldStop` becomes true. Runs on
    any thread. */
std::shared_ptr<const TrackAudio> loadTrack (const juce::File&, juce::String& error,
                                             const std::atomic<bool>* shouldStop = nullptr);

/** The file patterns of every format that can be read, for file choosers: "*.wav;*.mp3;...". */
juce::String getFilePatterns();

/** True if the file's extension is one of the readable formats. */
bool isAudioFile (const juce::File&);

/** The track's length in seconds read from its header (MP3s are scanned), or
    a negative number if it can't be read. Runs on any thread. */
double readLengthSeconds (const juce::File&);

/** Documents\Guitar Simulator\Backing Tracks. */
juce::File getLibraryFolder();

struct LibraryEntry
{
    juce::File file;
    juce::String name;     // the file name without its extension
    juce::String folder;   // the sub-folder it is in, relative to the library, or empty
};

/** Every readable file in `folder` and its sub-folders, sorted by folder then name. */
std::vector<LibraryEntry> scanLibrary (const juce::File& folder);

/** Copies files into `folder` (making it if needed), keeping their names and
    adding a number where a different file of that name is already there.
    Files already inside `folder` are left where they are. Returns the files
    as they are in the library; problems are added to `errors`. */
juce::Array<juce::File> importFiles (const juce::Array<juce::File>&, const juce::File& folder, juce::StringArray& errors);

/** "3:07", or "1:02:03" for an hour or more. */
juce::String formatTime (double seconds);
}

/** Plays a backing track once through, or round an A-B loop, at any speed and
    pitch.

    The audio is made ahead of time on a thread of its own (the time and pitch
    stretching is too heavy and uneven for the audio thread) into a short
    queue, so process() only copies from it. Changes of speed and pitch are
    heard a fraction of a second later; seeking and loading start afresh. */
class BackingTrackPlayer
{
public:
    static constexpr double minSpeed = 0.5, maxSpeed = 1.5;
    static constexpr double maxSemitones = 12.0;
    static constexpr float minLevelDb = -40.0f, maxLevelDb = 6.0f;
    static constexpr double minLoopSeconds = 0.25;

    /** With `useOwnThread` false nothing is made until pump() is called, for tests. */
    explicit BackingTrackPlayer (bool useOwnThread = true);
    ~BackingTrackPlayer();

    /** The output's sample rate. Any thread, while process() isn't running. */
    void prepare (double sampleRate);

    // Message thread.
    /** Swaps in a track (or none), paused at its start with no loop. */
    void setTrack (std::shared_ptr<const backing::TrackAudio>);
    std::shared_ptr<const backing::TrackAudio> getTrack() const;
    bool hasTrack() const   { return getTrack() != nullptr; }

    /** Plays from where it is, or from the start (the loop's start, when
        looping) if it had played to the end. */
    void play();
    void pause()                              { playing.store (false); }
    bool isPlaying() const noexcept           { return playing.load(); }

    /** True after it played to the end, until it is played or moved again. */
    bool hasEnded() const noexcept            { return ended.load(); }

    void seek (double seconds);
    double getPositionSeconds() const noexcept;
    double getLengthSeconds() const;

    /** 1 is the recorded speed; 0.5 half speed. The pitch stays the same. */
    void setSpeed (double ratio) noexcept     { speed.store (juce::jlimit (minSpeed, maxSpeed, ratio)); }
    double getSpeed() const noexcept          { return speed.load(); }

    /** Moves the pitch up or down, in semitones (fractions allowed), keeping the speed. */
    void setSemitones (double st) noexcept    { semitones.store (juce::jlimit (-maxSemitones, maxSemitones, st)); }
    double getSemitones() const noexcept      { return semitones.load(); }

    /** Plays `start` to `end` (seconds) round and round while the loop is on. */
    void setLoop (double start, double end);
    void setLoopOn (bool on);
    bool isLoopOn() const noexcept            { return loopOn.load(); }
    double getLoopStart() const noexcept      { return loopStart.load(); }
    double getLoopEnd() const noexcept        { return loopEnd.load(); }
    bool hasLoop() const noexcept             { return getLoopEnd() > getLoopStart(); }

    void setLevelDb (float db) noexcept       { levelDb.store (juce::jlimit (minLevelDb, maxLevelDb, db)); }
    float getLevelDb() const noexcept         { return levelDb.load(); }

    /** Makes up to one chunk of audio if there is room. Returns true if it made
        some. The player's own thread calls this; tests call it directly. */
    bool pump();

    // Audio thread.
    /** Adds the track to `left` and `right` (which may be the same buffer). */
    void process (float* left, float* right, int numSamples) noexcept;

private:
    class Renderer;
    struct Stretcher;

    static constexpr int capacity = 8192;   // frames queued ahead, about 0.17 s at 48 kHz
    static constexpr int chunk = 256;

    void requestSeek (double seconds);
    int renderDirect (const backing::TrackAudio&, float* l, float* r, double* pos, int frames, bool& finished);
    int renderStretched (const backing::TrackAudio&, float* l, float* r, double* pos, int frames, bool& finished);
    float sourceSample (const backing::TrackAudio&, int channel, double at) const noexcept;
    float sourceAt (const backing::TrackAudio&, int channel, juce::int64 index) const noexcept;
    void restartRendering (const backing::TrackAudio&);

    // Shared
    std::atomic<bool> playing { false }, ended { false };
    std::atomic<double> speed { 1.0 }, semitones { 0.0 };
    std::atomic<double> loopStart { 0.0 }, loopEnd { 0.0 };
    std::atomic<bool> loopOn { false };
    std::atomic<float> levelDb { -8.0f };
    std::atomic<double> deviceRate { 48000.0 };
    std::atomic<double> heardPosition { 0.0 };   // seconds into the track of the last frame heard
    std::atomic<double> seekTarget { 0.0 };
    std::atomic<int> generation { 0 };           // bumped by every seek or new track
    std::atomic<int> flushRequest { 0 };         // the renderer asks the audio thread to drop the queue
    std::atomic<int> flushDone { 0 };
    std::atomic<int> endedGeneration { -1 };     // the renderer made everything up to the end

    // The queue
    juce::AbstractFifo fifo { capacity };
    juce::AudioBuffer<float> queue { 2, capacity };
    std::vector<double> queuePositions = std::vector<double> (capacity, 0.0);

    // Renderer side, guarded by `lock`
    mutable std::mutex lock;
    std::shared_ptr<const backing::TrackAudio> track;
    int renderedGeneration = -1;
    double readPosition = 0.0;      // in source samples
    juce::int64 tailLeft = 0;       // silent input still to give the stretcher at the end
    bool stretching = false;
    double renderedRate = 0.0;
    std::unique_ptr<Stretcher> stretcher;
    juce::AudioBuffer<float> scratchIn, scratchOut;
    double inputDebt = 0.0;

    // Audio thread
    float gain = 0.0f;
    int heardGeneration = -1;

    std::unique_ptr<Renderer> renderer;
};

#pragma once

#include "JamSoundFont.h"
#include "JamSynths.h"
#include "JamTone.h"

#include <atomic>
#include <memory>

namespace jam
{
/** A recording of the player's own (a drum loop, say) that plays along with
    the band. It is stretched to `bars` bars at the band's tempo, so it always
    lines up: at its natural tempo it plays as recorded, and at another tempo
    it plays faster or slower, like a tape. */
struct BackingLoop
{
    juce::AudioBuffer<float> audio;
    double sampleRate = 48000.0;
    int bars = 1;
    juce::File file;

    double getSeconds() const noexcept   { return audio.getNumSamples() / sampleRate; }

    /** The tempo at which `bars` bars of 4 beats last exactly as long as the recording. */
    double naturalBpm() const noexcept   { return bars * 4.0 * 60.0 / juce::jmax (0.001, getSeconds()); }

    /** The number of bars that makes the recording closest to `bpm`. */
    static int barsNear (double seconds, double bpm) noexcept;

    /** Reads an MP3, WAV, AIFF, FLAC or Ogg file. Returns null and fills `error` if it can't. */
    static std::unique_ptr<BackingLoop> load (const juce::File&, juce::String& error);

    static constexpr double maxSeconds = 300.0;
};
}

/** Plays a backing band along with the guitar: drums, bass, rhythm guitar,
    piano and organ, following a chord progression in a key and a style.

    The notes are worked out on the message thread (jam::arrange) and handed
    over with setArrangement(). process() runs on the audio thread, never
    allocates or locks, and adds the band to the output. The tempo is the
    metronome's, so the click, the band and synced delays always agree. */
class JamTrack
{
public:
    static constexpr float minLevelDb = -40.0f;
    static constexpr float maxLevelDb = 6.0f;
    static constexpr int countInBeats = 4;

    JamTrack();
    ~JamTrack();

    void prepare (double sampleRate);

    // Message thread.
    /** Swaps in a new loop. If the band is playing, it carries on at the same
        place, so changing the key or a chord takes effect straight away. */
    void setArrangement (jam::Arrangement);

    /** Lines up the next arrangement: it takes over at the end of the current
        loop, or at the next bar line with `atNextBar`. Replaces anything
        already lined up. Used to move between song sections and to end. */
    void queueArrangement (jam::Arrangement, bool atNextBar);

    /** Forgets a lined-up arrangement that hasn't started yet. */
    void cancelQueued();

    bool hasQueued() const noexcept   { return queued.load() != nullptr; }

    /** The `tag` of the arrangement playing now. */
    int getPlayingTag() const noexcept   { return playingTag.load(); }

    /** Starts at `fromBeat` (the top of the loop by default), after a bar of
        count-in clicks if asked. Notes that began before `fromBeat` are not
        played. During the count-in, getPositionBeats() runs up to `fromBeat`. */
    void start (bool countIn, double fromBeat = 0.0)
    {
        requestedCountIn.store (countIn);
        requestedFromBeat.store (juce::jmax (0.0, fromBeat));
        request.store (Request::start);
    }
    void stop()                 { request.store (Request::stop); }

    bool isPlaying() const noexcept   { return playing.load(); }

    /** False when the last arrangement handed over is a song that plays once. */
    bool isLooping() const noexcept   { return looping.load(); }

    /** Beats from the start of the loop. Negative during the count-in. After a
        song that does not loop has ended, it stays at the song's length. */
    double getPositionBeats() const noexcept   { return positionBeats.load(); }
    double getLengthBeats() const noexcept     { return lengthBeats.load(); }

    void setLevelDb (jam::Instrument, float db) noexcept;
    float getLevelDb (jam::Instrument i) const noexcept   { return levelsDb[(size_t) i].load(); }
    void setOn (jam::Instrument i, bool on) noexcept      { enabled[(size_t) i].store (on); }
    bool isOn (jam::Instrument i) const noexcept          { return enabled[(size_t) i].load(); }

    /** How loosely the band plays, 0 to 1: at 0 every note is exactly on the
        grid at the written level; higher, each player sits a little behind the
        beat in their own way and no two hits are quite the same, different on
        every pass. 0.5 is a natural band. */
    void setFeel (float amount) noexcept   { feel.store (juce::jlimit (0.0f, 1.0f, amount)); }
    float getFeel() const noexcept         { return feel.load(); }

    // Tone. Each instrument: a sound (a program from jam::getSoundChoices, or
    // -1 for the style's own), bass and treble in dB, and how much of it goes to
    // the room (1 is the usual amount). The band: the room's size (0 to 1) and
    // level (1 is the usual), and its warmth and brightness in dB.
    static constexpr float maxToneDb = 12.0f;
    void setSound (jam::Instrument i, int program) noexcept   { sounds[(size_t) i].store (program); soundsChanged.store (true); }
    int getSound (jam::Instrument i) const noexcept           { return sounds[(size_t) i].load(); }
    void setBassDb (jam::Instrument i, float db) noexcept     { bassDb[(size_t) i].store (juce::jlimit (-maxToneDb, maxToneDb, db)); }
    float getBassDb (jam::Instrument i) const noexcept        { return bassDb[(size_t) i].load(); }
    void setTrebleDb (jam::Instrument i, float db) noexcept   { trebleDb[(size_t) i].store (juce::jlimit (-maxToneDb, maxToneDb, db)); }
    float getTrebleDb (jam::Instrument i) const noexcept      { return trebleDb[(size_t) i].load(); }
    void setReverb (jam::Instrument i, float amount) noexcept { partReverb[(size_t) i].store (juce::jlimit (0.0f, 3.0f, amount)); }
    float getReverb (jam::Instrument i) const noexcept        { return partReverb[(size_t) i].load(); }

    void setRoomSize (float size) noexcept      { roomSize.store (juce::jlimit (0.0f, 1.0f, size)); }
    float getRoomSize() const noexcept          { return roomSize.load(); }
    void setRoomLevel (float amount) noexcept   { reverbAmount.store (juce::jlimit (0.0f, 3.0f, amount)); }
    float getRoomLevel() const noexcept         { return reverbAmount.load(); }
    void setWarmthDb (float db) noexcept        { warmthDb.store (juce::jlimit (-maxToneDb, maxToneDb, db)); }
    float getWarmthDb() const noexcept          { return warmthDb.load(); }
    void setBrightnessDb (float db) noexcept    { brightnessDb.store (juce::jlimit (-maxToneDb, maxToneDb, db)); }
    float getBrightnessDb() const noexcept      { return brightnessDb.load(); }

    static constexpr float defaultRoomSize = 0.45f;

    jam::BandTone getTone() const;
    void setTone (const jam::BandTone&);

    void setMasterDb (float db) noexcept   { masterDb.store (juce::jlimit (minLevelDb, maxLevelDb, db)); }
    float getMasterDb() const noexcept     { return masterDb.load(); }

    /** Plays the band from a SoundFont, or with the built-in sounds when null.
        Takes effect at the next audio block, even while playing. */
    void setSoundFont (std::unique_ptr<jam::SoundFont>);

    /** Plays a recording of the player's own along with the band, or none when
        null. Takes effect at the next audio block. */
    void setBackingLoop (std::unique_ptr<jam::BackingLoop>);
    const jam::BackingLoop* getBackingLoop() const noexcept   { return backingLoopInfo.get(); }

    void setBackingLoopDb (float db) noexcept   { backingLoopDb.store (juce::jlimit (minLevelDb, maxLevelDb, db)); }
    float getBackingLoopDb() const noexcept     { return backingLoopDb.load(); }
    void setBackingLoopOn (bool on) noexcept    { backingLoopOn.store (on); }
    bool isBackingLoopOn() const noexcept       { return backingLoopOn.load(); }

    /** The SoundFont last handed over, or a null file for the built-in sounds. */
    juce::File getSoundFontFile() const   { return soundFontFile; }

    /** Frees loops the audio thread has finished with. Call now and then. */
    void collectGarbage();

    // Audio thread.
    /** Adds the band to `left` and `right` (which may be the same buffer).
        `bpm` is used unless the arrangement has its own tempo map. */
    void process (float* left, float* right, int numSamples, double bpm) noexcept;

    /** Where the band crossed a bar line in the last process() call, in samples
        from the start of that block, or -1 if it did not. The first beat after
        the count-in counts, the count-in itself does not. */
    int getBarLineOffset() const noexcept   { return barLineOffset; }

    /** True once after the band has started, so the metronome can line up with it. */
    bool takeStartedFlag() noexcept   { return justStarted.exchange (false); }

private:
    enum class Request { none, start, stop };
    static constexpr int chunk = 32;

    void applyRequests() noexcept;
    void swapArrangement() noexcept;
    void renderChunk (float* left, float* right, int numSamples, double samplesPerBeat, int chunkStart) noexcept;
    void fireEvents (double from, double to, double samplesPerBeat, int chunkStart) noexcept;
    void fire (const jam::NoteEvent&, double samplesPerBeat) noexcept;
    void play (const jam::NoteEvent&, int lengthSamples) noexcept;
    void runDelayed (int numSamples) noexcept;
    void stopAllVoices() noexcept;
    void seekTo (double beat) noexcept;
    void swapSoundFont() noexcept;
    void swapBackingLoop() noexcept;
    void applySounds() noexcept;
    void renderBackingLoop (float* left, float* right, int numSamples, int firstSample, double samplesPerBeat) noexcept;
    double tempoAt (double beat, double fallback) const noexcept;

    bool takeQueued() noexcept;

    std::atomic<jam::Arrangement*> pending { nullptr };
    std::atomic<jam::Arrangement*> queued { nullptr };
    std::atomic<bool> queuedAtBar { false };
    std::atomic<int> playingTag { 0 };
    std::atomic<jam::Arrangement*> retired { nullptr };
    std::unique_ptr<jam::Arrangement> current;

    std::atomic<Request> request { Request::none };
    std::atomic<bool> requestedCountIn { true };
    std::atomic<double> requestedFromBeat { 0.0 };
    std::atomic<bool> playing { false };
    std::atomic<bool> justStarted { false };
    std::atomic<double> positionBeats { 0.0 };
    std::atomic<double> lengthBeats { 0.0 };
    std::atomic<bool> looping { true };

    std::array<std::atomic<float>, jam::numInstruments> levelsDb;
    std::array<std::atomic<bool>, jam::numInstruments> enabled;
    std::atomic<float> masterDb { -6.0f };
    std::atomic<float> feel { 0.5f };

    // Notes held back a few milliseconds by the feel.
    struct Delayed
    {
        jam::NoteEvent event;
        int samplesLeft = 0;
        int length = 0;
    };
    static constexpr int maxDelayed = 256;
    std::array<Delayed, maxDelayed> delayed {};
    int numDelayed = 0;
    juce::Random feelRandom { 0x6a616d };
    std::array<float, jam::numInstruments> gains {};

    double sampleRate = 48000.0;
    double position = 0.0;
    double startBeat = 0.0;
    int barLineOffset = -1;   // where the band comes in after the count-in
    size_t cursor = 0;
    bool running = false;
    bool stopping = false;
    float fade = 1.0f;

    jam::synth::DrumKit drums;
    jam::synth::Bass bass;
    jam::synth::Guitar guitar;
    jam::synth::Keys keys;
    jam::synth::Organ organ;
    jam::SoundFontBand soundFontBand;

    std::atomic<jam::SoundFont*> pendingFont { nullptr };
    std::atomic<jam::SoundFont*> retiredFont { nullptr };
    std::atomic<bool> fontRequested { false };
    std::unique_ptr<jam::SoundFont> currentFont;
    juce::File soundFontFile;
    juce::Reverb room;

    std::array<std::atomic<int>, jam::numInstruments> sounds { -1, -1, -1, -1, -1 };
    std::array<int, jam::numInstruments> appliedSounds { -1, -1, -1, -1, -1 };
    std::atomic<bool> soundsChanged { false };
    std::array<std::atomic<float>, jam::numInstruments> bassDb {}, trebleDb {};
    std::array<std::atomic<float>, jam::numInstruments> partReverb { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
    std::atomic<float> roomSize { defaultRoomSize }, reverbAmount { 1.0f }, warmthDb { 0.0f }, brightnessDb { 0.0f };
    float appliedRoomSize = -1.0f;
    std::array<jam::ShelfEq, jam::numInstruments> partEq;
    jam::ShelfEq bandEq;
    std::array<std::array<float, chunk>, jam::numInstruments> partLeft {}, partRight {};
    std::array<float, chunk> busLeft {}, busRight {};

    std::atomic<jam::BackingLoop*> pendingLoop { nullptr };
    std::atomic<jam::BackingLoop*> retiredLoop { nullptr };
    std::atomic<bool> loopRequested { false };
    std::unique_ptr<jam::BackingLoop> currentLoop;
    std::shared_ptr<const jam::BackingLoop> backingLoopInfo;   // message thread only
    std::atomic<float> backingLoopDb { -6.0f };
    std::atomic<bool> backingLoopOn { true };
    float backingLoopGain = 0.0f;
    double loopBeat = 0.0;   // beats into the backing loop

    std::array<std::array<float, chunk>, jam::numInstruments> parts {};
    std::array<float, chunk> drumRight {}, sendLeft {}, sendRight {};
};

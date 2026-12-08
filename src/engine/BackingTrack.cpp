#include "BackingTrack.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <signalsmith-stretch/signalsmith-stretch.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
juce::AudioFormatManager& formats()
{
    // Only read from, after it is set up, so it can be shared between threads.
    static const auto manager = []
    {
        auto m = std::make_unique<juce::AudioFormatManager>();
        m->registerBasicFormats();
        return m;
    }();
    return *manager;
}

std::unique_ptr<juce::AudioFormatReader> openReader (const juce::File& file)
{
    return std::unique_ptr<juce::AudioFormatReader> (formats().createReaderFor (file));
}
}

//==============================================================================
juce::String backing::getFilePatterns()
{
    return formats().getWildcardForAllFormats();
}

bool backing::isAudioFile (const juce::File& file)
{
    const auto extension = file.getFileExtension().toLowerCase();
    return extension.isNotEmpty() && formats().findFormatForFileExtension (extension) != nullptr;
}

double backing::readLengthSeconds (const juce::File& file)
{
    const auto reader = openReader (file);

    if (reader == nullptr || reader->sampleRate <= 0.0)
        return -1.0;

    return (double) reader->lengthInSamples / reader->sampleRate;
}

std::shared_ptr<const backing::TrackAudio> backing::loadTrack (const juce::File& file, juce::String& error,
                                                               const std::atomic<bool>* shouldStop)
{
    const auto reader = openReader (file);

    if (reader == nullptr)
    {
        error = file.existsAsFile() ? "It isn't an audio file this can read. MP3, WAV, FLAC, Ogg, AIFF and Opus work; "
                                      "convert other formats (M4A, AAC) to one of those first."
                                    : "The file isn't there any more.";
        return nullptr;
    }

    if (reader->lengthInSamples < 1 || reader->sampleRate <= 0.0)
    {
        error = "The file is empty.";
        return nullptr;
    }

    const auto seconds = (double) reader->lengthInSamples / reader->sampleRate;

    if (seconds > maxTrackSeconds)
    {
        error = "It is longer than " + juce::String ((int) (maxTrackSeconds / 60.0)) + " minutes.";
        return nullptr;
    }

    auto track = std::make_shared<TrackAudio>();
    const auto channels = juce::jlimit (1, 2, (int) reader->numChannels);
    const auto length = (int) reader->lengthInSamples;
    track->audio.setSize (channels, length);
    track->sampleRate = reader->sampleRate;
    track->file = file;

    // Read in pieces, so a long file can be given up on part way.
    constexpr int piece = 1 << 16;

    for (int start = 0; start < length; start += piece)
    {
        if (shouldStop != nullptr && shouldStop->load())
            return nullptr;

        const auto count = juce::jmin (piece, length - start);

        if (! reader->read (&track->audio, start, count, start, true, channels > 1))
        {
            error = "Part of the file could not be read.";
            return nullptr;
        }
    }

    // A short overview for the waveform.
    track->peaks.assign ((size_t) TrackAudio::numPeaks, 0.0f);

    for (int p = 0; p < TrackAudio::numPeaks; ++p)
    {
        const auto from = (int) ((juce::int64) length * p / TrackAudio::numPeaks);
        const auto to = juce::jmax (from + 1, (int) ((juce::int64) length * (p + 1) / TrackAudio::numPeaks));
        float peak = 0.0f;

        for (int c = 0; c < channels; ++c)
            peak = juce::jmax (peak, track->audio.getMagnitude (c, from, juce::jmin (to, length) - from));

        track->peaks[(size_t) p] = peak;
    }

    return track;
}

juce::File backing::getLibraryFolder()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
        .getChildFile ("Guitar Simulator")
        .getChildFile ("Backing Tracks");
}

std::vector<backing::LibraryEntry> backing::scanLibrary (const juce::File& folder)
{
    std::vector<LibraryEntry> entries;

    if (! folder.isDirectory())
        return entries;

    for (const auto& item : juce::RangedDirectoryIterator (folder, true, "*", juce::File::findFiles))
    {
        const auto& file = item.getFile();

        if (file.getFileName().startsWithChar ('.') || ! isAudioFile (file))
            continue;

        const auto parent = file.getParentDirectory();
        entries.push_back ({ file, file.getFileNameWithoutExtension(),
                             parent == folder ? juce::String() : parent.getRelativePathFrom (folder) });
    }

    std::sort (entries.begin(), entries.end(), [] (const LibraryEntry& a, const LibraryEntry& b)
    {
        if (a.folder != b.folder)
            return a.folder.compareNatural (b.folder) < 0;

        return a.name.compareNatural (b.name) < 0;
    });

    return entries;
}

juce::Array<juce::File> backing::importFiles (const juce::Array<juce::File>& files, const juce::File& folder,
                                              juce::StringArray& errors)
{
    juce::Array<juce::File> result;

    if (! folder.isDirectory() && ! folder.createDirectory())
    {
        errors.add ("Could not make the folder " + folder.getFullPathName());
        return result;
    }

    for (const auto& file : files)
    {
        if (! file.existsAsFile())
        {
            errors.add (file.getFileName() + ": not found.");
            continue;
        }

        if (! isAudioFile (file))
        {
            errors.add (file.getFileName() + ": not an audio file this can read.");
            continue;
        }

        if (file.isAChildOf (folder))
        {
            result.add (file);
            continue;
        }

        auto target = folder.getChildFile (file.getFileName());

        // The same file imported again is not copied twice.
        if (target.existsAsFile() && target.getSize() == file.getSize() && target.hasIdenticalContentTo (file))
        {
            result.add (target);
            continue;
        }

        if (target.exists())
            target = target.getNonexistentSibling (true);

        if (file.copyFileTo (target))
            result.add (target);
        else
            errors.add (file.getFileName() + ": could not be copied (is the disk full?).");
    }

    return result;
}

juce::String backing::formatTime (double seconds)
{
    const auto total = juce::jmax (0, (int) std::floor (seconds));
    const auto h = total / 3600, m = (total / 60) % 60, s = total % 60;

    if (h > 0)
        return juce::String (h) + ":" + juce::String (m).paddedLeft ('0', 2) + ":" + juce::String (s).paddedLeft ('0', 2);

    return juce::String (m) + ":" + juce::String (s).paddedLeft ('0', 2);
}

//==============================================================================
struct BackingTrackPlayer::Stretcher
{
    signalsmith::stretch::SignalsmithStretch<float> stretch;
    double configuredRate = 0.0;
};

class BackingTrackPlayer::Renderer final : public juce::Thread
{
public:
    explicit Renderer (BackingTrackPlayer& ownerToUse) : juce::Thread ("Backing track"), owner (ownerToUse) {}

    void run() override
    {
        while (! threadShouldExit())
        {
            // Make chunks while there is room; then rest a little.
            if (! owner.pump())
                wait (owner.hasTrack() ? 2 : 40);
        }
    }

private:
    BackingTrackPlayer& owner;
};

BackingTrackPlayer::BackingTrackPlayer (bool useOwnThread)
    : stretcher (std::make_unique<Stretcher>())
{
    scratchIn.setSize (2, chunk * 4);
    scratchOut.setSize (2, chunk);

    if (useOwnThread)
    {
        renderer = std::make_unique<Renderer> (*this);
        renderer->startThread (juce::Thread::Priority::high);
    }
}

BackingTrackPlayer::~BackingTrackPlayer()
{
    if (renderer != nullptr)
        renderer->stopThread (2000);
}

void BackingTrackPlayer::prepare (double sampleRate)
{
    deviceRate.store (sampleRate > 0.0 ? sampleRate : 48000.0);
    gain = 0.0f;
    requestSeek (getPositionSeconds());
}

void BackingTrackPlayer::setTrack (std::shared_ptr<const backing::TrackAudio> newTrack)
{
    std::shared_ptr<const backing::TrackAudio> old;

    {
        const std::lock_guard<std::mutex> guard (lock);
        old = std::exchange (track, std::move (newTrack));
        playing.store (false);
        loopOn.store (false);
        loopStart.store (0.0);
        loopEnd.store (0.0);
        requestSeek (0.0);
    }

    // `old` is freed here, outside the lock.
}

std::shared_ptr<const backing::TrackAudio> BackingTrackPlayer::getTrack() const
{
    const std::lock_guard<std::mutex> guard (lock);
    return track;
}

double BackingTrackPlayer::getLengthSeconds() const
{
    const auto t = getTrack();
    return t != nullptr ? t->getSeconds() : 0.0;
}

void BackingTrackPlayer::play()
{
    if (! hasTrack())
        return;

    if (ended.load())
        seek (isLoopOn() && hasLoop() ? getLoopStart() : 0.0);

    playing.store (true);
}

void BackingTrackPlayer::requestSeek (double seconds)
{
    ended.store (false);
    seekTarget.store (juce::jmax (0.0, seconds));
    generation.fetch_add (1);
}

void BackingTrackPlayer::seek (double seconds)
{
    requestSeek (juce::jlimit (0.0, juce::jmax (0.0, getLengthSeconds() - 0.01), seconds));
}

double BackingTrackPlayer::getPositionSeconds() const noexcept
{
    // Until the audio from a seek is heard, show where it is going.
    if (flushDone.load() != generation.load())
        return seekTarget.load();

    return heardPosition.load();
}

void BackingTrackPlayer::setLoop (double start, double end)
{
    if (end < start)
        std::swap (start, end);

    const auto length = getLengthSeconds();
    start = juce::jlimit (0.0, length, start);
    end = juce::jlimit (0.0, length, end);

    if (end - start < minLoopSeconds)
    {
        loopStart.store (0.0);
        loopEnd.store (0.0);
        loopOn.store (false);
        return;
    }

    loopStart.store (start);
    loopEnd.store (end);
}

void BackingTrackPlayer::setLoopOn (bool on)
{
    loopOn.store (on && hasLoop());

    // Turning the loop on outside it jumps to its start.
    if (isLoopOn())
    {
        const auto position = getPositionSeconds();

        if (position < getLoopStart() || position >= getLoopEnd())
            seek (getLoopStart());
    }
}

//==============================================================================
float BackingTrackPlayer::sourceAt (const backing::TrackAudio& t, int channel, juce::int64 index) const noexcept
{
    const auto length = t.audio.getNumSamples();

    if (index < 0 || index >= length)
        return 0.0f;

    return t.audio.getSample (juce::jmin (channel, t.audio.getNumChannels() - 1), (int) index);
}

float BackingTrackPlayer::sourceSample (const backing::TrackAudio& t, int channel, double at) const noexcept
{
    // Four-point Hermite interpolation between samples.
    const auto base = (juce::int64) std::floor (at);
    const auto f = (float) (at - (double) base);
    const auto y0 = sourceAt (t, channel, base - 1), y1 = sourceAt (t, channel, base);
    const auto y2 = sourceAt (t, channel, base + 1), y3 = sourceAt (t, channel, base + 2);

    if (f <= 0.0f)
        return y1;

    const auto c1 = 0.5f * (y2 - y0);
    const auto c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const auto c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * f + c2) * f + c1) * f + y1;
}

namespace
{
/** The loop in source samples, with the length of the crossfade into its start. */
struct LoopSpan
{
    bool on = false;
    double start = 0.0, end = 0.0, fade = 0.0;
};
}

void BackingTrackPlayer::restartRendering (const backing::TrackAudio& t)
{
    readPosition = seekTarget.load() * t.sampleRate;
    inputDebt = 0.0;
    tailLeft = -1;
    renderedRate = deviceRate.load();
    stretching = std::abs (speed.load() - 1.0) > 1.0e-4 || std::abs (semitones.load()) > 1.0e-4;

    if (stretching)
    {
        auto& s = stretcher->stretch;

        if (! juce::exactlyEqual (stretcher->configuredRate, t.sampleRate))
        {
            s.presetDefault (2, (float) t.sampleRate);
            stretcher->configuredRate = t.sampleRate;
        }

        s.reset();
        s.setTransposeFactor ((float) (std::pow (2.0, semitones.load() / 12.0) * t.sampleRate / renderedRate));

        // Give it the audio just after the start, so its processing time starts there.
        const auto lead = s.inputLatency();
        scratchIn.setSize (2, juce::jmax (lead, chunk * 4), false, false, true);

        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < lead; ++i)
                scratchIn.setSample (c, i, sourceAt (t, c, (juce::int64) readPosition + i));

        const float* inputs[] = { scratchIn.getReadPointer (0), scratchIn.getReadPointer (1) };
        s.seek (inputs, lead, speed.load());
        readPosition += lead;

        // What comes out first is the stretcher filling up: drop it.
        auto preRoll = s.outputLatency();

        while (preRoll > 0)
        {
            const auto n = juce::jmin (preRoll, chunk);
            const auto inCount = juce::jlimit (0, scratchIn.getNumSamples(), (int) std::lround (n * speed.load() * t.sampleRate / renderedRate));

            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < inCount; ++i)
                    scratchIn.setSample (c, i, sourceAt (t, c, (juce::int64) readPosition + i));

            readPosition += inCount;
            float* outputs[] = { scratchOut.getWritePointer (0), scratchOut.getWritePointer (1) };
            s.process (inputs, inCount, outputs, n);
            preRoll -= n;
        }
    }
}

int BackingTrackPlayer::renderDirect (const backing::TrackAudio& t, float* l, float* r, double* pos, int frames, bool& finished)
{
    const auto step = t.sampleRate / renderedRate;
    const auto length = (double) t.audio.getNumSamples();

    LoopSpan span;
    span.on = loopOn.load() && hasLoop();
    span.start = loopStart.load() * t.sampleRate;
    span.end = loopEnd.load() * t.sampleRate;
    span.fade = juce::jmin (0.01 * t.sampleRate, (span.end - span.start) / 4.0);

    if (span.on && readPosition >= span.end + span.fade)
        readPosition = span.start;

    int i = 0;

    for (; i < frames; ++i)
    {
        if (! span.on && readPosition >= length)
        {
            finished = true;
            break;
        }

        auto left = sourceSample (t, 0, readPosition);
        auto right = sourceSample (t, 1, readPosition);

        // Into the last few milliseconds of the loop, fade in what comes just
        // before its start, so going round does not click.
        if (span.on && readPosition >= span.end - span.fade && readPosition < span.end)
        {
            const auto blend = (float) ((readPosition - (span.end - span.fade)) / span.fade);
            const auto back = readPosition - (span.end - span.start);
            left = left * (1.0f - blend) + sourceSample (t, 0, back) * blend;
            right = right * (1.0f - blend) + sourceSample (t, 1, back) * blend;
        }

        l[i] = left;
        r[i] = right;
        pos[i] = readPosition / t.sampleRate;
        readPosition += step;

        if (span.on && readPosition >= span.end)
            readPosition -= span.end - span.start;
    }

    return i;
}

int BackingTrackPlayer::renderStretched (const backing::TrackAudio& t, float* l, float* r, double* pos, int frames, bool& finished)
{
    auto& s = stretcher->stretch;
    const auto ratio = speed.load() * t.sampleRate / renderedRate;
    s.setTransposeFactor ((float) (std::pow (2.0, semitones.load() / 12.0) * t.sampleRate / renderedRate));

    LoopSpan span;
    span.on = loopOn.load() && hasLoop();
    span.start = std::floor (loopStart.load() * t.sampleRate);
    span.end = std::floor (loopEnd.load() * t.sampleRate);
    span.fade = std::floor (juce::jmin (0.01 * t.sampleRate, (span.end - span.start) / 4.0));

    if (span.on && readPosition >= span.end + span.fade)
        readPosition = span.start;

    inputDebt += frames * ratio;
    const auto inCount = juce::jlimit (0, scratchIn.getNumSamples(), (int) std::floor (inputDebt));
    inputDebt -= inCount;
    const auto length = (double) t.audio.getNumSamples();

    for (int i = 0; i < inCount; ++i)
    {
        float left = 0.0f, right = 0.0f;

        if (span.on || readPosition < length)
        {
            left = sourceAt (t, 0, (juce::int64) readPosition);
            right = sourceAt (t, 1, (juce::int64) readPosition);

            if (span.on && readPosition >= span.end - span.fade && readPosition < span.end && span.fade > 0.0)
            {
                const auto blend = (float) ((readPosition - (span.end - span.fade)) / span.fade);
                const auto back = (juce::int64) (readPosition - (span.end - span.start));
                left = left * (1.0f - blend) + sourceAt (t, 0, back) * blend;
                right = right * (1.0f - blend) + sourceAt (t, 1, back) * blend;
            }
        }
        else if (tailLeft < 0)
        {
            // Past the end: a little silence pushes the last of the track out.
            tailLeft = s.inputLatency() + (juce::int64) std::ceil (s.outputLatency() * ratio) + 1;
        }

        scratchIn.setSample (0, i, left);
        scratchIn.setSample (1, i, right);
        readPosition += 1.0;

        if (span.on && readPosition >= span.end)
            readPosition -= span.end - span.start;

        if (tailLeft > 0)
            --tailLeft;
    }

    const float* inputs[] = { scratchIn.getReadPointer (0), scratchIn.getReadPointer (1) };
    float* outputs[] = { l, r };
    s.process (inputs, inCount, outputs, frames);

    // Where each frame is in the track: behind the input by the stretcher's latency.
    const auto behind = s.inputLatency() + s.outputLatency() * ratio;

    for (int i = 0; i < frames; ++i)
    {
        auto at = readPosition - behind - (frames - 1 - i) * ratio;

        if (span.on && at < span.start)
            at += span.end - span.start;

        pos[i] = juce::jlimit (0.0, length, at) / t.sampleRate;
    }

    if (tailLeft == 0)
        finished = true;

    return frames;
}

bool BackingTrackPlayer::pump()
{
    const std::lock_guard<std::mutex> guard (lock);

    if (track == nullptr)
        return false;

    auto gen = generation.load();

    // Speed 1 and no pitch change plays the samples as they are; otherwise
    // the stretcher is used. Moving between the two, or a new output rate,
    // starts again from what is being heard.
    if (gen == renderedGeneration)
    {
        const bool wantStretch = std::abs (speed.load() - 1.0) > 1.0e-4 || std::abs (semitones.load()) > 1.0e-4;

        if (wantStretch != stretching || ! juce::exactlyEqual (deviceRate.load(), renderedRate))
        {
            requestSeek (heardPosition.load());
            gen = generation.load();
        }
    }

    if (gen != renderedGeneration)
    {
        // The audio thread drops what is queued first.
        flushRequest.store (gen);

        if (flushDone.load() != gen)
            return false;

        renderedGeneration = gen;
        restartRendering (*track);
    }

    if (endedGeneration.load() == gen || fifo.getFreeSpace() < chunk)
        return false;

    bool finished = false;
    double positions[chunk];
    auto* l = scratchOut.getWritePointer (0);
    auto* r = scratchOut.getWritePointer (1);
    const auto made = stretching ? renderStretched (*track, l, r, positions, chunk, finished)
                                 : renderDirect (*track, l, r, positions, chunk, finished);

    int start1, size1, start2, size2;
    fifo.prepareToWrite (made, start1, size1, start2, size2);

    for (auto [start, size, from] : { std::tuple { start1, size1, 0 }, std::tuple { start2, size2, size1 } })
    {
        if (size <= 0)
            continue;

        queue.copyFrom (0, start, l + from, size);
        queue.copyFrom (1, start, r + from, size);
        std::copy (positions + from, positions + from + size, queuePositions.begin() + start);
    }

    fifo.finishedWrite (size1 + size2);

    if (finished)
        endedGeneration.store (gen);

    return made > 0;
}

//==============================================================================
void BackingTrackPlayer::process (float* left, float* right, int numSamples) noexcept
{
    const bool mono = left == right;
    const auto request = flushRequest.load();

    if (request != flushDone.load())
    {
        // Fade out quickly over what is queued, then drop the rest.
        const auto ready = fifo.getNumReady();
        const auto fadeCount = gain > 0.0f ? juce::jmin (numSamples, ready, 96) : 0;
        int start1, size1, start2, size2;
        fifo.prepareToRead (ready, start1, size1, start2, size2);

        for (int i = 0; i < fadeCount; ++i)
        {
            const auto index = i < size1 ? start1 + i : start2 + (i - size1);
            const auto g = gain * (1.0f - (float) (i + 1) / (float) fadeCount);
            const auto l = queue.getSample (0, index) * g, r = queue.getSample (1, index) * g;

            if (mono)
                left[i] += 0.5f * (l + r);
            else
            {
                left[i] += l;
                right[i] += r;
            }
        }

        fifo.finishedRead (size1 + size2);
        gain = 0.0f;
        heardPosition.store (seekTarget.load());
        flushDone.store (request);
        return;
    }

    const auto target = playing.load() ? juce::Decibels::decibelsToGain (levelDb.load()) : 0.0f;

    if (gain <= 0.0f && target <= 0.0f)
        return;

    // About 10 ms to follow a change of level, or to start and stop.
    const auto smoothing = (float) (1.0 - std::exp (-1.0 / (0.01 * deviceRate.load())));
    const auto fadeStep = (float) (2.0 / (0.005 * deviceRate.load()));
    int done = 0;

    while (done < numSamples)
    {
        const auto ready = fifo.getNumReady();

        if (ready == 0)
        {
            // Nothing left: either it played to the end, or the renderer is late.
            if (playing.load() && endedGeneration.load() == request)
            {
                playing.store (false);
                ended.store (true);
                gain = 0.0f;
            }

            break;
        }

        int start1, size1, start2, size2;
        fifo.prepareToRead (juce::jmin (ready, numSamples - done), start1, size1, start2, size2);
        int used = 0;
        bool stopped = false;

        for (auto [start, size] : { std::pair { start1, size1 }, std::pair { start2, size2 } })
        {
            for (int i = 0; i < size && ! stopped; ++i)
            {
                if (target <= 0.0f)
                {
                    // Pausing fades out in 5 ms, so little is skipped.
                    gain -= fadeStep;

                    if (gain <= 0.0f)
                    {
                        gain = 0.0f;
                        stopped = true;
                    }
                }
                else
                {
                    gain += (target - gain) * smoothing;
                }

                const auto index = start + i;
                const auto l = queue.getSample (0, index) * gain, r = queue.getSample (1, index) * gain;
                const auto o = done + used;

                if (mono)
                    left[o] += 0.5f * (l + r);
                else
                {
                    left[o] += l;
                    right[o] += r;
                }

                heardPosition.store (queuePositions[(size_t) index], std::memory_order_relaxed);
                ++used;
            }
        }

        fifo.finishedRead (used);
        done += used;

        if (stopped)
            break;
    }
}

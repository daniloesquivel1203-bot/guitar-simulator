#pragma once

#include "JamArranger.h"

#include <array>
#include <cmath>
#include <vector>

/** Tone controls for the backing band: a sound for each instrument, bass and
    treble, and how much of it goes to the room; and for the whole band, the
    room's size and level, warmth and brightness. */
namespace jam
{
struct SoundChoice
{
    const char* name;
    int program;   // General MIDI program (a kit number for the drums), or -1 for the style's own
    float drive;   // for the built-in guitar: how hard it is driven (-1 keeps the style's)
};

/** Every tone setting of the band, to save and load. */
struct BandTone
{
    std::array<int, numInstruments> sounds { -1, -1, -1, -1, -1 };
    std::array<float, numInstruments> bassDb {}, trebleDb {};
    std::array<float, numInstruments> reverb { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
    float roomSize = 0.45f, roomLevel = 1.0f, warmthDb = 0.0f, brightnessDb = 0.0f;

    juce::var toVar() const;
    static BandTone fromVar (const juce::var&);
};

/** The sounds each instrument can be switched to. The first is always the style's own. */
const std::vector<SoundChoice>& getSoundChoices (Instrument);

/** A two-band shelving EQ on a stereo pair, for one instrument or the band.
    Audio thread only; coefficients are only worked out again when a setting moves. */
class ShelfEq
{
public:
    void prepare (double newSampleRate, float lowHz, float highHz) noexcept
    {
        sampleRate = newSampleRate;
        lowFreq = lowHz;
        highFreq = highHz;
        lastLowDb = lastHighDb = 1000.0f;
        reset();
    }

    void reset() noexcept   { low = {}; high = {}; }

    /** Processes `left` and `right` in place (they may be the same buffer for mono). */
    void process (float* left, float* right, int numSamples, float lowDb, float highDb) noexcept
    {
        if (std::abs (lowDb) < 0.05f && std::abs (highDb) < 0.05f && std::abs (lastLowDb) < 0.05f && std::abs (lastHighDb) < 0.05f)
            return;

        if (! juce::exactlyEqual (lowDb, lastLowDb))
        {
            low.set (lowShelf (lowFreq, lowDb));
            lastLowDb = lowDb;
        }

        if (! juce::exactlyEqual (highDb, lastHighDb))
        {
            high.set (highShelf (highFreq, highDb));
            lastHighDb = highDb;
        }

        for (int i = 0; i < numSamples; ++i)
        {
            left[i] = high.processLeft (low.processLeft (left[i]));

            if (right != left)
                right[i] = high.processRight (low.processRight (right[i]));
        }
    }

private:
    struct Coeffs { float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0; };

    struct Biquad
    {
        Coeffs c;
        float l1 = 0, l2 = 0, r1 = 0, r2 = 0;

        void set (Coeffs n) noexcept   { c = n; }

        float run (float x, float& z1, float& z2) const noexcept
        {
            const auto y = c.b0 * x + z1;
            z1 = c.b1 * x - c.a1 * y + z2;
            z2 = c.b2 * x - c.a2 * y;
            return y;
        }

        float processLeft (float x) noexcept    { return run (x, l1, l2); }
        float processRight (float x) noexcept   { return run (x, r1, r2); }
    };

    // RBJ cookbook shelves, slope 1.
    Coeffs shelf (float freq, float db, bool isHigh) const noexcept
    {
        const auto a = std::pow (10.0, db / 40.0);
        const auto w = 2.0 * juce::MathConstants<double>::pi * juce::jmin ((double) freq, sampleRate * 0.45) / sampleRate;
        const auto cosw = std::cos (w), sinw = std::sin (w);
        const auto alpha = sinw / 2.0 * std::sqrt (2.0);
        const auto twoRootA = 2.0 * std::sqrt (a) * alpha;
        double b0, b1, b2, a0, a1, a2;

        if (isHigh)
        {
            b0 = a * ((a + 1) + (a - 1) * cosw + twoRootA);
            b1 = -2 * a * ((a - 1) + (a + 1) * cosw);
            b2 = a * ((a + 1) + (a - 1) * cosw - twoRootA);
            a0 = (a + 1) - (a - 1) * cosw + twoRootA;
            a1 = 2 * ((a - 1) - (a + 1) * cosw);
            a2 = (a + 1) - (a - 1) * cosw - twoRootA;
        }
        else
        {
            b0 = a * ((a + 1) - (a - 1) * cosw + twoRootA);
            b1 = 2 * a * ((a - 1) - (a + 1) * cosw);
            b2 = a * ((a + 1) - (a - 1) * cosw - twoRootA);
            a0 = (a + 1) + (a - 1) * cosw + twoRootA;
            a1 = -2 * ((a - 1) + (a + 1) * cosw);
            a2 = (a + 1) + (a - 1) * cosw - twoRootA;
        }

        return { (float) (b0 / a0), (float) (b1 / a0), (float) (b2 / a0), (float) (a1 / a0), (float) (a2 / a0) };
    }

    Coeffs lowShelf (float freq, float db) const noexcept    { return shelf (freq, db, false); }
    Coeffs highShelf (float freq, float db) const noexcept   { return shelf (freq, db, true); }

    double sampleRate = 48000.0;
    float lowFreq = 200.0f, highFreq = 3000.0f;
    float lastLowDb = 1000.0f, lastHighDb = 1000.0f;
    Biquad low, high;
};
}

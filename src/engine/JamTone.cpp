#include "JamTone.h"

namespace jam
{
juce::var BandTone::toVar() const
{
    auto* root = new juce::DynamicObject();
    juce::Array<juce::var> list;

    for (int i = 0; i < numInstruments; ++i)
    {
        auto* part = new juce::DynamicObject();
        part->setProperty ("sound", sounds[(size_t) i]);
        part->setProperty ("bassDb", bassDb[(size_t) i]);
        part->setProperty ("trebleDb", trebleDb[(size_t) i]);
        part->setProperty ("reverb", reverb[(size_t) i]);
        list.add (juce::var (part));
    }

    root->setProperty ("parts", list);
    root->setProperty ("roomSize", roomSize);
    root->setProperty ("roomLevel", roomLevel);
    root->setProperty ("warmthDb", warmthDb);
    root->setProperty ("brightnessDb", brightnessDb);
    return juce::var (root);
}

BandTone BandTone::fromVar (const juce::var& v)
{
    BandTone tone;

    if (! v.isObject())
        return tone;

    const auto number = [] (const juce::var& value, float fallback, float low, float high)
    {
        return value.isVoid() ? fallback : juce::jlimit (low, high, (float) (double) value);
    };

    if (const auto* list = v["parts"].getArray())
    {
        for (int i = 0; i < numInstruments && i < list->size(); ++i)
        {
            const auto& part = list->getReference (i);
            tone.sounds[(size_t) i] = part["sound"].isVoid() ? -1 : juce::jlimit (-1, 127, (int) part["sound"]);
            tone.bassDb[(size_t) i] = number (part["bassDb"], 0.0f, -12.0f, 12.0f);
            tone.trebleDb[(size_t) i] = number (part["trebleDb"], 0.0f, -12.0f, 12.0f);
            tone.reverb[(size_t) i] = number (part["reverb"], 1.0f, 0.0f, 3.0f);
        }
    }

    tone.roomSize = number (v["roomSize"], 0.45f, 0.0f, 1.0f);
    tone.roomLevel = number (v["roomLevel"], 1.0f, 0.0f, 3.0f);
    tone.warmthDb = number (v["warmthDb"], 0.0f, -12.0f, 12.0f);
    tone.brightnessDb = number (v["brightnessDb"], 0.0f, -12.0f, 12.0f);
    return tone;
}

const std::vector<SoundChoice>& getSoundChoices (Instrument instrument)
{
    static const std::vector<SoundChoice> drums {
        { "Style's kit", -1, -1.0f }, { "Standard kit", 0, -1.0f }, { "Room kit", 8, -1.0f },
        { "Power kit", 16, -1.0f },   { "Jazz kit", 32, -1.0f },    { "Brush kit", 40, -1.0f },
        { "Electronic kit", 24, -1.0f },
    };
    static const std::vector<SoundChoice> bass {
        { "Style's bass", -1, -1.0f }, { "Finger bass", 33, -1.0f }, { "Pick bass", 34, -1.0f },
        { "Fretless bass", 35, -1.0f }, { "Upright bass", 32, -1.0f }, { "Synth bass", 38, -1.0f },
    };
    static const std::vector<SoundChoice> guitar {
        { "Style's guitar", -1, -1.0f }, { "Clean", 27, 0.0f },      { "Jazz", 26, 0.0f },
        { "Crunch", 29, 0.4f },          { "Overdrive", 29, 0.7f },  { "Distortion", 30, 1.0f },
        { "Acoustic", 25, 0.0f },
    };
    static const std::vector<SoundChoice> keys {
        { "Style's piano", -1, -1.0f }, { "Grand piano", 0, -1.0f }, { "Bright piano", 1, -1.0f },
        { "Electric piano", 4, -1.0f }, { "Electric piano 2", 5, -1.0f }, { "Clavinet", 7, -1.0f },
    };
    static const std::vector<SoundChoice> organ {
        { "Style's organ", -1, -1.0f }, { "Drawbar organ", 16, -1.0f }, { "Percussive organ", 17, -1.0f },
        { "Rock organ", 18, -1.0f },    { "Strings", 48, -1.0f },       { "Synth pad", 89, -1.0f },
    };

    switch (instrument)
    {
        case Instrument::drums:  return drums;
        case Instrument::bass:   return bass;
        case Instrument::guitar: return guitar;
        case Instrument::keys:   return keys;
        case Instrument::organ:  return organ;
    }

    return drums;
}
}

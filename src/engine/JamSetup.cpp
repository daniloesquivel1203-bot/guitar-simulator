#include "JamSetup.h"

namespace jam
{
juce::String JamSetup::toJson() const
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("version", 1);
    root->setProperty ("style", (int) style);
    root->setProperty ("keyRoot", key.root);
    root->setProperty ("minor", key.mode == Mode::minor);
    root->setProperty ("bpm", bpm);
    root->setProperty ("countIn", countIn);
    root->setProperty ("masterDb", masterDb);
    root->setProperty ("feel", feel);
    root->setProperty ("tone", tone.toVar());

    if (backingLoopPath.isNotEmpty())
    {
        auto* loop = new juce::DynamicObject();
        loop->setProperty ("file", backingLoopPath);
        loop->setProperty ("bars", backingLoopBars);
        loop->setProperty ("levelDb", backingLoopDb);
        loop->setProperty ("on", backingLoopOn);
        root->setProperty ("backingLoop", juce::var (loop));
    }

    juce::Array<juce::var> list;

    for (const auto& section : sections)
    {
        auto* item = new juce::DynamicObject();
        item->setProperty ("name", section.name);
        item->setProperty ("chords", progressionToString (section.chords));
        list.add (juce::var (item));
    }

    root->setProperty ("sections", list);

    juce::Array<juce::var> mixList;

    for (int i = 0; i < numInstruments; ++i)
    {
        auto* part = new juce::DynamicObject();
        part->setProperty ("levelDb", levelsDb[(size_t) i]);
        part->setProperty ("on", on[(size_t) i]);
        mixList.add (juce::var (part));
    }

    root->setProperty ("mix", mixList);
    return juce::JSON::toString (juce::var (root));
}

bool JamSetup::fromJson (const juce::String& text, JamSetup& result)
{
    const auto root = juce::JSON::parse (text);

    if (! root.isObject() || ! root["sections"].isArray())
        return false;

    JamSetup setup;
    setup.style = (Style) juce::jlimit (0, numStyles - 1, (int) root["style"]);
    setup.key.root = juce::jlimit (0, 11, (int) root["keyRoot"]);
    setup.key.mode = (bool) root["minor"] ? Mode::minor : Mode::major;
    setup.bpm = root.hasProperty ("bpm") ? (double) root["bpm"] : 100.0;
    setup.countIn = root.hasProperty ("countIn") ? (bool) root["countIn"] : true;
    setup.masterDb = root.hasProperty ("masterDb") ? (float) (double) root["masterDb"] : -6.0f;
    setup.tone = BandTone::fromVar (root["tone"]);
    setup.feel = root.hasProperty ("feel") ? juce::jlimit (0.0f, 1.0f, (float) (double) root["feel"]) : 0.5f;

    if (const auto loop = root["backingLoop"]; loop.isObject())
    {
        setup.backingLoopPath = loop["file"].toString();
        setup.backingLoopBars = juce::jlimit (0, 64, (int) loop["bars"]);
        setup.backingLoopDb = loop.hasProperty ("levelDb") ? (float) (double) loop["levelDb"] : -6.0f;
        setup.backingLoopOn = loop.hasProperty ("on") ? (bool) loop["on"] : true;
    }

    for (const auto& item : *root["sections"].getArray())
    {
        auto chords = progressionFromString (item["chords"].toString());

        if (! chords.empty())
            setup.sections.push_back ({ item["name"].toString().substring (0, 24), std::move (chords) });
    }

    if (setup.sections.empty())
        return false;

    if (const auto* mixList = root["mix"].getArray(); mixList != nullptr)
    {
        for (int i = 0; i < numInstruments && i < mixList->size(); ++i)
        {
            const auto& part = mixList->getReference (i);
            setup.levelsDb[(size_t) i] = (float) (double) part["levelDb"];
            setup.on[(size_t) i] = (bool) part["on"];
        }
    }

    result = std::move (setup);
    return true;
}

juce::File JamSetup::getFolder()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
        .getChildFile ("Guitar Simulator")
        .getChildFile ("Jams");
}

juce::StringArray JamSetup::listSaved()
{
    juce::StringArray names;

    for (const auto& file : getFolder().findChildFiles (juce::File::findFiles, false, "*.jam"))
        names.add (file.getFileNameWithoutExtension());

    names.sortNatural();
    return names;
}

juce::File JamSetup::fileFor (const juce::String& name)
{
    return getFolder().getChildFile (cleanName (name) + ".jam");
}

juce::String JamSetup::cleanName (const juce::String& name)
{
    return juce::File::createLegalFileName (name.trim()).trim().substring (0, 60);
}
}

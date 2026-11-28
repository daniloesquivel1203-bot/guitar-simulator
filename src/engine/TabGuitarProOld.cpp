// Reader for the binary Guitar Pro 3, 4 and 5 formats (.gp3, .gp4, .gp5).
//
// The layout follows the publicly documented format, as read by open-source
// tab readers such as alphaTab and TuxGuitar. Everything is read in order;
// whatever the app does not use (chord diagrams, lyrics, page setup, effects
// it cannot play) is read and skipped so the position stays right.

#include "TabFile.h"

#include <algorithm>
#include <array>

namespace tab
{
namespace
{
    struct ReadPastEnd {};

    class Reader
    {
    public:
        Reader (const juce::uint8* d, size_t n) : data (d), size (n) {}

        juce::uint8 u8()
        {
            if (pos >= size)
                throw ReadPastEnd();

            return data[pos++];
        }

        int s8()     { return (int) (juce::int8) u8(); }
        bool flag()  { return u8() != 0; }

        int i16()
        {
            const int lo = u8(), hi = u8();
            return (int) (juce::int16) (juce::uint16) (lo | (hi << 8));
        }

        int i32()
        {
            juce::uint32 v = 0;

            for (int i = 0; i < 4; ++i)
                v |= (juce::uint32) u8() << (8 * i);

            return (int) v;
        }

        void skip (size_t n)
        {
            if (pos + n > size)
                throw ReadPastEnd();

            pos += n;
        }

        juce::String chars (int length)
        {
            if (length < 0 || pos + (size_t) length > size)
                throw ReadPastEnd();

            // Old Guitar Pro files use the Windows Western code page; the
            // first 256 Unicode code points match it closely enough for names.
            juce::String s;

            for (int i = 0; i < length; ++i)
                if (const auto c = data[pos + (size_t) i]; c != 0)
                    s += (juce::juce_wchar) c;

            pos += (size_t) length;
            return s.trim();
        }

        /** A byte with the length, then the text, padded to `fieldSize`. */
        juce::String byteLengthString (int fieldSize)
        {
            const int length = u8();
            const auto s = chars (juce::jmin (length, fieldSize));

            if (length < fieldSize)
                skip ((size_t) (fieldSize - length));

            return s;
        }

        /** An int (ignored), then a byte with the length, then the text. */
        juce::String intUnusedString()   { skip (4); return chars (u8()); }

        /** An int with the length, then the text. */
        juce::String intString()         { return chars (i32()); }

        /** An int with the length + 1, a byte, then the text. */
        juce::String intByteString()
        {
            const int length = i32() - 1;
            u8();
            return chars (juce::jmax (0, length));
        }

        void colour()   { skip (4); }

        const juce::uint8* data;
        size_t size;
        size_t pos = 0;
    };

    struct OldTrack
    {
        std::vector<int> tuningHighToLow;
        std::array<int, 7> lastFret {};
    };

    class GuitarProReader
    {
    public:
        explicit GuitarProReader (Reader& r) : in (r) {}

        LoadResult read()
        {
            LoadResult result;
            song = &result.song;

            const auto versionText = in.byteLengthString (30);

            if (! versionText.startsWith ("FICHIER GUITAR PRO v"))
            {
                result.error = "This is not a Guitar Pro 3, 4 or 5 file.";
                return result;
            }

            const auto number = versionText.fromFirstOccurrenceOf ("v", false, false);
            version = 100 * number.upToFirstOccurrenceOf (".", false, false).getIntValue()
                      + number.fromFirstOccurrenceOf (".", false, false).getIntValue();

            if (version < 300 || version >= 600)
            {
                result.error = "Guitar Pro version " + number + " isn't supported.";
                return result;
            }

            readInformation();

            if (version < 500)
                in.u8();   // triplet feel for the whole song

            if (version >= 400)
                readLyrics();

            if (version >= 510)
                in.skip (19);   // master volume, effect and equaliser

            if (version >= 500)
            {
                readPageSetup();
                in.intByteString();   // tempo name
            }

            song->initialBpm = juce::jmax (1, in.i32());

            if (version >= 510)
                in.u8();   // hide tempo

            in.i32();   // key

            if (version >= 400)
                in.u8();   // octave

            readChannels();

            if (version >= 500)
                in.skip (19 * 2 + 4);   // coda, segno and other jump positions

            const int numBars = in.i32();
            const int numTracks = in.i32();

            if (numBars <= 0 || numBars > 10000 || numTracks <= 0 || numTracks > 128)
            {
                result.error = "The file says it has " + juce::String (numBars) + " bars and "
                               + juce::String (numTracks) + " tracks, which can't be right.";
                return result;
            }

            for (int i = 0; i < numBars; ++i)
                readMasterBar();

            for (int i = 0; i < numTracks; ++i)
                readTrack();

            for (auto& t : song->tracks)
                t.bars.resize ((size_t) numBars);

            for (int b = 0; b < numBars; ++b)
                for (int t = 0; t < numTracks; ++t)
                    readBar (t, b);

            for (auto& mb : song->masterBars)
                std::sort (mb.tempoChanges.begin(), mb.tempoChanges.end(),
                           [] (const TempoChange& x, const TempoChange& y) { return x.position < y.position; });

            return result;
        }

    private:
        void readInformation()
        {
            song->title = in.intUnusedString();
            in.intUnusedString();                  // subtitle
            song->artist = in.intUnusedString();
            in.intUnusedString();                  // album
            in.intUnusedString();                  // words

            if (version >= 500)
                in.intUnusedString();              // music

            in.intUnusedString();                  // copyright
            in.intUnusedString();                  // tabbed by
            in.intUnusedString();                  // instructions

            const int noticeLines = in.i32();

            for (int i = 0; i < noticeLines; ++i)
                in.intUnusedString();
        }

        void readLyrics()
        {
            in.i32();   // track

            for (int i = 0; i < 5; ++i)
            {
                in.i32();   // starting bar
                in.intString();
            }
        }

        void readPageSetup()
        {
            in.skip (28);   // page size and margins
            in.i16();       // which header and footer lines show

            for (int i = 0; i < 10; ++i)
                in.intByteString();
        }

        void readChannels()
        {
            for (auto& program : channelPrograms)
            {
                program = in.i32();
                in.skip (8);   // volume, balance, chorus, reverb, phaser, tremolo, padding
            }
        }

        void readMasterBar()
        {
            MasterBar mb;
            const auto* previous = song->masterBars.empty() ? nullptr : &song->masterBars.back();

            if (previous != nullptr)
            {
                mb.numerator = previous->numerator;
                mb.denominator = previous->denominator;
            }

            const int flags = in.u8();

            if (flags & 0x01)  mb.numerator = juce::jmax (1, (int) in.u8());
            if (flags & 0x02)  mb.denominator = juce::jmax (1, (int) in.u8());

            mb.repeatStart = (flags & 0x04) != 0;

            if (flags & 0x08)
                mb.repeatCount = juce::jmax (2, in.u8() + (version >= 500 ? 0 : 1));

            if ((flags & 0x10) && version < 500)
            {
                // Older files store the highest ending number; the bar takes
                // every ending up to it not already used in this repeat.
                int used = 0;

                for (auto it = song->masterBars.rbegin(); it != song->masterBars.rend(); ++it)
                {
                    if ((it->repeatCount > 0 && &*it != previous) || it->repeatStart)
                        break;

                    used |= it->endings;
                }

                const int highest = in.u8();

                for (int i = 0; i < 8; ++i)
                    if (highest > i && (used & (1 << i)) == 0)
                        mb.endings |= 1 << i;
            }

            if (flags & 0x20)
            {
                mb.section = in.intByteString();
                in.colour();
            }

            if (flags & 0x40)
                in.skip (2);   // key signature

            if (version >= 500)
            {
                if (flags & 0x03)
                    in.skip (4);   // beaming

                mb.endings = in.u8();
                in.u8();   // triplet feel
                in.u8();
            }

            mb.length = mb.numerator * 4.0 / mb.denominator;
            song->masterBars.push_back (mb);
        }

        void readTrack()
        {
            Track track;
            OldTrack old;

            const int flags = in.u8();
            track.name = in.byteLengthString (40);
            track.percussion = (flags & 0x01) != 0;

            const int numStrings = in.i32();

            for (int i = 0; i < 7; ++i)
            {
                const int pitch = in.i32();

                if (i < numStrings)
                    old.tuningHighToLow.push_back (pitch);
            }

            in.i32();   // port
            const int channel = in.i32() - 1;
            in.i32();   // effect channel
            in.i32();   // fret count
            track.capo = in.i32();
            in.colour();

            if (version >= 500)
                in.skip (2 + 43);   // display flags, auto let-ring/brush, sound settings

            if (version >= 510)
            {
                in.skip (4);
                in.intByteString();
                in.intByteString();
            }

            if (channel >= 0 && channel < (int) channelPrograms.size())
            {
                track.midiProgram = juce::jlimit (0, 127, channelPrograms[(size_t) channel]);

                if (channel % 16 == 9)
                    track.percussion = true;
            }

            if (! track.percussion)
                track.tuning.assign (old.tuningHighToLow.rbegin(), old.tuningHighToLow.rend());

            if (track.name.isEmpty())
                track.name = "Track " + juce::String (song->tracks.size() + 1);

            song->tracks.push_back (std::move (track));
            oldTracks.push_back (std::move (old));
        }

        void readBar (int trackIndex, int barIndex)
        {
            int voices = 1;

            if (version >= 500)
            {
                in.u8();
                voices = 2;
            }

            auto& bar = song->tracks[(size_t) trackIndex].bars[(size_t) barIndex];

            for (int v = 0; v < voices; ++v)
            {
                const int numBeats = in.i32();

                if (numBeats < 0 || numBeats > 4096)
                    throw ReadPastEnd();

                double position = 0.0;

                for (int i = 0; i < numBeats; ++i)
                    position += readBeat (trackIndex, barIndex, bar, position);
            }

            mergeVoices (bar);
        }

        /** Reads one beat and returns its length in beats. */
        double readBeat (int trackIndex, int barIndex, Bar& bar, double position)
        {
            auto& track = song->tracks[(size_t) trackIndex];
            auto& old = oldTracks[(size_t) trackIndex];

            const int flags = in.u8();
            bool empty = false;

            if (flags & 0x40)
                empty = (in.u8() & 0x02) == 0;

            const int durationCode = juce::jlimit (-2, 6, in.s8());
            double length = 4.0 / (double) (1 << (durationCode + 2));

            if (flags & 0x01)
                length *= 1.5;

            if (flags & 0x20)
            {
                const int tuplet = in.i32();
                int den = 1;

                switch (tuplet)
                {
                    case 3:                                  den = 2; break;
                    case 5: case 6: case 7:                  den = 4; break;
                    case 9: case 10: case 11: case 12: case 13:  den = 8; break;
                    default:                                 break;
                }

                if (den > 1)
                    length = length * den / tuplet;
            }

            if (flags & 0x02)  readChord();
            if (flags & 0x04)  in.intUnusedString();   // text

            if (flags & 0x08)  readBeatEffects();

            if (flags & 0x10)
                if (const int bpm = readMixTable(); bpm > 0)
                {
                    auto& mb = song->masterBars[(size_t) barIndex];
                    mb.tempoChanges.push_back ({ juce::jlimit (0.0, 1.0, position / mb.length), (double) bpm });
                }

            Beat beat;
            beat.position = position;
            beat.length = length;

            const int stringFlags = in.u8();

            for (int i = 6; i >= 0; --i)
            {
                if ((stringFlags & (1 << i)) == 0)
                    continue;

                const int fromTop = 6 - i;   // 0 = the highest string
                auto note = readNote (old, fromTop);

                if (fromTop >= (int) old.tuningHighToLow.size() && ! track.percussion)
                    continue;

                if (track.percussion)
                {
                    note.string = -1;
                    note.midiNote = juce::jlimit (0, 127, note.fret);
                    note.fret = 0;
                }
                else
                {
                    note.string = (int) old.tuningHighToLow.size() - 1 - fromTop;
                    note.midiNote = old.tuningHighToLow[(size_t) fromTop] + note.fret + track.capo;
                }

                beat.notes.push_back (note);
            }

            if (version >= 500)
                if (in.i16() & 0x800)
                    in.u8();

            if (! empty || ! beat.notes.empty())
                bar.beats.push_back (std::move (beat));

            return length;
        }

        Note readNote (OldTrack& old, int fromTop)
        {
            Note note;
            const int flags = in.u8();
            bool hasFret = false;

            if (flags & 0x20)
            {
                const int type = in.u8();
                note.dead = type == 3;
                note.tiedFromPrevious = type == 2;
            }

            if ((flags & 0x01) && version < 500)
                in.skip (2);   // old per-note duration

            if (flags & 0x10)
                in.u8();   // dynamics

            if (flags & 0x20)
            {
                note.fret = juce::jlimit (0, 127, in.s8());
                hasFret = true;
            }

            if (flags & 0x80)
                in.skip (2);   // fingering

            if (version >= 500)
            {
                if (flags & 0x01)
                    in.skip (8);   // duration percentage

                in.u8();
            }

            if (flags & 0x08)
                readNoteEffects (note);

            // A tied note carries on the fret it is tied to.
            if (fromTop >= 0 && fromTop < 7)
            {
                if (note.tiedFromPrevious || ! hasFret)
                    note.fret = old.lastFret[(size_t) fromTop];
                else
                    old.lastFret[(size_t) fromTop] = note.fret;
            }

            return note;
        }

        void readNoteEffects (Note& note)
        {
            const int flags = in.u8();
            const int flags2 = version >= 400 ? in.u8() : 0;

            if (flags & 0x01)  readBendPoints();

            if (flags & 0x10)
            {
                in.skip (4);   // grace note: fret, dynamics, transition, duration

                if (version >= 500)
                    in.u8();
            }

            if (flags2 & 0x04)  in.u8();   // tremolo picking speed
            if (flags2 & 0x08)  in.u8();   // slide

            if (flags2 & 0x10)
            {
                const int type = in.u8();

                if (version >= 500 && type == 2)
                    in.skip (3);
                else if (version >= 500 && type == 3)
                    in.u8();
            }

            if (flags2 & 0x20)  in.skip (2);   // trill

            note.palmMuted = (flags2 & 0x02) != 0;
        }

        void readBendPoints()
        {
            in.u8();    // type
            in.i32();   // value
            const int points = in.i32();

            if (points < 0 || points > 1000)
                throw ReadPastEnd();

            in.skip ((size_t) points * 9);
        }

        void readChord()
        {
            if (version >= 500)
            {
                in.skip (17);
                in.byteLengthString (21);
                in.skip (4 + 4 + 7 * 4 + 1 + 5 + 26);
                return;
            }

            if (in.u8() != 0)
            {
                if (version >= 400)
                {
                    in.skip (16);
                    in.byteLengthString (21);
                    in.skip (4 + 4 + 7 * 4 + 1 + 5 + 26);
                }
                else
                {
                    in.skip (25);
                    in.byteLengthString (34);
                    in.skip (4 + 6 * 4 + 36);
                }

                return;
            }

            const int strings = version >= 406 ? 7 : 6;
            in.intByteString();   // name

            if (in.i32() > 0)     // first fret: the diagram follows only when set
                in.skip ((size_t) strings * 4);
        }

        void readBeatEffects()
        {
            const int flags = in.u8();
            const int flags2 = version >= 400 ? in.u8() : 0;

            if (flags & 0x20)
            {
                in.u8();   // tap, slap or pop

                if (version < 400)
                    in.skip (4);
            }

            if (flags2 & 0x04)
                readBendPoints();   // tremolo bar

            if (flags & 0x40)
                in.skip (2);   // strum up and down

            if (flags2 & 0x02)
                in.u8();   // pick stroke
        }

        /** Returns the new tempo, or -1 when the mix table does not change it. */
        int readMixTable()
        {
            in.s8();   // instrument

            if (version >= 500)
                in.skip (16);

            const int volume = in.s8(), balance = in.s8(), chorus = in.s8();
            const int reverb = in.s8(), phaser = in.s8(), tremolo = in.s8();

            if (version >= 500)
                in.intByteString();   // tempo name

            const int bpm = in.i32();

            for (int v : { volume, balance, chorus, reverb, phaser, tremolo })
                if (v >= 0)
                    in.u8();   // how long the change takes

            if (bpm >= 0)
            {
                in.u8();

                if (version >= 510)
                    in.u8();
            }

            if (version >= 400)
                in.u8();

            if (version >= 500)
                in.u8();   // wah

            if (version >= 510)
            {
                in.intByteString();
                in.intByteString();
            }

            return bpm;
        }

        Reader& in;
        Song* song = nullptr;
        int version = 0;
        std::array<int, 64> channelPrograms {};
        std::vector<OldTrack> oldTracks;
    };
}

LoadResult parseGuitarProBinary (const void* data, size_t size)
{
    Reader reader (static_cast<const juce::uint8*> (data), size);

    try
    {
        auto result = GuitarProReader (reader).read();

        if (result.ok() && result.song.isEmpty())
            result.error = "The file has no tracks or bars.";

        return result;
    }
    catch (const ReadPastEnd&)
    {
        LoadResult r;
        r.error = "The Guitar Pro file ended early or is damaged, so it couldn't be read.";
        return r;
    }
}
}

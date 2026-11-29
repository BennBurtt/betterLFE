// Offline file analysis, app side: finds the reels among the chosen files
// (one multichannel file, or one mono file per channel), reads their timecode
// (BWF time reference) and runs core/OfflineAnalysis on a background thread.

#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "ChannelFormats.h"
#include "Lang.h"
#include "../core/ChannelGuess.h"
#include "../core/ChannelMetadata.h"
#include "../core/DeliverableChecks.h"
#include "../core/OfflineAnalysis.h"

#include <atomic>
#include <map>
#include <memory>

namespace subguard
{

struct ReelSource
{
    juce::String name;
    juce::Array<juce::File> files;
    std::array<int, 4> file { { -1, -1, -1, -1 } };       // L, C, R, LFE: which file
    std::array<int, 4> channel { { -1, -1, -1, -1 } };    // and which channel in it
    std::vector<std::vector<std::string>> labels;           // each file's channels by name, for the deliverable checks
    juce::String channels;                                  // how they were found, for the report
    int numChannels = 0;                                    // one multichannel file: its channel count
    bool assumed = false;                                   // L, C, R, LFE not settled by the file's own metadata: ask
    juce::String why;                                       // why the user is asked (shown in the dialog)

    /** For the report: which channel of the file each one is. */
    juce::String assignment() const
    {
        const char* names[] = { "L", "C", "R", "LFE" };
        juce::StringArray parts;

        for (int c = 0; c < 4; ++c)
            parts.add (juce::String (names[c]) + " = " + (channel[(size_t) c] >= 0 ? tr ("ch. ") + juce::String (channel[(size_t) c] + 1) : juce::String ("-")));

        return parts.joinIntoString (", ");
    }

    /** The chosen files as reels. Mono files named ..._L, ..._C, ..._R, ..._LFE (or . - space) are put together. */
    static std::vector<ReelSource> fromFiles (const juce::Array<juce::File>& chosen, const ChannelFormat& format)
    {
        std::vector<ReelSource> reels;
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();

        // The channel a mono file is named after, if any
        juce::String lastToken;
        const auto labelOf = [&lastToken] (const juce::String& stem, juce::String& prefix) -> int
        {
            const int cut = juce::jmax (stem.lastIndexOfChar ('_'), stem.lastIndexOfChar ('.'), stem.lastIndexOfChar ('-'), stem.lastIndexOfChar (' '));

            if (cut <= 0)
                return -1;

            const auto token = stem.substring (cut + 1).trim().toUpperCase();
            prefix = stem.substring (0, cut).trim();
            lastToken = token;
            const char* names[4][3] = { { "L", "LEFT", "" }, { "C", "CENTER", "CENTRE" }, { "R", "RIGHT", "" }, { "LFE", "SW", "SUB" } };

            for (int c = 0; c < 4; ++c)
                for (const char* n : names[c])
                    if (*n != 0 && token == n)
                        return c;

            // Surrounds and heights: 4, put in the reel for the deliverable checks, not analysed
            for (const char* n : { "LS", "RS", "LSS", "RSS", "LSR", "RSR", "LRS", "RRS", "LB", "RB", "LW", "RW", "CS", "BS",
                                   "LTF", "RTF", "LTM", "RTM", "LTR", "RTR", "LTB", "RTB", "LTS", "RTS", "TS", "VOG" })
                if (token == n)
                    return 4;

            return -1;
        };

        std::map<juce::String, int> groups;

        for (const auto& f : chosen)
        {
            std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));

            if (reader == nullptr)
                continue;

            juce::String prefix;
            const int label = reader->numChannels == 1 ? labelOf (f.getFileNameWithoutExtension(), prefix) : -1;

            if (label >= 0)
            {
                // A mono file of a set: joins the reel of its prefix
                auto it = groups.find (prefix.toLowerCase());
                int index;

                if (it == groups.end())
                {
                    index = (int) reels.size();
                    groups[prefix.toLowerCase()] = index;
                    ReelSource r;
                    r.name = prefix;
                    reels.push_back (r);
                }
                else
                {
                    index = it->second;
                }

                auto& r = reels[(size_t) index];

                const char* standard[] = { "L", "C", "R", "LFE" };
                r.labels.push_back ({ label < 4 ? std::string (standard[label]) : lastToken.toStdString() });

                if (label < 4)
                {
                    r.file[(size_t) label] = r.files.size();
                    r.channel[(size_t) label] = 0;
                }

                r.files.add (f);
                continue;
            }

            // One file with every channel: the chosen format if it has the same count, else the WAV order (L R C LFE ...)
            ReelSource r;
            r.name = f.getFileNameWithoutExtension();
            r.files.add (f);
            const int n = (int) reader->numChannels;
            std::array<int, 4> map { { -1, -1, -1, -1 } };
            r.numChannels = n;

            // What the file itself declares: ADM, iXML, then the WAV channel mask (core/ChannelMetadata).
            // Read from the file, not from the reader's layout, which falls back on a default order
            // when the file declares none.
            const bool french = currentLanguage() == Language::french;
            const auto declared = ChannelMetadata::decide (ChannelMetadata::read (f.getFullPathName().toStdString(), n), n, french);
            bool fromFile = declared.settled;
            const bool proposed = ! declared.settled && ! declared.conflict.empty();

            // What each channel carries (core/ChannelGuess), over the first three minutes: the LFE has
            // almost nothing above 120 Hz, L and R are the most alike pair, C the most alike to L + R
            ChannelGuess::Result guessed;
            juce::String evidence;

            if (n >= 4)
            {
                ChannelGuess guess (n, reader->sampleRate);
                const auto total = (juce::int64) std::min ((double) reader->lengthInSamples, 180.0 * reader->sampleRate);
                juce::AudioBuffer<float> block (n, 8192);
                std::vector<float> interleaved ((size_t) n * 8192);

                for (juce::int64 at = 0; at < total; at += 8192)
                {
                    const int count = (int) std::min ((juce::int64) 8192, total - at);
                    reader->read (&block, 0, count, at, true, true);

                    for (int i = 0; i < count; ++i)
                        for (int c = 0; c < n; ++c)
                            interleaved[(size_t) i * (size_t) n + (size_t) c] = block.getSample (c, i);

                    guess.add (interleaved.data(), count);
                }

                guessed = guess.result (french);
                evidence = tr ("From what each channel carries: ") + juce::String (guessed.why) + "\n";

                for (size_t c = 0; c < guessed.channels.size(); ++c)
                    evidence += tr ("ch. ") + juce::String ((int) c + 1) + ": " + juce::String (guessed.channels[c].rmsDb, 1) + " dBFS, "
                                + juce::String (juce::roundToInt (100.0 * guessed.channels[c].lowShare)) + tr (" % under 120 Hz") + "\n";
            }

            // The declaration must agree with the content; if not, the user decides, with both in view
            if (fromFile && guessed.confident && ! ChannelGuess::agrees (guessed, declared.channel))
            {
                fromFile = false;
                map = guessed.proposal;
                r.assumed = true;
                r.why = tr ("The file's ") + juce::String (declared.source) + tr (" and its content disagree. Proposed: what the content shows.\n") + evidence;
                r.channels = juce::String (n) + tr (" channels, assigned by hand");
            }

            // The channels' names: the chosen format's, else the WAV order
            {
                const char* wavOrder[] = { "L", "R", "C", "LFE", "Ls", "Rs", "Lb", "Rb", "Lw", "Rw", "Ltf", "Rtf", "Ltr", "Rtr", "Ltm", "Rtm" };
                std::vector<std::string> names;

                for (int ch = 0; ch < n; ++ch)
                {
                    if ((fromFile || proposed) && ! declared.names[(size_t) ch].empty())
                        names.push_back (declared.names[(size_t) ch]);
                    else if (n == (int) format.channels.size())
                        names.push_back (format.channels[(size_t) ch]);
                    else if (n == 1)
                        names.push_back ("C");
                    else if (n <= 3)
                        names.push_back (ch == 0 ? "L" : ch == 1 ? "R" : "C");
                    else
                        names.push_back (ch < 16 ? wavOrder[ch] : "ch " + std::to_string (ch + 1));
                }

                r.labels.push_back (names);
            }

            if (r.assumed)
            {
                // Declaration and content disagree: settled above, the user is asked
            }
            else if (fromFile)
            {
                map = declared.channel;
                r.channels = tr ("channels from the file's ") + juce::String (declared.source)
                             + (guessed.confident ? tr (", confirmed by their content") : juce::String());
            }
            else if (proposed)
            {
                // Two declarations in the file disagree: the content proposes, the user decides
                map = guessed.confident ? guessed.proposal : declared.channel;
                r.assumed = true;
                r.why = tr ("The file's metadata disagree: ") + juce::String (declared.conflict) + "\n" + evidence;
                r.channels = juce::String (n) + tr (" channels, assigned by hand");
            }
            else if (n >= 4 && guessed.confident)
            {
                // The file names no channel: the content proposes, the user confirms
                map = guessed.proposal;
                r.assumed = true;
                r.why = tr ("The file does not say which channel is which (no ADM, iXML or channel mask). Proposed from the content:\n") + evidence;
                r.channels = juce::String (n) + tr (" channels, assigned by hand");
            }
            else if (n == (int) format.channels.size() && n > 2)
            {
                // The file names no channel and the content is not clear: the chosen format is only a proposal
                map = format.analysisIndices();
                r.assumed = true;
                r.why = tr ("The file does not say which channel is which (no ADM, iXML or channel mask). Proposed: the order of ") + format.name + ".\n" + evidence;
                r.channels = juce::String (n) + tr (" channels, assigned by hand");
            }
            else if (n == 1)
            {
                map = { { -1, 0, -1, -1 } };
                r.channels = tr ("one channel, taken as C");
            }
            else if (n == 2)
            {
                map = { { 0, -1, 1, -1 } };
                r.channels = tr ("two channels, taken as L and R");
            }
            else
            {
                // Nothing says where the screen channels are: a proposal, which the user is asked to confirm
                map = n == 3 ? std::array<int, 4> { { 0, 2, 1, -1 } } : std::array<int, 4> { { 0, 2, 1, 3 } };
                r.assumed = true;
                r.why = tr ("The file does not say which channel is which (no ADM, iXML or channel mask).");
                r.channels = juce::String (n) + tr (" channels, assigned by hand");
            }

            for (int c = 0; c < 4; ++c)
                if (map[(size_t) c] >= 0 && map[(size_t) c] < n)
                {
                    r.file[(size_t) c] = 0;
                    r.channel[(size_t) c] = map[(size_t) c];
                }

            reels.push_back (r);
        }

        for (auto& r : reels)
            if (r.channels.isEmpty())
            {
                juce::StringArray found;
                const char* names[] = { "L", "C", "R", "LFE" };

                for (int c = 0; c < 4; ++c)
                    if (r.file[(size_t) c] >= 0)
                        found.add (names[c]);


                r.channels = tr ("one file per channel: ") + found.joinIntoString (", ");
            }

        return reels;
    }
};

/** Runs the reels one after the other on its own thread. */
class OfflineJob : public juce::Thread
{
public:
    OfflineJob (std::vector<ReelSource> sourcesToRun, const ReelSettings& settingsToUse)
        : juce::Thread ("SubGUARD offline analysis"), sources (std::move (sourcesToRun)), settings (settingsToUse)
    {
        formats.registerBasicFormats();
    }

    ~OfflineJob() override      { stopThread (10000); }

    std::atomic<int> reel { 0 };
    std::atomic<double> fraction { 0.0 };
    std::atomic<bool> finished { false };
    std::vector<ReelReport> reports;            // read once finished
    int numReels() const                        { return (int) sources.size(); }
    juce::String reelName (int i) const         { return i >= 0 && i < numReels() ? sources[(size_t) i].name : juce::String(); }

    void run() override
    {
        for (size_t i = 0; i < sources.size() && ! threadShouldExit(); ++i)
        {
            reel.store ((int) i);
            fraction.store (0.0);
            reports.push_back (runReel (sources[i], (int) i));
        }

        finished.store (true);
    }

private:
    ReelReport runReel (const ReelSource& src, int index)
    {
        std::vector<std::unique_ptr<juce::AudioFormatReader>> readers;

        for (const auto& f : src.files)
            readers.emplace_back (formats.createReaderFor (f));

        ReelReport failed;
        failed.name = src.name.toStdString();

        if (readers.empty() || std::any_of (readers.begin(), readers.end(), [] (const auto& r) { return r == nullptr; }))
        {
            failed.channels = tr ("could not be read").toStdString();
            return failed;
        }

        const double rate = readers[0]->sampleRate;
        long long length = readers[0]->lengthInSamples;

        for (const auto& r : readers)
            length = juce::jmin (length, (long long) r->lengthInSamples);

        // Timecode of the first sample: the BWF time reference, else the reel number in hours (reel 1 at 01:00:00:00)
        double start = (double) (index + 1) * 3600.0;
        juce::String tcSource = tr ("no time reference in the file: reel ") + juce::String (index + 1) + tr (" put at ") + juce::String (index + 1) + ":00:00:00";
        const auto reference = readers[0]->metadataValues.getValue (juce::WavAudioFormat::bwavTimeReference, {});

        if (reference.isNotEmpty() && rate > 0.0)
        {
            start = (double) reference.getLargeIntValue() / rate;
            tcSource = tr ("timecode from the BWF time reference");
        }
        else
        {
            const auto number = src.name.toLowerCase().fromLastOccurrenceOf ("reel", false, false).trim().getIntValue();
            const auto rNumber = src.name.toLowerCase().fromLastOccurrenceOf ("r", false, false).getIntValue();
            const int n = number > 0 ? number : rNumber;

            if (n > 0 && n < 24)
            {
                start = (double) n * 3600.0;
                tcSource = tr ("no time reference in the file: reel ") + juce::String (n) + tr (" (from its name) put at ") + juce::String (n) + ":00:00:00";
            }
        }

        long long position = 0;

        // Deliverable checks, on every channel of every file as it is
        std::vector<std::string> allLabels;
        std::vector<std::pair<size_t, int>> allChannels;

        for (size_t k = 0; k < readers.size(); ++k)
            for (int ch = 0; ch < (int) readers[k]->numChannels; ++ch)
            {
                const auto& names = k < src.labels.size() ? src.labels[k] : std::vector<std::string>();
                allLabels.push_back (ch < (int) names.size() ? names[(size_t) ch] : "ch " + std::to_string (allLabels.size() + 1));
                allChannels.push_back ({ k, ch });
            }

        DeliverableChecks checks (rate, allLabels, start, settings.rules.french);
        std::vector<const float*> planar (allChannels.size());

        const OfflineAnalyzer::Pull pull = [&] (float* out, int maxFrames) -> int
        {
            const int n = (int) juce::jmin ((long long) maxFrames, length - position);

            if (n <= 0)
                return 0;

            std::vector<std::vector<float>> channels (readers.size());

            for (size_t k = 0; k < readers.size(); ++k)
            {
                const int numCh = (int) readers[k]->numChannels;
                juce::AudioBuffer<float> b (numCh, n);
                readers[k]->read (&b, 0, n, position, true, true);
                channels[k].resize ((size_t) numCh * (size_t) n);

                for (int ch = 0; ch < numCh; ++ch)
                    std::copy_n (b.getReadPointer (ch), n, channels[k].data() + (size_t) ch * (size_t) n);
            }

            for (int c = 0; c < 4; ++c)
            {
                const int f = src.file[(size_t) c], ch = src.channel[(size_t) c];
                const float* from = f >= 0 && ch >= 0 && ch < (int) readers[(size_t) f]->numChannels ? channels[(size_t) f].data() + (size_t) ch * (size_t) n : nullptr;

                for (int i = 0; i < n; ++i)
                    out[i * numChannels + c] = from != nullptr ? from[i] : 0.0f;
            }

            for (size_t a = 0; a < allChannels.size(); ++a)
                planar[a] = channels[allChannels[a].first].data() + (size_t) allChannels[a].second * (size_t) n;

            checks.push (planar.data(), n);
            position += n;
            return n;
        };

        auto report = OfflineAnalyzer::analyse (src.name.toStdString(), rate, start, length, pull, settings,
                                                [this] (double f) { fraction.store (f); return ! threadShouldExit(); });
        report.deliverables = checks.finish (&report.events);
        std::stable_sort (report.events.begin(), report.events.end(), [] (const LogEvent& a, const LogEvent& b) { return a.start < b.start; });
        report.timecodeSource = tcSource.toStdString();
        report.channels = (src.channels + (src.numChannels > 1 ? " (" + src.assignment() + ")" : juce::String())).toStdString();
        return report;
    }

    std::vector<ReelSource> sources;
    ReelSettings settings;
    juce::AudioFormatManager formats;
};

} // namespace subguard

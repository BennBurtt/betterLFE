// Which channel of a file is L, C, R and the LFE, read from what the file
// itself declares, never guessed. Portable C++17.
//
// Three declarations are read from a WAV / BWF / RF64 / BW64 file, by order of
// precedence:
//
//   1. ADM (ITU-R BS.2076 metadata in the axml chunk, tracks listed in the
//      chna chunk, ITU-R BS.2088 BW64): each track's audioChannelFormat, by its
//      speakerLabel or its name; with no axml, the common definitions of ITU-R
//      BS.2094 (AC_00010001 front left, ...02 front right, ...03 front centre,
//      ...04 LFE);
//   2. iXML (TRACK_LIST: each channel's NAME, as recorders and DAWs write it);
//   3. the channel mask of WAVE_FORMAT_EXTENSIBLE (Microsoft: one bit per
//      speaker, the channels in the order of the bits). A file without the
//      mask declares nothing (no default layout is assumed).
//
// A declaration settles the order only when it names L, C, R and the LFE
// once each. When two complete declarations disagree, nothing is settled:
// the user is asked.

#pragma once

#include <array>
#include <cstdint>
#include <istream>
#include <string>
#include <vector>

namespace subguard
{

struct ChannelDeclaration
{
    enum class Source { adm, ixml, channelMask };

    Source source = Source::channelMask;
    std::vector<std::string> names;     // per channel of the file, as declared ("" when the channel is not named)
    std::vector<int> roles;             // per channel: 0 L, 1 C, 2 R, 3 LFE, 4 another speaker, -1 unknown

    /** L, C, R, LFE: which channel, -1 when not named or named more than once. */
    std::array<int, 4> screenAndLfe() const;
    bool complete() const;
};

struct ChannelDecision
{
    bool settled = false;                   // L, C, R and the LFE known from the file, no disagreement
    std::array<int, 4> channel { { -1, -1, -1, -1 } };     // L, C, R, LFE (the proposal when not settled)
    std::vector<std::string> names;         // per channel, for the report and the deliverable checks
    std::string source;                     // which declaration, in words
    std::string conflict;                   // when two declarations disagree, which and how
};

namespace ChannelMetadata
{
    /** Every declaration found in the file (RIFF, RF64 or BW64), in order of precedence. */
    std::vector<ChannelDeclaration> read (std::istream& file, int numChannels);
    std::vector<ChannelDeclaration> read (const std::string& path, int numChannels);

    /** The declarations put together (see the header comment). */
    ChannelDecision decide (const std::vector<ChannelDeclaration>& found, int numChannels, bool french);

    /** A channel name or speaker label: 0 L, 1 C, 2 R, 3 LFE, 4 another speaker, -1 not a speaker name. */
    int roleOf (const std::string& name);

    const char* sourceName (ChannelDeclaration::Source, bool french);
}

} // namespace subguard

// Which channel is L, C, R and the LFE, read from what each channel carries: a
// check of the file's declaration (ChannelMetadata) and a proposal when it has
// none. Portable C++17.
//
//   - the LFE carries nothing above 120 Hz (ITU-R BS.775): of all channels, the
//     one with almost all its energy under 120 Hz;
//   - L and R: the pair whose signals are the most alike (correlation), at
//     levels within a few dB;
//   - C: of what is left, the channel most alike to L + R.
//
// A content reading is evidence, not a proof (a mix can put anything
// anywhere): each choice comes with the numbers it rests on, shown to the user.
// "Clear" (hypothesis, a design choice for a proposal, not part of the verdict):
// the LFE above 80 % under 120 Hz and 30 points ahead of the next channel, the
// L / R pair 0.1 more alike than the next pair.

#pragma once

#include <array>
#include <string>
#include <vector>

namespace subguard
{

class ChannelGuess
{
public:
    explicit ChannelGuess (int numChannels, double sampleRate);

    /** Interleaved frames of every channel of the file. */
    void add (const float* interleaved, int numFrames);

    struct Channel
    {
        double rmsDb = -300.0;          // whole band, dBFS
        double lowShare = 0.0;          // share of the energy under 120 Hz, 0..1
    };

    struct Result
    {
        std::vector<Channel> channels;
        std::array<int, 4> proposal { { -1, -1, -1, -1 } };     // L, C, R, LFE
        double lfeLowShare = 0.0;       // the LFE's share under 120 Hz
        double pairCorrelation = 0.0;   // L / R
        double centreCorrelation = 0.0; // C against L + R
        bool confident = false;         // each choice clearly ahead of the next one
        std::string why;                // the evidence, in words
    };

    Result result (bool french) const;

    /** Whether a declared order agrees with the content (the LFE and the L / R pair at least). */
    static bool agrees (const Result&, const std::array<int, 4>& declared);

private:
    int n;
    double rate;
    std::vector<double> lowState;       // per channel, two one-pole low-pass stages at 120 Hz
    std::vector<double> energy, lowEnergy;
    std::vector<double> cross;          // [i * n + j], sums of x_i x_j
    long long frames = 0;
};

} // namespace subguard

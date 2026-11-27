#include "RoomSim.h"
#include "Loudness532.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace subguard
{

namespace
{
    using cd = std::complex<double>;
    constexpr double pi = 3.14159265358979323846;

    using Point = std::array<double, 3>;

    // Where things are, for a room of the given size: three screen speakers
    // behind the screen, two subwoofers at the foot of the front wall, twenty
    // seats (5 across, 4 deep) from a third to 85 % of the length, at 1.2 m.
    std::vector<Point> screenSpeakers (const RoomSpec& r)
    {
        return { { 0.6, r.width * 0.15, r.height * 0.4 }, { 0.6, r.width * 0.5, r.height * 0.4 }, { 0.6, r.width * 0.85, r.height * 0.4 } };
    }

    std::vector<Point> subwoofers (const RoomSpec& r)
    {
        return { { 0.4, r.width * 0.3, 0.4 }, { 0.4, r.width * 0.7, 0.4 } };
    }

    std::vector<Point> seats (const RoomSpec& r)
    {
        std::vector<Point> s;

        for (int row = 0; row < 4; ++row)
            for (int col = 0; col < 5; ++col)
                s.push_back ({ r.length * (0.35 + 0.5 * row / 3.0), r.width * (0.18 + 0.64 * col / 4.0), 1.2 });

        return s;
    }

    using Mode = RoomSimulator::Mode;
}

std::vector<RoomSimulator::Mode> RoomSimulator::modesOf (const RoomSpec& r, double highestHz)
{
        std::vector<Mode> modes;
        const double fmax = highestHz, c = speedOfSound;
        const int mx = (int) (2.0 * r.length * fmax / c), my = (int) (2.0 * r.width * fmax / c), mz = (int) (2.0 * r.height * fmax / c);
        const double delta = 6.91 / std::max (r.rt60, 0.05);

        for (int nx = 0; nx <= mx; ++nx)
            for (int ny = 0; ny <= my; ++ny)
                for (int nz = 0; nz <= mz; ++nz)
                {
                    const double k2 = std::pow (nx / r.length, 2.0) + std::pow (ny / r.width, 2.0) + std::pow (nz / r.height, 2.0);
                    const double f = 0.5 * c * std::sqrt (k2);

                    if (f > fmax)
                        continue;

                    const double lambda = (nx > 0 ? 0.5 : 1.0) * (ny > 0 ? 0.5 : 1.0) * (nz > 0 ? 0.5 : 1.0);
                    modes.push_back ({ std::pow (2.0 * pi * f, 2.0), delta, 1.0 / lambda, nx, ny, nz });
                }

        return modes;
}

double RoomSimulator::shape (const RoomSpec& r, const Mode& m, const Point& p)
{
    return std::cos (m.nx * pi * p[0] / r.length) * std::cos (m.ny * pi * p[1] / r.width) * std::cos (m.nz * pi * p[2] / r.height);
}

namespace
{
    double limitedDb (double ratio)
    {
        return std::clamp (10.0 * std::log10 (std::max (ratio, 1e-12)), -24.0, 24.0);
    }
}

RoomSimulator::RoomSimulator() : specs (defaultRooms()) {}

std::vector<RoomSpec> RoomSimulator::defaultRooms()
{
    // Representative rooms, not measured ones: sizes and reverberation times
    // typical of each kind. From the worst kind to the best.
    return {
        { "Corridor room, live",             "Corridor",          18.0,  6.0,  5.0, 0.90 },
        { "Small multiplex, live",           "Small multiplex",   14.0,  8.0,  5.0, 0.80 },
        { "Old cinema, near-cubic, live",    "Old cinema",        16.0, 15.0, 12.0, 1.00 },
        { "Narrow 120 seats",                "Narrow 120",        20.0,  9.0,  6.0, 0.70 },
        { "Small screening room",            "Screening room",    10.0,  6.0,  3.5, 0.60 },
        { "Multiplex 150 seats",             "Multiplex 150",     16.0, 11.0,  6.0, 0.60 },
        { "Multiplex 200 seats",             "Multiplex 200",     20.0, 13.0,  7.0, 0.55 },
        { "Multiplex 300 seats",             "Multiplex 300",     24.0, 15.0,  8.0, 0.60 },
        { "Large 400 seats",                 "Large 400",         28.0, 18.0, 10.0, 0.60 },
        { "Mix room (240 m3)",               "Mix room",          10.0,  6.0,  4.0, 0.30 },
        { "Dubbing stage",                   "Dubbing stage",     18.0, 12.0,  7.0, 0.35 },
        { "Premium large format",            "Premium large",     30.0, 20.0, 12.0, 0.50 },
        { "Large 400 seats, treated",        "Large 400 treated", 28.0, 18.0, 10.0, 0.40 },
        { "IMAX",                            "IMAX",              30.0, 22.0, 16.0, 0.60 },
        { "IMAX, treated",                   "IMAX treated",      30.0, 22.0, 16.0, 0.40 },
    };
}

std::vector<bool> RoomSimulator::defaultSelection()
{
    // Multiplex 150, 200 and 300 seats, large 400 seats, premium large format
    std::vector<bool> on (defaultRooms().size() + PlaybackSimulator::numOtherSystems, false);

    for (size_t i : { 5u, 6u, 7u, 8u, 11u })
        on[i] = true;

    return on;
}

void RoomSimulator::applyToScore (Translation& t, const RoomSimResult& rooms, const std::vector<bool>& selected, double levelDependenceWeight)
{
    if (! t.hasBass || ! rooms.hasBass)
        return;

    for (size_t i = 0; i < rooms.rooms.size() && i < selected.size(); ++i)
    {
        if (! selected[i])
            continue;

        const double penalty = std::clamp (1.0 - rooms.rooms[i].roomScore / 100.0, 0.0, 1.0);

        if (penalty > t.interaction)
        {
            t.interaction = penalty;
            t.worstRoom = rooms.rooms[i].spec.name;
        }
    }

    t.robustness = 100.0 * (1.0 - t.interaction) * (1.0 - t.dependence) * (1.0 - levelDependenceWeight * t.levelDependence);
}

cd RoomSimulator::response (const RoomSpec& r, const Point& source, const Point& receiver, double hz)
{
    const double w = 2.0 * pi * hz;
    cd sum;

    for (const auto& m : modesOf (r))
        sum += shape (r, m, source) * shape (r, m, receiver) * m.scale / cd (m.omega2 - w * w, 2.0 * m.damping * w);

    return sum;
}

void RoomPaths::accumulate (ChannelMatrix& m, const std::array<cd, numChannels>& h, double weight)
{
    for (int a = 0; a < numChannels; ++a)
        for (int b = 0; b < numChannels; ++b)
            m[(size_t) (a * numChannels + b)] += weight * h[(size_t) a] * std::conj (h[(size_t) b]);
}

std::vector<int> RoomSimulator::bandPoints (const std::vector<double>& grid, double lowHz)
{
    std::vector<int> points;

    for (size_t g = 0; g < grid.size(); ++g)
        if (grid[g] >= lowHz && grid[g] < bandHiHz)
            points.push_back ((int) g);

    return points;
}

void RoomSimulator::calibrate (RoomPaths& p, const std::vector<double>& grid, const std::vector<int>& calibrationSeats)
{
    // As in a real room: each channel's speakers are set so that their level
    // averaged over the calibration seats (20-120 Hz) equals the level on the
    // stage, one channel at a time. Each seat then sits above or below by what
    // the room does there.
    constexpr int nc = RoomPaths::numChannels;
    double mean[nc] = {}, weight = 0.0;
    const size_t n = p.points.size();

    for (int seat = 0; seat < p.seats; ++seat)
    {
        if (! calibrationSeats.empty() && std::find (calibrationSeats.begin(), calibrationSeats.end(), seat) == calibrationSeats.end())
            continue;

        for (size_t i = 0; i < n; ++i)
        {
            const double hz = grid[(size_t) p.points[i]];
            const auto& m = p.p[(size_t) seat * n + i];

            for (int a = 0; a < nc; ++a)
                mean[a] += hz * m[(size_t) (a * nc + a)].real();

            weight += hz;
        }
    }

    double scale[nc];

    for (int a = 0; a < nc; ++a)
        scale[a] = weight > 0.0 && mean[a] > 0.0 ? std::sqrt (weight / mean[a]) : 1.0;

    for (auto& m : p.p)
        for (int a = 0; a < nc; ++a)
            for (int b = 0; b < nc; ++b)
                m[(size_t) (a * nc + b)] *= scale[a] * scale[b];
}

void RoomSimulator::prepare (const std::vector<double>& grid)
{
    preparedGrid = grid;
    const auto points = bandPoints (grid);
    prepared.clear();

    for (const auto& spec : specs)
    {
        RoomPaths p;
        p.spec = spec;
        p.points = points;
        const auto modes = modesOf (spec);
        const auto screen = screenSpeakers (spec), subs = subwoofers (spec), seatPoints = seats (spec);
        p.seats = (int) seatPoints.size();

        // Source terms once per mode: each screen speaker plays its own channel, the subwoofers the LFE
        std::vector<std::array<double, RoomPaths::numChannels>> atSource (modes.size());

        for (size_t k = 0; k < modes.size(); ++k)
        {
            for (size_t c = 0; c < 3; ++c)
                atSource[k][c] = shape (spec, modes[k], screen[c]);

            atSource[k][3] = 0.0;

            for (const auto& s : subs)
                atSource[k][3] += shape (spec, modes[k], s) / (double) subs.size();
        }

        p.p.assign (seatPoints.size() * points.size(), {});

        for (size_t seat = 0; seat < seatPoints.size(); ++seat)
        {
            std::vector<double> atSeat (modes.size());

            for (size_t k = 0; k < modes.size(); ++k)
                atSeat[k] = shape (spec, modes[k], seatPoints[seat]) * modes[k].scale;

            for (size_t i = 0; i < points.size(); ++i)
            {
                const double w = 2.0 * pi * grid[(size_t) points[i]];
                std::array<cd, RoomPaths::numChannels> h {};

                for (size_t k = 0; k < modes.size(); ++k)
                {
                    const cd term = atSeat[k] / cd (modes[k].omega2 - w * w, 2.0 * modes[k].damping * w);

                    for (size_t c = 0; c < RoomPaths::numChannels; ++c)
                        h[c] += atSource[k][c] * term;
                }

                RoomPaths::accumulate (p.p[seat * points.size() + i], h);
            }
        }

        calibrate (p, grid);
        prepared.push_back (std::move (p));
    }
}

RoomSimResult RoomSimulator::compute (const Analysis& a, const Translation& t, const PlaybackSimulator::Tuning& tuning,
                                      PlaybackSimulator::Level level, double lfeGainDb)
{
    RoomSimResult out;

    if (a.grid.empty() || a.matrix.pF.size() != a.grid.size() || ! t.hasBass)
        return out;

    if (a.grid != preparedGrid)
        prepare (a.grid);

    out.hasBass = true;

    for (const auto& room : prepared)
        out.rooms.push_back (rate (room, a, t, tuning, level, lfeGainDb));

    // The other systems (venues), rated electrically by the playback simulation: one row each,
    // their four bands in place of seats
    for (const auto& other : t.others)
    {
        RoomResult r;
        r.otherSystem = true;
        r.spec.name = r.spec.shortName = other.name;
        r.description = other.other >= 0 ? PlaybackSimulator::otherSystemDescription (other.other) : "";
        r.roomScore = 100.0 * (1.0 - std::clamp (other.penalty, 0.0, 1.0));
        r.combinedScore = t.robustness * r.roomScore / 100.0;
        r.medianDb = other.changeDb;
        r.worstDb = std::abs (other.minChangeDb) > std::abs (other.maxChangeDb) ? other.minChangeDb : other.maxChangeDb;

        for (size_t b = 0; b < other.bandChangeDb.size(); ++b)
        {
            r.seatChangeDb.push_back (other.bandChangeDb[b]);
            r.seatPenalty.push_back (other.bandRated[b]);
        }

        out.rooms.push_back (r);
    }

    return out;
}

double RoomSimulator::roomScoreOf (const std::vector<double>& seatPenalty, const PlaybackSimulator::Tuning& tuning)
{
    // Mean seat score, pulled down by the worst seats
    if (seatPenalty.empty())
        return 100.0;

    auto sorted = seatPenalty;
    std::sort (sorted.begin(), sorted.end(), std::greater<double>());
    const size_t worst = std::max<size_t> (1, (size_t) std::lround (tuning.roomWorstShare * (double) sorted.size()));
    double mean = 0.0, worstMean = 0.0;

    for (size_t i = 0; i < sorted.size(); ++i)
    {
        mean += sorted[i] / (double) sorted.size();

        if (i < worst)
            worstMean += sorted[i] / (double) worst;
    }

    const double w = std::clamp (tuning.roomWorstWeight, 0.0, 1.0);
    return 100.0 * (1.0 - ((1.0 - w) * mean + w * worstMean));
}

double RoomSimulator::dipAllowanceDb (double hz)
{
    // Detection thresholds of a broad dip (Q = 1) in a cinema at 85 dBC with pink
    // noise: 3.4, 3.0, 2.4 and 1.8 dB at 63, 125, 250 and 500 Hz (Bharitkar,
    // Robinson & Poulain, AES 2016, fig. 7); a broad peak is heard from less
    // than 0.8 dB (Toole & Olive 1988, as given by Mateljan et al. 2007). Below
    // 63 Hz, the 63 Hz value is kept: their dips grow harder to hear lower down,
    // so this errs on counting dips too much rather than too little.
    static const double points[][2] = { { 63.0, 3.4 - 0.8 }, { 125.0, 3.0 - 0.8 }, { 250.0, 2.4 - 0.8 }, { 500.0, 1.8 - 0.8 } };

    if (hz <= points[0][0])
        return points[0][1];

    for (size_t i = 1; i < std::size (points); ++i)
        if (hz <= points[i][0])
        {
            const double t = std::log (hz / points[i - 1][0]) / std::log (points[i][0] / points[i - 1][0]);
            return points[i - 1][1] + t * (points[i][1] - points[i - 1][1]);
        }

    return points[std::size (points) - 1][1];
}

RoomResult RoomSimulator::rate (const RoomPaths& room, const Analysis& a, const Translation& t, const PlaybackSimulator::Tuning& tuning,
                                PlaybackSimulator::Level level, double lfeGainDb)
{
    RoomResult r;
    r.spec = room.spec;
    const auto& m = a.matrix;
    const auto& points = room.points;
    const double toleranceDb = tuning.toleranceDb[(size_t) level];
    const double gain = std::pow (10.0, lfeGainDb / 20.0);
    constexpr int numBands = ChainResult::numBands;

    if (room.seats <= 0 || a.grid.empty() || m.pF.size() != a.grid.size())
        return r;

    const auto bandOf = [] (double hz)
    {
        for (int b = 0; b < numBands; ++b)
            if (hz >= PlaybackSimulator::bandLimits[b] && hz < PlaybackSimulator::bandLimits[b + 1])
                return b;

        return -1;
    };

    if (m.cLC.size() != a.grid.size() || room.p.size() != (size_t) room.seats * points.size())
        return r;

    // The mix's cross-spectral matrix (L, C, R, LFE) at each band point, the
    // LFE crosses with what chance alone could produce taken out, as in the
    // playback simulation
    constexpr int nc = RoomPaths::numChannels;
    std::vector<RoomPaths::ChannelMatrix> mix (points.size());

    for (size_t i = 0; i < points.size(); ++i)
    {
        const auto g = (size_t) points[i];
        const double sigma = m.sigma[g];
        const double full = std::max (std::min (3.0 * sigma, 0.95), 2.0 * sigma + 1e-9);
        const double powers[3] = { m.pL[g], m.pC[g], m.pR[g] };
        const cd withLfe[3] = { m.cLLfe[g], m.cCLfe[g], m.cRLfe[g] };
        auto& x = mix[i];

        x[0] = powers[0];
        x[5] = powers[1];
        x[10] = powers[2];
        x[15] = gain * gain * m.pLfe[g];
        x[1] = m.cLC[g];    x[4] = std::conj (m.cLC[g]);
        x[2] = m.cLR[g];    x[8] = std::conj (m.cLR[g]);
        x[6] = m.cCR[g];    x[9] = std::conj (m.cCR[g]);

        for (int c = 0; c < 3; ++c)
        {
            const double coherence = std::abs (withLfe[c]) / (std::sqrt (powers[c] * m.pLfe[g]) + 1e-60);
            const cd cross = gain * withLfe[c] * std::clamp ((coherence - 2.0 * sigma) / (full - 2.0 * sigma), 0.0, 1.0);
            x[(size_t) (c * nc + 3)] = cross;
            x[(size_t) (3 * nc + c)] = std::conj (cross);
        }
    }

    // Power of the mix through a set of paths: sum over a, b of P_ab x S_ab (screen channels only, or all four)
    const auto played = [] (const RoomPaths::ChannelMatrix& paths, const RoomPaths::ChannelMatrix& x, bool screenOnly)
    {
        const int n = screenOnly ? 3 : nc;
        double sum = 0.0;

        for (int a = 0; a < n; ++a)
            for (int b = 0; b < n; ++b)
                sum += (paths[(size_t) (a * nc + b)] * x[(size_t) (a * nc + b)]).real();

        return sum;
    };

    RoomPaths::ChannelMatrix flat;
    flat.fill (cd (1.0, 0.0));

    // The mix as approved, per band: as heard (all crosses), and with the LFE
    // added in power (no cross between the LFE and L C R)
    double approved[numBands] = {}, approvedPower[numBands] = {};

    // Zwicker model (ISO 532-1): the same in third-octave bands, 25 to 125 Hz
    constexpr int numThirds = PlaybackSimulator::numBassThirds;
    double approvedThird[numThirds] = {}, approvedPowerThird[numThirds] = {}, thirdWeight[numThirds] = {};

    for (size_t i = 0; i < points.size(); ++i)
    {
        const double hz = a.grid[(size_t) points[i]];
        const int b = bandOf (hz);

        if (b < 0)
            continue;

        const double lcr = played (flat, mix[i], true), lfe = mix[i][15].real();
        const double all = std::max (0.0, played (flat, mix[i], false));
        approvedPower[b] += hz * (lcr + lfe);
        approved[b] += hz * all;

        if (const int k = PlaybackSimulator::bassThirdOf (hz); k >= 0)
        {
            approvedThird[k] += hz * all;
            approvedPowerThird[k] += hz * (lcr + lfe);
            thirdWeight[k] += hz;
        }
    }

    double approvedPowerTotal = 0.0;

    for (double v : approvedPower)
        approvedPowerTotal += v;

    // Sound pressure level at a seat of a band whose power (same units as approved[b]) is `power`
    const auto splAt = [&] (int b, double power)
    {
        return t.bandSplDb[(size_t) b] + 10.0 * std::log10 ((power + 1e-60) / (approved[b] + 1e-60));
    };

    const auto audible = [&] (int b, double spl)
    {
        return t.audibleAt (b, spl - t.bandSplDb[(size_t) b], tuning.thresholdSpreadDb, tuning.audibility);
    };

    // dB that double the loudness of a band at the level it has at that seat (ISO 226, ISO 532-1)
    const auto doublingAt = [] (int b, double spl)
    {
        const double hz = PlaybackSimulator::bandCentreHz[b];
        return PlaybackSimulator::loudnessDoublingDb (hz, PlaybackSimulator::iso226Phon (hz, spl));
    };

    r.seatChangeDb.assign ((size_t) room.seats, 0.0);
    r.seatPenalty.assign ((size_t) room.seats, 0.0);

    // The bands that hold something of the mix (under a millionth of its bass: nothing)
    const double partFloor = 1e-6 * (approvedPowerTotal + 1e-60);
    double gatedApproved = 0.0, gatedApprovedPower = 0.0;

    for (int b = 0; b < numBands; ++b)
        if (approvedPower[b] > partFloor)
        {
            gatedApproved += approved[b];
            gatedApprovedPower += approvedPower[b];
        }

    // Zwicker model: the tolerance as a loudness margin is worked out seat by seat, below
    for (int seat = 0; seat < room.seats; ++seat)
    {
        // What the interaction between the LFE and L C R does at this seat:
        //   mix = [T / (LCR + LFE)] / [T0 / (LCR0 + LFE0)]
        // T the power heard, LCR + LFE the same with the LFE added in power; 0 the stage
        double actual[numBands] = {}, inPower[numBands] = {};
        double actualThird[numThirds] = {}, inPowerThird[numThirds] = {};

        for (size_t i = 0; i < points.size(); ++i)
        {
            const double hz = a.grid[(size_t) points[i]];
            const int b = bandOf (hz);

            if (b < 0)
                continue;

            const auto& paths = room.p[(size_t) seat * points.size() + i];
            const auto& x = mix[i];
            const double lcr = played (paths, x, true);
            const double lfe = paths[15].real() * x[15].real();
            const double here = std::max (0.0, played (paths, x, false));
            inPower[b] += hz * (lcr + lfe);
            actual[b] += hz * here;

            if (const int k = PlaybackSimulator::bassThirdOf (hz); k >= 0)
            {
                actualThird[k] += hz * here;
                inPowerThird[k] += hz * (lcr + lfe);
            }
        }

        // Each band against the approved mix, judged at the level the bass has at this seat
        double weightTotal = 0.0, penalty = 0.0, heardAtAll = 0.0, totalActual = 0.0, totalPower = 0.0;

        for (int b = 0; b < numBands; ++b)
        {
            if (approvedPower[b] <= partFloor)
                continue;       // nothing of the mix in this band

            totalActual += actual[b];
            totalPower += inPower[b];

            if (inPower[b] <= 0.0 || approvedPower[b] <= 0.0)
                continue;

            const double change = limitedDb ((actual[b] / (inPower[b] + 1e-60)) / (approved[b] / (approvedPower[b] + 1e-60) + 1e-30));
            const double approvedHere = inPower[b] * approved[b] / approvedPower[b];     // this seat, with the approved mix's interaction
            const double spl = splAt (b, std::max (approvedHere, actual[b]));
            const double heard = audible (b, spl);
            const double doubling = doublingAt (b, spl);
            const double allowed = std::min (toleranceDb, doubling - 0.5);

            // A dip is heard less than a peak of the same size: it counts as a change smaller by the
            // published difference between their detection thresholds at this frequency
            const double dipShift = std::clamp (tuning.dipAllowance, 0.0, 1.0) * dipAllowanceDb (PlaybackSimulator::bandCentreHz[b]);
            const double size = change < 0.0 ? std::max (0.0, -change - dipShift) : change;
            const double rated = std::clamp ((size - allowed) / (doubling - allowed), 0.0, 1.0);

            const double weight = approvedHere * heard;
            penalty += weight * rated;
            weightTotal += weight;
            heardAtAll = std::max (heardAtAll, heard);
        }

        penalty = weightTotal > 0.0 ? penalty / weightTotal : 0.0;

        // Zwicker model (ISO 532-1): the bass from 25 Hz up rated as a whole on its loudness at this seat,
        // against the same speakers' bass with the approved mix's interaction
        if (tuning.zwicker && weightTotal > 0.0)
        {
            double approvedHereThird[numThirds] = {};

            for (int k = 0; k < numThirds; ++k)
                if (approvedPowerThird[k] > 0.0)
                    approvedHereThird[k] = inPowerThird[k] * approvedThird[k] / approvedPowerThird[k];

            double up = 0.0, down = 0.0, ratio = 1.0;
            const double approvedHereSone = PlaybackSimulator::zwickerReference (approvedHereThird, thirdWeight, a.windowSeconds,
                                                                                 tuning.listeningLevelDbC, toleranceDb, up, down);
            const double here = Loudness532::loudness (PlaybackSimulator::bassThirdLevels (actualThird, thirdWeight, a.windowSeconds,
                                                                                            tuning.listeningLevelDbC), true);
            penalty = PlaybackSimulator::zwickerRating (here, approvedHereSone, up, down, ratio);
        }

        r.seatPenalty[(size_t) seat] = std::min (penalty, 1.0) * heardAtAll;
        r.seatChangeDb[(size_t) seat] = totalPower > 0.0 && gatedApprovedPower > 0.0
                                          ? limitedDb ((totalActual / totalPower) / (gatedApproved / gatedApprovedPower + 1e-30)) : 0.0;
    }

    // The score 10 % of the seats fall below, the seats sorted by change, the room score
    auto sortedPenalties = r.seatPenalty;
    std::sort (sortedPenalties.begin(), sortedPenalties.end(), std::greater<double>());
    r.p10Score = 100.0 * (1.0 - sortedPenalties[std::min (sortedPenalties.size() - 1, (size_t) std::floor (0.1 * (double) sortedPenalties.size()))]);

    auto sorted = r.seatChangeDb;
    std::sort (sorted.begin(), sorted.end());
    r.worstDb = std::abs (sorted.front()) > std::abs (sorted.back()) ? sorted.front() : sorted.back();
    r.medianDb = sorted.size() % 2 == 1 ? sorted[sorted.size() / 2] : 0.5 * (sorted[sorted.size() / 2 - 1] + sorted[sorted.size() / 2]);
    r.bestDb = *std::min_element (sorted.begin(), sorted.end(), [] (double x, double y) { return std::abs (x) < std::abs (y); });
    r.roomScore = roomScoreOf (r.seatPenalty, tuning);
    r.combinedScore = t.robustness * r.roomScore / 100.0;
    return r;
}

} // namespace subguard

#include "Verdict.h"

#include <algorithm>

namespace subguard
{

Verdict::Result Verdict::evaluate (const std::vector<ShortTerm>& values, double blockSeconds)
{
    Result r;

    if (values.empty())
        return r;

    r.hasBass = true;
    r.score = 100.0;

    for (const auto& v : values)
    {
        r.score = std::min (r.score, v.score);
        r.belowSeconds += v.score < passScore ? blockSeconds : 0.0;
        r.refusedSeconds += v.upper < passScore ? blockSeconds : 0.0;
        r.doubtSeconds += v.score < passScore && v.upper >= passScore ? blockSeconds : 0.0;
        r.provenSeconds += v.lower >= passScore ? blockSeconds : 0.0;
    }

    r.gatedSeconds = (double) values.size() * blockSeconds;
    r.pass = r.belowSeconds <= 0.0;
    r.inconclusive = ! r.pass && r.refusedSeconds <= 0.0;
    return r;
}

} // namespace subguard

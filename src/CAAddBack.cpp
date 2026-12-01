// Standard C++ includes
#include <cmath>

// ROOT includes

// Project includes
#include "CAAddBack.hpp"

bool CAAddBack::GetAddBackHit(const std::vector<TCAChannelHit>& hits, double threshold, double window,
                              TCADetectorHit& result)
{
    // Find highest energy hit above threshold; this is most likely the primary interaction
    const TCAChannelHit* primary = nullptr;
    for (const auto& hit : hits)
        if (hit.fEnergy >= threshold && (!primary || hit.fEnergy > primary->fEnergy)) primary = &hit;

    if (!primary) return false;

    // Add every other hit above threshold that is in time with the primary
    double       energy       = primary->fEnergy;
    unsigned int multiplicity = 1;
    for (const auto& hit : hits)
    {
        if (&hit == primary) continue;
        if (hit.fEnergy > threshold && std::fabs(primary->fTime - hit.fTime) < window)
        {
            energy += hit.fEnergy;
            multiplicity++;
        }
    }

    result.fEnergy       = energy;
    result.fTime         = primary->fTime;
    result.fPrimary      = primary->fIndex;
    result.fMultiplicity = multiplicity;
    return true;
}

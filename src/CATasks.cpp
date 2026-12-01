// Standard C++ includes
#include <cmath>

// ROOT includes

// Project includes
#include "CAAddBack.hpp"
#include "CATasks.hpp"

void CATasks::BuildChannelHits(TCAEvent* event)
{
    const auto* experiment = event->GetExperiment();
    for (size_t d = 0; d < experiment->GetNDetectors(); d++)
    {
        const auto* detector = experiment->GetDetector(d);
        auto&       hits     = event->GetChannelHits(d);

        for (const auto* channel : detector->GetChannels())
        {
            const double raw = event->GetRawEnergy(channel);
            if (std::isnan(raw)) continue;

            const double time = event->GetTime(channel);
            if (std::isnan(time) &&
                event->HasFilter(channel->GetModule()->GetModuleID(), channel->GetModule()->GetTimeFilter()))
                continue; // Module records time but this channel has none: not a valid hit

            TCAChannelHit hit;
            hit.fChannel = channel;
            hit.fIndex   = channel->GetDetectorIndex();
            hit.fRaw     = raw;
            hit.fEnergy  = channel->CalibrateEnergy(raw);
            hit.fTime    = time;
            hits.push_back(hit);
        }
    }
}

void CATasks::ApplyDetectorCorrections(TCAEvent* event)
{
    const auto* experiment = event->GetExperiment();
    for (size_t d = 0; d < experiment->GetNDetectors(); d++)
    {
        const auto* detector = experiment->GetDetector(d);
        auto&       hits     = event->GetChannelHits(d);
        if (detector->HasHitCorrection() && !hits.empty()) detector->GetHitCorrection()(hits);
    }
}

void CATasks::CalcAddbackEnergies(TCAEvent* event)
{
    const auto* experiment = event->GetExperiment();
    for (size_t d = 0; d < experiment->GetNDetectors(); d++)
    {
        const auto* detector = experiment->GetDetector(d);
        const auto& hits     = event->GetChannelHits(d);
        if (hits.empty()) continue;

        if (detector->GetNChannels() == 1)
        {
            // Single-channel detector: every channel hit is a detector hit (no add-back threshold applied)
            for (const auto& hit : hits)
            {
                TCADetectorHit detHit;
                detHit.fDetector     = detector;
                detHit.fEnergy       = hit.fEnergy;
                detHit.fTime         = hit.fTime;
                detHit.fPrimary      = hit.fIndex;
                detHit.fMultiplicity = 1;
                event->AddDetectorHit(detHit);
            }
            continue;
        }

        TCADetectorHit detHit;
        detHit.fDetector = detector;
        if (CAAddBack::GetAddBackHit(hits, detector->GetAddBackThreshold(), detector->GetAddBackWindow(), detHit))
            event->AddDetectorHit(detHit);
    }
}

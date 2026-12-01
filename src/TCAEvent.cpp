// Standard C++ includes

// ROOT includes

// Project includes
#include "TCAEvent.hpp"

#include "TCAHistogramManager.hpp"

TCAEvent::TCAEvent(const TCAExperiment* experiment, TTreeReader& reader, TCAHistogramManager* histograms,
                   const std::vector<std::vector<bool>>& availableFilters, size_t nVariables)
    : fExperiment(experiment), fReader(reader)
{
    // Attach one TTreeReaderArray per available "<module>.<filter>" branch. Missing branches get no reader:
    // a TTreeReaderArray for a non-existent branch would make every TTreeReader::Next() call fail.
    fArrays.resize(experiment->GetNDAQModules());
    for (size_t m = 0; m < experiment->GetNDAQModules(); m++)
    {
        const auto* module = experiment->GetDAQModule(m);
        fArrays[m].resize(module->GetNFilters());
        for (size_t f = 0; f < module->GetNFilters(); f++)
        {
            if (m < availableFilters.size() && f < availableFilters[m].size() && availableFilters[m][f])
                fArrays[m][f] = std::make_unique<TTreeReaderArray<double>>(reader, module->GetBranchName(f).c_str());
        }
    }

    // Per-detector channel hit containers, with capacity for every segment to avoid reallocations
    fChannelHits.resize(experiment->GetNDetectors());
    for (size_t d = 0; d < experiment->GetNDetectors(); d++)
        fChannelHits[d].reserve(experiment->GetDetector(d)->GetNChannels());
    fDetectorHits.reserve(experiment->GetNDetectors());

    fVariables.resize(nVariables);

    // Cache the thread-local histogram pointers once for this worker
    if (histograms)
    {
        fLocalHistograms.reserve(histograms->GetNHistograms());
        for (size_t h = 0; h < histograms->GetNHistograms(); h++)
            fLocalHistograms.push_back(histograms->GetHistogram(h)->GetThreadLocal());
    }
}

TCAEvent::~TCAEvent()
{
}

double TCAEvent::GetRaw(const TCAChannel* channel, size_t filterIdx) const
{
    return GetRaw(channel->GetModule()->GetModuleID(), filterIdx, channel->GetChannelIndex());
}

double TCAEvent::GetRawEnergy(const TCAChannel* channel) const
{
    return GetRaw(channel, channel->GetModule()->GetEnergyFilter());
}

double TCAEvent::GetTime(const TCAChannel* channel) const
{
    const auto* module = channel->GetModule();
    return GetRaw(channel, module->GetTimeFilter()) * module->GetNsPerTimeBin();
}

TTreeReaderArray<double>* TCAEvent::GetArray(size_t moduleID, size_t filterIdx) const
{
    return HasFilter(moduleID, filterIdx) ? fArrays[moduleID][filterIdx].get() : nullptr;
}

TTreeReaderArray<double>* TCAEvent::GetArray(const std::string& moduleName, const std::string& filterName) const
{
    const auto* module = fExperiment->GetDAQModule(moduleName);
    if (!module) return nullptr;
    return GetArray(module->GetModuleID(), module->GetFilterIndex(filterName));
}

void TCAEvent::AddChannelHit(const TCAChannelHit& hit)
{
    const auto* detector = hit.fChannel ? hit.fChannel->GetDetector() : nullptr;
    if (detector) fChannelHits[detector->GetDetectorID()].push_back(hit);
}

size_t TCAEvent::GetNChannelHits() const
{
    size_t n = 0;
    for (const auto& hits : fChannelHits) n += hits.size();
    return n;
}

void TCAEvent::Reset()
{
    for (auto& hits : fChannelHits) hits.clear();
    fDetectorHits.clear();
    for (auto& variable : fVariables) variable.clear();
    fRejected = false;
}

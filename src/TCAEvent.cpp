// Standard C++ includes
#include <algorithm>

// ROOT includes

// Project includes
#include "TCAEvent.hpp"

#include "CARawFormat.hpp"
#include "TCAHistogramManager.hpp"

TCAEvent::TCAEvent(const TCAExperiment* experiment, TTreeReader& reader, TCAHistogramManager* histograms,
                   const TCAInputLayout& layout, size_t nVariables)
    : fExperiment(experiment), fReader(reader), fLayout(&layout)
{
    // Attach readers only for branches that exist: a reader for a non-existent branch would make every
    // TTreeReader::Next() call fail. Readers load their branch only when accessed, so unused ones cost nothing.
    const size_t nModules = experiment->GetNDAQModules();
    if (!layout.IsCALibRaw())
    {
        fArrays.resize(nModules);
        for (size_t m = 0; m < nModules; m++)
        {
            const auto* module = experiment->GetDAQModule(m);
            fArrays[m].resize(module->GetNFilters());
            for (size_t f = 0; f < module->GetNFilters(); f++)
                if (layout.HasFilter(m, f))
                    fArrays[m][f] =
                        std::make_unique<TTreeReaderArray<double>>(reader, module->GetBranchName(f).c_str());
        }
    } else
    {
        using CARawFormat::BranchName;
        fTimestamp = std::make_unique<TTreeReaderValue<ULong64_t>>(reader, CARawFormat::kTimestampBranch);
        fSparse.resize(nModules);
        for (size_t m = 0; m < nModules; m++)
        {
            if (m >= layout.moduleStored.size() || !layout.moduleStored[m]) continue;
            const std::string name = experiment->GetDAQModule(m)->GetName();
            auto&             sm   = fSparse[m];
            sm.offset  = std::make_unique<TTreeReaderValue<Char_t>>(reader, BranchName(name, CARawFormat::kOffsetSuffix).c_str());
            sm.channel = std::make_unique<TTreeReaderArray<UChar_t>>(reader, BranchName(name, CARawFormat::kChannelSuffix).c_str());
            sm.flags   = std::make_unique<TTreeReaderArray<UChar_t>>(reader, BranchName(name, CARawFormat::kFlagsSuffix).c_str());
            for (const auto& value : layout.valueNames[m])
                sm.values.push_back(std::make_unique<TTreeReaderArray<UShort_t>>(reader, BranchName(name, value).c_str()));
            sm.trigChannel = std::make_unique<TTreeReaderArray<UChar_t>>(reader, BranchName(name, CARawFormat::kTrigChanSuffix).c_str());
            sm.trigTime    = std::make_unique<TTreeReaderArray<UShort_t>>(reader, BranchName(name, CARawFormat::kTrigTimeSuffix).c_str());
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
    if (fLayout->IsCALibRaw() || !HasFilter(moduleID, filterIdx)) return nullptr;
    return fArrays[moduleID][filterIdx].get();
}

double TCAEvent::GetTimestamp() const
{
    return fTimestamp ? static_cast<double>(**fTimestamp) : NAN;
}

int TCAEvent::GetHitIndex(size_t moduleID, size_t channel) const
{
    auto& sm = fSparse[moduleID];
    if (sm.generation != fGeneration)
    {
        // First access to this module in the current entry: build the channel -> hit lookup
        sm.hitIndex.fill(-1);
        const auto&  channels = *sm.channel;
        const size_t n        = std::min<size_t>(channels.GetSize(), CARawFormat::kMaxHits);
        for (size_t h = 0; h < n; h++)
            if (channels[h] < SparseModule::kMaxChannels) sm.hitIndex[channels[h]] = static_cast<std::int8_t>(h);
        sm.generation = fGeneration;
    }
    return channel < SparseModule::kMaxChannels ? sm.hitIndex[channel] : -1;
}

double TCAEvent::Dither(size_t moduleID, size_t filterIdx, size_t idx) const
{
    // Uniform [0,1) noise that only depends on (entry, module, filter, channel): results do not depend on the
    // number of threads or on how often a value is read. splitmix64 finalizer.
    std::uint64_t x = static_cast<std::uint64_t>(fEntry) * 0x9E3779B97F4A7C15ULL ^ (std::uint64_t(moduleID) << 48) ^
                      (std::uint64_t(filterIdx) << 40) ^ std::uint64_t(idx);
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    x = x ^ (x >> 31);
    return static_cast<double>(x >> 11) * 0x1.0p-53;
}

double TCAEvent::GetSparseRaw(size_t moduleID, size_t filterIdx, size_t idx) const
{
    using ESource       = TCAInputLayout::ESource;
    const auto& filter  = fLayout->filters[moduleID][filterIdx];
    const auto& sm      = fSparse[moduleID];

    switch (filter.source)
    {
        case ESource::kHitValue:
        case ESource::kHitFlag:
        {
            const int hit = GetHitIndex(moduleID, idx);
            if (hit < 0) return NAN;
            const UChar_t flags = (*sm.flags)[hit];
            if (filter.source == ESource::kHitFlag) return (flags & filter.flagMask) ? 1.0 : 0.0;
            if (!(flags & (1u << filter.valueIndex))) return NAN;
            const double value = (*sm.values[filter.valueIndex])[hit];
            return filter.dither ? value + Dither(moduleID, filterIdx, idx) : value;
        }
        case ESource::kModuleTimestamp:
        {
            if (idx != 0) return NAN;
            const Char_t offset = **sm.offset;
            if (offset == CARawFormat::kAbsent) return NAN;
            return static_cast<double>(**fTimestamp + static_cast<ULong64_t>(offset));
        }
        case ESource::kTriggerTime:
        {
            const auto& channels = *sm.trigChannel;
            for (size_t t = 0; t < channels.GetSize(); t++)
                if (channels[t] == idx)
                {
                    const double value = (*sm.trigTime)[t];
                    return filter.dither ? value + Dither(moduleID, filterIdx, idx) : value;
                }
            return NAN;
        }
        default: return NAN;
    }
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
    fGeneration++;
    fEntry = fReader.GetCurrentEntry();
    for (auto& hits : fChannelHits) hits.clear();
    fDetectorHits.clear();
    for (auto& variable : fVariables) variable.clear();
    fRejected = false;
}

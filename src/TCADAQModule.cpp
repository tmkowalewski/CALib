// Standard C++ includes
#include <cstdio>
#include <stdexcept>

// ROOT includes

// Project includes
#include "TCADAQModule.hpp"

TCADAQModule::TCADAQModule(const char* name, const CAModuleTypes::ModuleType& type)
    : TNamed(name, type.name.c_str()), fType(type)
{
    fEnergyFilter = GetFilterIndex(fType.energyFilter);
    fTimeFilter   = GetFilterIndex(fType.timeFilter);
    if (!fType.energyFilter.empty() && fEnergyFilter == kInvalidFilter)
        throw std::runtime_error("[ERROR] Module \"" + std::string(name) + "\": energy filter \"" + fType.energyFilter +
                                 "\" is not one of its filters");
    if (!fType.timeFilter.empty() && fTimeFilter == kInvalidFilter)
        throw std::runtime_error("[ERROR] Module \"" + std::string(name) + "\": time filter \"" + fType.timeFilter +
                                 "\" is not one of its filters");

    fChannels.reserve(fType.nChannels);
    for (size_t ch = 0; ch < fType.nChannels; ch++) fChannels.push_back(std::make_unique<TCAChannel>(this, ch));
}

TCADAQModule::~TCADAQModule()
{
}

size_t TCADAQModule::GetFilterIndex(const std::string& filterName) const
{
    for (size_t i = 0; i < fType.filters.size(); i++)
        if (fType.filters[i] == filterName) return i;
    return kInvalidFilter;
}

std::string TCADAQModule::GetBranchName(size_t filterIdx) const
{
    return std::string(GetName()) + "." + fType.filters.at(filterIdx);
}

void TCADAQModule::PrintInfo() const
{
    printf("  Module %-16s (ID %zu)  type: %-10s channels: %2zu  energy: %-18s time: %s (%.4g ns/bin)\n", GetName(),
           fModuleID, GetType(), GetNChannels(), fType.energyFilter.c_str(), fType.timeFilter.c_str(),
           fType.nsPerTimeBin);
#if DEBUG >= 2
    for (const auto& channel : fChannels) channel->PrintInfo();
#endif
}

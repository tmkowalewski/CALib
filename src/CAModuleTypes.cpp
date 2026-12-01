// Standard C++ includes
#include <algorithm>
#include <cctype>
#include <map>
#include <stdexcept>

// ROOT includes

// Project includes
#include "CAModuleTypes.hpp"

namespace
{
std::string ToLower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

// Built-in Mesytec module types, matching the branch layout written by the mvme -> ROOT tree converter.
std::map<std::string, CAModuleTypes::ModuleType>& Registry()
{
    static std::map<std::string, CAModuleTypes::ModuleType> registry = [] {
        std::map<std::string, CAModuleTypes::ModuleType> r;

        const std::vector<std::string> scpFilters = {"amplitude", "channel_time", "module_timestamp", "pileup",
                                                     "trigger_time"};
        const std::vector<std::string> qdcFilters = {"integration_long", "integration_short", "channel_time",
                                                     "module_timestamp", "trigger_time"};

        // MDPP-16/32 with SCP firmware (HPGe / spectroscopy)
        r["mdpp16scp"] = {"mdpp16scp", 16, scpFilters, "amplitude", "channel_time"};
        r["mdpp32scp"] = {"mdpp32scp", 32, scpFilters, "amplitude", "channel_time"};

        // MDPP-16/32 with QDC firmware (scintillators, e.g. CeBr3)
        r["mdpp16qdc"] = {"mdpp16qdc", 16, qdcFilters, "integration_long", "channel_time"};
        r["mdpp32qdc"] = {"mdpp32qdc", 32, qdcFilters, "integration_long", "channel_time"};

        return r;
    }();
    return registry;
}
} // namespace

const CAModuleTypes::ModuleType& CAModuleTypes::GetModuleType(const std::string& name)
{
    auto it = Registry().find(ToLower(name));
    if (it == Registry().end())
    {
        std::string known;
        for (const auto& n : GetModuleTypeNames()) known += " " + n;
        throw std::runtime_error("[ERROR] Unknown DAQ module type \"" + name + "\". Known types:" + known +
                                 ". Register it with CAModuleTypes::RegisterModuleType() or describe it in the "
                                 "configuration file (filters, energy_filter, ...).");
    }
    return it->second;
}

bool CAModuleTypes::HasModuleType(const std::string& name)
{
    return Registry().count(ToLower(name)) > 0;
}

void CAModuleTypes::RegisterModuleType(const ModuleType& type)
{
    Registry()[ToLower(type.name)] = type;
}

std::vector<std::string> CAModuleTypes::GetModuleTypeNames()
{
    std::vector<std::string> names;
    for (const auto& [name, type] : Registry()) names.push_back(name);
    return names;
}

#ifndef CAMODULETYPES_HPP
#define CAMODULETYPES_HPP

// Standard C++ includes
#include <string>
#include <vector>

// ROOT includes

// Project includes
#include "CAConfiguration.hpp"

// Registry of known DAQ module (digitizer) types.
//
// A module type describes what the MVLC/mvme tree converter writes for one module of that kind:
// how many channels it has and which "filters" (TTree branches named "<module>.<filter>") exist.
// It also says which filter holds the energy-like quantity and which one holds the hit time, so
// generic tasks (e.g. CATasks::BuildChannelHits) can work with any module without special cases.
//
// New hardware can be supported without touching the library by calling RegisterModuleType()
// from a sorting program, or by overriding the fields in the experiment TOML file.
namespace CAModuleTypes
{
struct ModuleType
{
    std::string              name;                                                 // e.g. "mdpp16scp"
    size_t                   nChannels = 16;                                       // Number of channels
    std::vector<std::string> filters;                                              // Branch suffixes written per module
    std::string              energyFilter;                                         // Filter used as raw energy
    std::string              timeFilter   = "channel_time";                        // Filter used as hit time
    double                   nsPerTimeBin = CAConfiguration::kDefaultNsPerTimeBin; // Time conversion
};

// Returns the module type with the given (case-insensitive) name. Throws std::runtime_error if unknown.
const ModuleType& GetModuleType(const std::string& name);

// Returns true if a module type with this name is registered.
bool HasModuleType(const std::string& name);

// Adds (or replaces) a module type in the registry.
void RegisterModuleType(const ModuleType& type);

// Returns the names of all registered module types.
std::vector<std::string> GetModuleTypeNames();

} // namespace CAModuleTypes

#endif // CAMODULETYPES_HPP

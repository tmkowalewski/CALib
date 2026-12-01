#ifndef TCADAQMODULE_HPP
#define TCADAQMODULE_HPP

// Standard C++ includes
#include <memory>
#include <string>
#include <vector>

// ROOT includes
#include <TNamed.h>

// Project includes
#include "CAModuleTypes.hpp"
#include "TCAChannel.hpp"

// A single DAQ module (digitizer) read out by the MVLC, e.g. an MDPP-16 SCP.
//
// The module name must match the branch prefix in the TTree ("<name>.<filter>"). The module owns its
// channels and knows which filters (branches) it provides, resolving filter names to indices once so
// that per-event lookups are cheap.
class TCADAQModule : public TNamed
{
  public:
    static constexpr size_t kInvalidFilter = static_cast<size_t>(-1);

    // Constructors
    TCADAQModule() = delete;
    TCADAQModule(const char* name, const CAModuleTypes::ModuleType& type);

    // Destructor
    virtual ~TCADAQModule();

    // Getters
    inline size_t                           GetModuleID() const { return fModuleID; }
    inline const char*                      GetType() const { return fType.name.c_str(); }
    inline const CAModuleTypes::ModuleType& GetModuleType() const { return fType; }
    inline size_t                           GetNChannels() const { return fChannels.size(); }
    inline size_t                           GetNFilters() const { return fType.filters.size(); }
    inline const std::vector<std::string>&  GetFilters() const { return fType.filters; }
    inline const std::string& GetFilterName(size_t filterIdx) const { return fType.filters.at(filterIdx); }
    inline size_t             GetEnergyFilter() const { return fEnergyFilter; }
    inline size_t             GetTimeFilter() const { return fTimeFilter; }
    inline double             GetNsPerTimeBin() const { return fType.nsPerTimeBin; }
    inline TCAChannel*        GetChannel(size_t idx) const { return fChannels.at(idx).get(); }
    inline const std::vector<std::unique_ptr<TCAChannel>>& GetChannels() const { return fChannels; }

    // Returns the index of a filter by name, or kInvalidFilter if this module does not have it.
    size_t GetFilterIndex(const std::string& filterName) const;

    // Returns the full TTree branch name for a filter, e.g. "clover_cross.amplitude".
    std::string GetBranchName(size_t filterIdx) const;

    // Setters
    inline void SetModuleID(size_t id) { fModuleID = id; }

    // Methods
    virtual void PrintInfo() const;

  protected:
    size_t                                   fModuleID = 0; // Unique ID within the experiment
    CAModuleTypes::ModuleType                fType;         // Type description (copied, may be overridden)
    size_t                                   fEnergyFilter = kInvalidFilter; // Index of energy filter
    size_t                                   fTimeFilter   = kInvalidFilter; // Index of time filter
    std::vector<std::unique_ptr<TCAChannel>> fChannels;                      // Owned channels
};

#endif // TCADAQMODULE_HPP

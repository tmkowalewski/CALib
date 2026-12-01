#ifndef TCAEVENT_HPP
#define TCAEVENT_HPP

// Standard C++ includes
#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// ROOT includes
#include <RtypesCore.h>
#include <TH1.h>
#include <TTreeReader.h>
#include <TTreeReaderArray.h>

// Project includes
#include "TCAExperiment.hpp"
#include "TCAHistogram.hpp"
#include "TCAHit.hpp"

// Forward declarations
class TCAHistogramManager;

// Handle to a per-event user variable registered with TCASorter::RegisterVariable().
// A variable is a std::vector<double> that is cleared at the start of every event, so tasks can
// pass arbitrary computed quantities (multiplicities, sums, flags, ...) to later tasks.
class TCAVariableHandle
{
  public:
    static constexpr size_t kInvalid = static_cast<size_t>(-1);

    TCAVariableHandle() = default;
    explicit TCAVariableHandle(size_t index) : fIndex(index) {}

    inline size_t GetIndex() const { return fIndex; }
    inline bool   IsValid() const { return fIndex != kInvalid; }

  private:
    size_t fIndex = kInvalid;
};

// One event of the run being sorted, as seen by the tasks.
//
// A TCAEvent is created once per worker (per TTreeReader) by TCASorter and re-used for every entry,
// so all containers keep their capacity and no allocation happens in the event loop. It provides:
//   * raw access to every "<module>.<filter>" branch of the tree (GetRaw...),
//   * channel hits grouped by detector (GetChannelHits / AddChannelHit),
//   * reconstructed detector hits (GetDetectorHits / AddDetectorHit),
//   * per-event user variables (GetVariable),
//   * thread-local histogram filling (Fill / GetHistogram),
//   * an event veto (Reject) that stops the remaining tasks for this entry.
// TCAEvent is never shared between threads, so tasks do not need any locking.
class TCAEvent
{
  public:
    // Constructors
    TCAEvent()                = delete;
    TCAEvent(const TCAEvent&) = delete;
    TCAEvent(const TCAExperiment* experiment, TTreeReader& reader, TCAHistogramManager* histograms,
             const std::vector<std::vector<bool>>& availableFilters, size_t nVariables);

    // Destructor
    ~TCAEvent();

    // Getters
    inline const TCAExperiment* GetExperiment() const { return fExperiment; }
    inline Long64_t             GetEntry() const { return fReader.GetCurrentEntry(); }
    inline bool                 IsRejected() const { return fRejected; }

    // --- Raw data access -------------------------------------------------------------------------------

    // True if the branch for (module, filter) exists in the tree being sorted.
    inline bool HasFilter(size_t moduleID, size_t filterIdx) const
    {
        return moduleID < fArrays.size() && filterIdx < fArrays[moduleID].size() && fArrays[moduleID][filterIdx];
    }

    // Raw value of `filterIdx` for channel/element `idx` of module `moduleID`. NaN if missing or no data.
    inline double GetRaw(size_t moduleID, size_t filterIdx, size_t idx) const
    {
        if (!HasFilter(moduleID, filterIdx)) return NAN;
        auto& array = *fArrays[moduleID][filterIdx];
        return idx < array.GetSize() ? array[idx] : NAN;
    }

    // Raw value of `filterIdx` for a given channel.
    double GetRaw(const TCAChannel* channel, size_t filterIdx) const;

    // Raw value of the module's energy filter (e.g. "amplitude", "integration_long") for a channel.
    double GetRawEnergy(const TCAChannel* channel) const;

    // Hit time of a channel converted to ns using the module's time conversion.
    double GetTime(const TCAChannel* channel) const;

    // Direct access to a branch reader (nullptr if the branch is not available). Slow lookup by name is
    // provided for convenience; prefer resolving the indices once outside of the event loop.
    TTreeReaderArray<double>* GetArray(size_t moduleID, size_t filterIdx) const;
    TTreeReaderArray<double>* GetArray(const std::string& moduleName, const std::string& filterName) const;

    // --- Channel hits ------------------------------------------------------------------------------------

    inline std::vector<TCAChannelHit>&       GetChannelHits(size_t detectorID) { return fChannelHits[detectorID]; }
    inline const std::vector<TCAChannelHit>& GetChannelHits(size_t detectorID) const
    {
        return fChannelHits[detectorID];
    }
    inline std::vector<TCAChannelHit>& GetChannelHits(const TCADetector* det)
    {
        return fChannelHits[det->GetDetectorID()];
    }

    // Stores a channel hit under the detector its channel belongs to (ignored if the channel is unconnected).
    void AddChannelHit(const TCAChannelHit& hit);

    // Total number of channel hits in this event.
    size_t GetNChannelHits() const;

    // --- Detector hits -----------------------------------------------------------------------------------

    inline std::vector<TCADetectorHit>&       GetDetectorHits() { return fDetectorHits; }
    inline const std::vector<TCADetectorHit>& GetDetectorHits() const { return fDetectorHits; }
    inline void AddDetectorHit(const TCADetectorHit& hit) { fDetectorHits.push_back(hit); }

    // --- User variables ----------------------------------------------------------------------------------

    inline std::vector<double>&       GetVariable(TCAVariableHandle handle) { return fVariables[handle.GetIndex()]; }
    inline const std::vector<double>& GetVariable(TCAVariableHandle handle) const
    {
        return fVariables[handle.GetIndex()];
    }

    // --- Histograms --------------------------------------------------------------------------------------

    // Thread-local histogram for this worker. Safe to fill without locking.
    template <typename T> inline T* GetHistogram(TCAHistogramHandle<T> handle) const
    {
        return static_cast<T*>(fLocalHistograms[handle.GetIndex()].get());
    }

    template <typename T, typename... Args> inline void Fill(TCAHistogramHandle<T> handle, Args&&... args) const
    {
        GetHistogram(handle)->Fill(std::forward<Args>(args)...);
    }

    // --- Control -----------------------------------------------------------------------------------------

    // Veto this event: no further tasks are executed for the current entry.
    inline void Reject() { fRejected = true; }

    // Clears all per-event data. Called by TCASorter before the tasks run on each entry.
    void Reset();

  private:
    typedef std::unique_ptr<TTreeReaderArray<double>> ArrayPtr;

    const TCAExperiment*                    fExperiment = nullptr; // Experiment description (not owned)
    TTreeReader&                            fReader;               // Reader this event is attached to
    std::vector<std::vector<ArrayPtr>>      fArrays;               // [module][filter] branch readers
    std::vector<std::vector<TCAChannelHit>> fChannelHits;          // [detector] channel hits
    std::vector<TCADetectorHit>             fDetectorHits;         // Reconstructed detector hits
    std::vector<std::vector<double>>        fVariables;            // [variable] user values
    std::vector<std::shared_ptr<TH1>>       fLocalHistograms;      // [histogram] thread-local copies
    bool                                    fRejected = false;     // Event veto flag
};

#endif // TCAEVENT_HPP

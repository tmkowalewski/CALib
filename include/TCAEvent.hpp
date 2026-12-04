#ifndef TCAEVENT_HPP
#define TCAEVENT_HPP

// Standard C++ includes
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// ROOT includes
#include <RtypesCore.h>
#include <TH1.h>
#include <TTreeReader.h>
#include <TTreeReaderArray.h>
#include <TTreeReaderValue.h>

// Project includes
#include "TCAExperiment.hpp"
#include "TCAHistogram.hpp"
#include "TCAHit.hpp"
#include "TCAInputLayout.hpp"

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
//   * raw access to every (module, filter, channel) of the input (GetRaw...), the same for old mvme trees and
//     CALib run files (see TCAInputLayout); CALib raw values are dithered with [0,1) noise on read,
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
             const TCAInputLayout& layout, size_t nVariables);

    // Destructor
    ~TCAEvent();

    // Getters
    inline const TCAExperiment* GetExperiment() const { return fExperiment; }
    inline Long64_t             GetEntry() const { return fReader.GetCurrentEntry(); }
    inline bool                 IsRejected() const { return fRejected; }

    // --- Raw data access -------------------------------------------------------------------------------

    // True if (module, filter) can be read from the input being sorted.
    inline bool HasFilter(size_t moduleID, size_t filterIdx) const { return fLayout->HasFilter(moduleID, filterIdx); }

    // True when sorting CALib run files (sparse raw tree) instead of mvme array trees.
    inline bool IsCALibRaw() const { return fLayout->IsCALibRaw(); }

    // Raw value of `filterIdx` for channel/element `idx` of module `moduleID`. NaN if missing or no data.
    inline double GetRaw(size_t moduleID, size_t filterIdx, size_t idx) const
    {
        if (!HasFilter(moduleID, filterIdx)) return NAN;
        if (fLayout->IsCALibRaw()) return GetSparseRaw(moduleID, filterIdx, idx);
        auto& array = *fArrays[moduleID][filterIdx];
        return idx < array.GetSize() ? array[idx] : NAN;
    }

    // CALib run files only: event time (module timestamp ticks), NaN for mvme array trees.
    double GetTimestamp() const;

    // Raw value of `filterIdx` for a given channel.
    double GetRaw(const TCAChannel* channel, size_t filterIdx) const;

    // Raw value of the module's energy filter (e.g. "amplitude", "integration_long") for a channel.
    double GetRawEnergy(const TCAChannel* channel) const;

    // Hit time of a channel converted to ns using the module's time conversion.
    double GetTime(const TCAChannel* channel) const;

    // Direct access to a branch reader (nullptr if the branch is not available). Slow lookup by name is
    // provided for convenience; prefer resolving the indices once outside of the event loop.
    // Only for mvme array trees: always nullptr for CALib run files (use GetRaw).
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

    // Branch readers of one module in a CALib run file, plus a per-entry channel -> hit index lookup.
    // Every reader loads its branch only when it is first accessed in an entry.
    struct SparseModule
    {
        static constexpr int kMaxChannels = 64;

        std::unique_ptr<TTreeReaderValue<Char_t>>                  offset;
        std::unique_ptr<TTreeReaderArray<UChar_t>>                 channel;
        std::unique_ptr<TTreeReaderArray<UChar_t>>                 flags;
        std::vector<std::unique_ptr<TTreeReaderArray<UShort_t>>>   values;
        std::unique_ptr<TTreeReaderArray<UChar_t>>                 trigChannel;
        std::unique_ptr<TTreeReaderArray<UShort_t>>                trigTime;
        std::uint64_t                                              generation = 0; // Entry the lookup is valid for
        std::array<std::int8_t, kMaxChannels>                      hitIndex{};     // Channel -> hit, -1 = no hit
    };

    double GetSparseRaw(size_t moduleID, size_t filterIdx, size_t idx) const;
    int    GetHitIndex(size_t moduleID, size_t channel) const;
    double Dither(size_t moduleID, size_t filterIdx, size_t idx) const;

    const TCAExperiment*                    fExperiment = nullptr; // Experiment description (not owned)
    TTreeReader&                            fReader;               // Reader this event is attached to
    const TCAInputLayout*                   fLayout = nullptr;     // Input description (owned by TCASorter)
    std::vector<std::vector<ArrayPtr>>      fArrays;               // mvme trees: [module][filter] branch readers
    mutable std::vector<SparseModule>       fSparse;               // CALib run files: [module] readers
    std::unique_ptr<TTreeReaderValue<ULong64_t>> fTimestamp;       // CALib run files: event timestamp
    std::uint64_t                           fGeneration = 0;       // Incremented for every entry (Reset)
    Long64_t                                fEntry      = -1;      // Current entry (dither seed)
    std::vector<std::vector<TCAChannelHit>> fChannelHits;          // [detector] channel hits
    std::vector<TCADetectorHit>             fDetectorHits;         // Reconstructed detector hits
    std::vector<std::vector<double>>        fVariables;            // [variable] user values
    std::vector<std::shared_ptr<TH1>>       fLocalHistograms;      // [histogram] thread-local copies
    bool                                    fRejected = false;     // Event veto flag
};

#endif // TCAEVENT_HPP

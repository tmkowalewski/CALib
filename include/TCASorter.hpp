#ifndef TCASORTER_HPP
#define TCASORTER_HPP

// Standard C++ includes
#include <memory>
#include <string>
#include <utility>
#include <vector>

// ROOT includes
#include <RtypesCore.h>

// Project includes
#include "TCAEvent.hpp"
#include "TCAExperiment.hpp"
#include "TCAHistogramManager.hpp"
#include "TCATask.hpp"

// The main driver of a sort.
//
// A sorting program
//   1. builds a TCAExperiment (from the TOML configuration),
//   2. creates a TCASorter for it,
//   3. declares histograms (GetHistogramManager().Add<...>) and per-event variables (RegisterVariable),
//   4. adds tasks (AddTask) - library tasks from CATasks and/or its own functions,
//   5. calls Sort(inputFiles, outputFile).
//
// Sort() validates the tree against the configuration, runs every enabled task on every entry in
// parallel (ROOT::TTreeProcessorMT), then merges the thread-local histograms and writes them out.
class TCASorter
{
  public:
    // Constructors
    TCASorter()                 = delete;
    TCASorter(const TCASorter&) = delete;
    explicit TCASorter(TCAExperiment* experiment);

    // Destructor
    ~TCASorter();

    // Getters
    inline TCAExperiment*       GetExperiment() const { return fExperiment; }
    inline TCAHistogramManager& GetHistogramManager() { return fHistogramManager; }
    inline unsigned int         GetNThreads() const { return fNThreads; }
    inline size_t               GetNTasks() const { return fTasks.size(); }
    inline TCATask*             GetTask(size_t idx) const { return fTasks.at(idx).get(); }
    TCATask*                    GetTask(const std::string& name) const; // nullptr if not found
    inline Long64_t             GetNProcessed() const { return fNProcessed; }
    inline Long64_t             GetNRejected() const { return fNRejected; }

    // Setters
    inline void SetNThreads(unsigned int nThreads) { fNThreads = nThreads; }
    inline void SetShowProgress(bool show) { fShowProgress = show; }
    // Restrict the sort to entries [first, last) of the (chained) input. last <= 0 means "until the end".
    inline void SetEntryRange(Long64_t first, Long64_t last) { fEntryRange = {first, last}; }

    // Methods

    // Adds a task and returns it so stage/condition can be adjusted, e.g.
    //     sorter.AddTask("FillAddBack", FillAddBack, TCATask::kFill).SetCondition(IsBeamOn);
    TCATask& AddTask(const char* name, TCATask::TaskFunction function, TCATask::EStage stage = TCATask::kCompute);

    // Declares a per-event user variable (a std::vector<double> cleared every event).
    TCAVariableHandle RegisterVariable(const std::string& name);

    // Runs the sort over one or more run files and writes all histograms to `outputFile`.
    void        Sort(const std::vector<std::string>& inputFiles, const std::string& outputFile);
    inline void Sort(const std::string& inputFile, const std::string& outputFile)
    {
        Sort(std::vector<std::string>{inputFile}, outputFile);
    }

    void PrintInfo() const;

  private:
    // Opens the first input file, determines the tree name and checks which branches exist.
    std::string ValidateInput(const std::vector<std::string>& inputFiles, Long64_t& nEntries);

    // Stable-sorts tasks by stage so that the execution order is well defined.
    void OrderTasks();

    TCAExperiment*                        fExperiment = nullptr;  // Experiment description (not owned)
    TCAHistogramManager                   fHistogramManager;      // All histograms of this sort
    std::vector<std::unique_ptr<TCATask>> fTasks;                 // Owned tasks (execution order after Sort())
    std::vector<std::string>              fVariableNames;         // Registered variable names
    std::vector<std::vector<bool>>        fAvailableFilters;      // [module][filter] branch present in tree
    unsigned int                          fNThreads;              // Number of worker threads
    bool                                  fShowProgress = true;   // Show a progress bar
    std::pair<Long64_t, Long64_t>         fEntryRange   = {0, 0}; // Entry range to process
    Long64_t                              fNProcessed   = 0;      // Entries processed by the last Sort()
    Long64_t                              fNRejected    = 0;      // Entries rejected by a task
};

#endif // TCASORTER_HPP

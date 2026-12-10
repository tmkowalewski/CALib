#ifndef CARUNINFO_HPP
#define CARUNINFO_HPP

// Standard C++ includes
#include <string>
#include <vector>

// ROOT includes
#include <RtypesCore.h>
#include <TDirectory.h>

// Project includes

// Run start, stop and total time, stored in CALib run files and in histogram files.
//
// The times come from the MVLC listfile: the BeginRun / EndRun / Pause / Resume system events, which hold a Unix
// timestamp in seconds written by the DAQ software. The total ("run") time is stop - start - paused time.
//
// In a run file ("<run>.CALib.tree.root") the values are stored in the meta/ directory:
//   meta/run_start       TParameter<Long64_t>  Unix time (s) of the start of the run
//   meta/run_stop        TParameter<Long64_t>  Unix time (s) of the end of the run
//   meta/run_time        TParameter<Long64_t>  Total time (s): stop - start - paused
//   meta/run_paused      TParameter<Long64_t>  Time (s) the DAQ was paused
//   meta/run_pauses      TParameter<Long64_t>  Number of pauses
//   meta/run_times       TNamed                Human-readable summary (title)
//   meta/run_time_source TNamed                Where the values came from (title)
//
// A histogram file gets a run_info/ directory (WriteSummary) with one row per sorted run in the TTree
// run_info/runs and the combined values (earliest start, latest stop, summed run time) as the same objects, plus
// n_runs, n_runs_with_times and, for a partial sort, "note". The TParameters carry hadd merge modes (start:
// minimum, stop: maximum, times and counts: sum) and hadd appends the rows of "runs", so an hadd-ed histogram file
// has correct combined values. There is no text summary in histogram files, because hadd cannot merge text.
namespace CARunInfo
{
inline constexpr const char* kSummaryDirectory = "run_info";

struct RunTimes
{
    std::string run;         // Run name (e.g. "70Ge_run208")
    std::string file;        // File the times were read from (filled by Read)
    Long64_t    start   = -1; // Unix time (s)
    Long64_t    stop    = -1; // Unix time (s)
    Long64_t    paused  = 0;  // Paused time (s)
    Long64_t    nPauses = 0;
    std::string source;      // e.g. "listfile" or "listfile BeginRun + messages.log"

    inline bool     IsValid() const { return start > 0 && stop >= start && paused >= 0 && paused <= stop - start; }
    inline Long64_t GetElapsed() const { return stop - start; }           // Wall-clock time from start to stop (s)
    inline Long64_t GetRunTime() const { return stop - start - paused; }  // Total (unpaused) run time (s)
};

// "2024-09-25 18:47:07 -0400" (local time of this machine, with UTC offset)
std::string FormatTime(Long64_t unixTime);

// "1 h 05 min 21 s"
std::string FormatDuration(Long64_t seconds);

// One-line summary, e.g. "start 2024-09-25 18:47:07 -0400, stop ..., run time 315 s (5 min 15 s)"
std::string Summary(const RunTimes& times);

// Writes the run_* objects into `dir`, replacing existing ones.
void Write(TDirectory* dir, const RunTimes& times);

// Reads the run_* objects from `dir`. Returns false if they are missing.
bool Read(TDirectory* dir, RunTimes& times);

// Reads the run times of a CALib run file (meta/run_*). Returns false if the file has none.
bool ReadRunFile(const std::string& fileName, RunTimes& times);

// Writes the run_info/ directory of a histogram file: one row per run (TTree "runs") and the combined values.
// Runs without times get start = stop = -1 in "runs" and are not counted in the combined values. `note` is stored
// as run_info/note if not empty (e.g. when only part of the entries were sorted).
void WriteSummary(TDirectory* dir, const std::vector<RunTimes>& runs, const std::string& note = "");

// Prints the run times (one line per run) and the combined run time.
void Print(const std::vector<RunTimes>& runs);
} // namespace CARunInfo

#endif // CARUNINFO_HPP

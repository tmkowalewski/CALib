#ifndef CALISTFILECONVERTER_HPP
#define CALISTFILECONVERTER_HPP

// Standard C++ includes
#include <cstdint>
#include <string>

// ROOT includes

// Project includes
#include "CARunInfo.hpp"

// Converts MVLC listfiles (mvme "*.mvmelst.zip" archives) into CALib run files ("*.CALib.tree.root", see
// CARawFormat.hpp).
//
// The MDPP modules are read out in multi-event mode: every readout delivers a block of several events per module.
// Each block is split into sub-events using the header word count, and the sub-events of all modules are merged
// into triggers by timestamp (|t_module - t_event| <= timestampWindow ticks), so a module that loses or gains an
// event does not shift the pairing for the rest of the run. A module without a sub-event in a trigger is marked
// absent (ts_offset = CARawFormat::kAbsent).
//
// The run start, stop and total time (BeginRun / EndRun / Pause / Resume system events) are stored in meta/ (see
// CARunInfo.hpp).
//
// Supported modules: mdpp16_scp, mdpp16_qdc. Other modules in the listfile (e.g. the caen_v830 scaler) are
// skipped with a message.
//
// Conversion needs the mesytec-mvlc library; CALib is built with it when the Makefile finds MVLC_DIR.
// Without it, Convert() throws and IsAvailable() returns false.
namespace CAListfileConverter
{
struct Options
{
    std::uint64_t timestampWindow  = 2;     // Max module timestamp difference (ticks) within one trigger
    bool          keepEmptyEvents  = false; // Also write triggers in which no module has any data
    int           compression      = 505;   // ROOT compression setting (505 = ZSTD level 5)
    size_t        maxQueuedEvents  = 100000; // Per-module backlog before a silent module is treated as absent
    bool          showProgress     = true;
};

struct Statistics
{
    std::uint64_t readouts       = 0; // DAQ readouts (blocks) with data from converted modules
    std::uint64_t subEvents      = 0; // Module sub-events decoded (all modules)
    std::uint64_t triggers       = 0; // Triggers built from the sub-events
    std::uint64_t written        = 0; // Triggers written to the tree
    std::uint64_t empty          = 0; // Triggers skipped because no module had data
    std::uint64_t incomplete     = 0; // Triggers in which at least one converted module was absent
    std::uint64_t badBlocks      = 0; // Module blocks with an inconsistent header word count (rest skipped)
    std::uint64_t duplicateHits  = 0; // Repeated channel within one sub-event (first value kept)
    std::uint64_t timeReversals  = 0; // Module timestamps that went backwards
    std::uint64_t forcedFlushes  = 0; // Triggers built while a module queue was empty (backlog limit reached)
    double        seconds        = 0;
    CARunInfo::RunTimes runTimes;      // Run start / stop / pauses from the listfile system events
};

// True if CALib was built with mesytec-mvlc support.
bool IsAvailable();

// True if `path` looks like an MVLC listfile archive (ends in ".zip").
bool IsListfile(const std::string& path);

// CALib run file name for a listfile: "<dir>/<stem>.CALib.tree.root", where <stem> is the listfile name without
// ".zip" and ".mvmelst" (70Ge_run208.mvmelst.zip -> 70Ge_run208.CALib.tree.root). An empty `dir` means the
// directory of the listfile.
std::string GetRunFileName(const std::string& listfile, const std::string& dir);

// Converts `listfile` into `outputFile`. The file is written as "<outputFile>.part" and renamed when complete, so
// an interrupted conversion never leaves a truncated run file behind.
Statistics Convert(const std::string& listfile, const std::string& outputFile, const Options& options = Options());

void PrintStatistics(const Statistics& stats);

// Reads the run start, stop and pause times of a listfile without converting it.
//   fullScan = false: BeginRun from the listfile preamble (read in well under a second) and the stop and pause times
//                     from the "messages.log" that mvme stores in the archive. The log is written in the DAQ
//                     computer's local time; its UTC offset is taken from the difference to BeginRun. Falls back to
//                     a full scan if the archive has no usable messages.log.
//   fullScan = true:  EndRun / Pause / Resume from the data stream (reads the whole listfile, minutes per GB).
CARunInfo::RunTimes ReadRunTimes(const std::string& listfile, bool fullScan = false);
} // namespace CAListfileConverter

#endif // CALISTFILECONVERTER_HPP

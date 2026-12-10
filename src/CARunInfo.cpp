// Standard C++ includes
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <memory>

// ROOT includes
#include <TFile.h>
#include <TNamed.h>
#include <TParameter.h>
#include <TTree.h>

// Project includes
#include "CARawFormat.hpp"
#include "CARunInfo.hpp"

namespace
{
const char* kStart   = "run_start";
const char* kStop    = "run_stop";
const char* kTime    = "run_time";
const char* kPaused  = "run_paused";
const char* kPauses  = "run_pauses";
const char* kText    = "run_times";
const char* kSource  = "run_time_source";

// The merge mode tells hadd how to combine the value of several files: '+' sum, 'm' minimum, 'M' maximum
void WriteValue(TDirectory* dir, const char* name, Long64_t value, char mergeMode = '+')
{
    TParameter<Long64_t> param(name, value, mergeMode);
    dir->WriteTObject(&param, name, "WriteDelete");
}

void WriteText(TDirectory* dir, const char* name, const std::string& text)
{
    TNamed named(name, text.c_str());
    dir->WriteTObject(&named, name, "WriteDelete");
}

bool ReadValue(TDirectory* dir, const char* name, Long64_t& value)
{
    std::unique_ptr<TParameter<Long64_t>> param(dir->Get<TParameter<Long64_t>>(name));
    if (!param) return false;
    value = param->GetVal();
    return true;
}
} // namespace

std::string CARunInfo::FormatTime(Long64_t unixTime)
{
    if (unixTime <= 0) return "unknown";
    const std::time_t t = static_cast<std::time_t>(unixTime);
    std::tm           local{};
    localtime_r(&t, &local);
    char text[64];
    std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S %z", &local);
    return text;
}

std::string CARunInfo::FormatDuration(Long64_t seconds)
{
    char text[64];
    if (seconds < 60)
        snprintf(text, sizeof(text), "%lld s", (long long)seconds);
    else if (seconds < 3600)
        snprintf(text, sizeof(text), "%lld min %02lld s", (long long)seconds / 60, (long long)seconds % 60);
    else
        snprintf(text, sizeof(text), "%lld h %02lld min %02lld s", (long long)seconds / 3600,
                 (long long)(seconds % 3600) / 60, (long long)seconds % 60);
    return text;
}

std::string CARunInfo::Summary(const RunTimes& times)
{
    if (!times.IsValid()) return "no run times";
    std::string text = "start " + FormatTime(times.start) + ", stop " + FormatTime(times.stop) + ", run time " +
                       std::to_string(times.GetRunTime()) + " s (" + FormatDuration(times.GetRunTime()) + ")";
    if (times.nPauses > 0)
        text += ", " + std::to_string(times.nPauses) + " pause(s) totalling " + std::to_string(times.paused) + " s";
    return text;
}

void CARunInfo::Write(TDirectory* dir, const RunTimes& times)
{
    TDirectory::TContext context(dir);
    WriteValue(dir, kStart, times.start, 'm');
    WriteValue(dir, kStop, times.stop, 'M');
    WriteValue(dir, kTime, times.GetRunTime());
    WriteValue(dir, kPaused, times.paused);
    WriteValue(dir, kPauses, times.nPauses);
    WriteText(dir, kText, Summary(times));
    WriteText(dir, kSource, times.source);
}

bool CARunInfo::Read(TDirectory* dir, RunTimes& times)
{
    if (!dir) return false;
    RunTimes result = times;
    if (!ReadValue(dir, kStart, result.start) || !ReadValue(dir, kStop, result.stop)) return false;
    ReadValue(dir, kPaused, result.paused);
    ReadValue(dir, kPauses, result.nPauses);
    std::unique_ptr<TNamed> source(dir->Get<TNamed>(kSource));
    if (source) result.source = source->GetTitle();
    times = result;
    return true;
}

bool CARunInfo::ReadRunFile(const std::string& fileName, RunTimes& times)
{
    times      = RunTimes();
    times.file = fileName;
    times.run  = std::filesystem::path(fileName).filename().string();
    for (const std::string& suffix : {std::string(CARawFormat::kFileSuffix), std::string(".tree.root"), std::string(".root")})
        if (times.run.size() > suffix.size() && times.run.compare(times.run.size() - suffix.size(), suffix.size(), suffix) == 0)
        {
            times.run.erase(times.run.size() - suffix.size());
            break;
        }

    std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "READ"));
    if (!file || file->IsZombie()) return false;
    return Read(file->GetDirectory(CARawFormat::kMetaDirectory), times);
}

void CARunInfo::WriteSummary(TDirectory* parent, const std::vector<RunTimes>& runs, const std::string& note)
{
    TDirectory* dir = parent->GetDirectory(kSummaryDirectory);
    if (!dir) dir = parent->mkdir(kSummaryDirectory, "Run start, stop and total time of the sorted runs", true);
    TDirectory::TContext context(dir);

    // One row per run
    std::string run, file, source;
    Long64_t    start, stop, runTime, paused, nPauses;
    TTree       tree("runs", "Run times of the sorted runs (Unix times and durations in s; -1 = unknown)");
    tree.SetDirectory(dir);
    tree.Branch("run", &run);
    tree.Branch("file", &file);
    tree.Branch("start", &start, "start/L");
    tree.Branch("stop", &stop, "stop/L");
    tree.Branch("run_time", &runTime, "run_time/L");
    tree.Branch("paused", &paused, "paused/L");
    tree.Branch("pauses", &nPauses, "pauses/L");
    tree.Branch("source", &source);

    RunTimes total;
    total.start = -1;
    total.stop  = -1;
    Long64_t sumRunTime = 0, nValid = 0;
    for (const auto& r : runs)
    {
        run     = r.run;
        file    = r.file;
        source  = r.source;
        start   = r.IsValid() ? r.start : -1;
        stop    = r.IsValid() ? r.stop : -1;
        runTime = r.IsValid() ? r.GetRunTime() : -1;
        paused  = r.IsValid() ? r.paused : -1;
        nPauses = r.IsValid() ? r.nPauses : -1;
        tree.Fill();

        if (!r.IsValid()) continue;
        nValid++;
        sumRunTime += r.GetRunTime();
        total.paused += r.paused;
        total.nPauses += r.nPauses;
        total.start = total.start < 0 ? r.start : std::min(total.start, r.start);
        total.stop  = std::max(total.stop, r.stop);
    }
    dir->WriteTObject(&tree, "runs", "WriteDelete");

    // Combined values: earliest start, latest stop, summed run time (not stop - start: runs need not be adjacent).
    // Start and stop are only written when known, so hadd's minimum / maximum never picks up a placeholder.
    if (nValid > 0)
    {
        WriteValue(dir, kStart, total.start, 'm');
        WriteValue(dir, kStop, total.stop, 'M');
    }
    WriteValue(dir, kTime, sumRunTime);
    WriteValue(dir, kPaused, total.paused);
    WriteValue(dir, kPauses, total.nPauses);
    WriteValue(dir, "n_runs", static_cast<Long64_t>(runs.size()));
    WriteValue(dir, "n_runs_with_times", nValid);

    // No text summary here: hadd cannot merge text, it would keep one stale copy per input file. Runs without
    // times are the rows of "runs" with start = -1 (and n_runs > n_runs_with_times).
    if (!note.empty()) WriteText(dir, "note", note);
}

void CARunInfo::Print(const std::vector<RunTimes>& runs)
{
    Long64_t sum = 0;
    size_t   nValid = 0;
    for (const auto& r : runs)
    {
        printf("[INFO]   %-20s %s\n", r.run.c_str(), Summary(r).c_str());
        if (r.IsValid())
        {
            sum += r.GetRunTime();
            nValid++;
        }
    }
    if (runs.size() > 1)
        printf("[INFO]   %zu of %zu run(s) with times, summed run time %lld s (%s)\n", nValid, runs.size(),
               (long long)sum, FormatDuration(sum).c_str());
}

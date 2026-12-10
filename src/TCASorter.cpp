// Standard C++ includes
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <thread>

// ROOT includes
#include <ROOT/TTreeProcessorMT.hxx>
#include <TChain.h>
#include <TFile.h>
#include <TNamed.h>
#include <TROOT.h>
#include <TStopwatch.h>
#include <TTree.h>

// Project includes
#include "CAConfiguration.hpp"
#include "CARawFormat.hpp"
#include "CARunInfo.hpp"
#include "CAUtilities.hpp"
#include "TCASorter.hpp"

namespace fs = std::filesystem;

namespace
{
// Format version string of a CALib run file, or "" if the file is not one (e.g. an mvme array tree).
std::string GetRunFileFormat(TFile* file)
{
    auto* format = file->Get<TNamed>((std::string(CARawFormat::kMetaDirectory) + "/" + CARawFormat::kFormatKey).c_str());
    return format ? format->GetTitle() : "";
}

std::string GetRunFileFormat(const std::string& fileName)
{
    std::unique_ptr<TFile> file(TFile::Open(fileName.c_str()));
    if (!file || file->IsZombie()) throw std::runtime_error("[ERROR] Cannot open input file " + fileName);
    return GetRunFileFormat(file.get());
}

// Parses "type=...;values=a,b,c" (meta/modules/<module>) into the value list.
std::vector<std::string> ParseValueNames(const std::string& description)
{
    std::vector<std::string> values;
    const auto               pos = description.find("values=");
    if (pos == std::string::npos) return values;
    std::stringstream ss(description.substr(pos + 7, description.find(';', pos) - pos - 7));
    std::string       value;
    while (std::getline(ss, value, ','))
        if (!value.empty()) values.push_back(value);
    return values;
}
} // namespace

TCASorter::TCASorter(TCAExperiment* experiment) : fExperiment(experiment), fNThreads(CAConfiguration::kMaxThreads)
{
    if (!experiment) throw std::runtime_error("[ERROR] TCASorter needs a valid TCAExperiment");
    fTreeDirectory                    = experiment->GetConversionDirectory();
    fConverterOptions.timestampWindow = experiment->GetTimestampWindow();
    fConverterOptions.keepEmptyEvents = experiment->GetKeepEmptyEvents();
}

void TCASorter::Configure(const CAUtilities::Args& args)
{
    SetNThreads(args.threadCount);
    if (args.maxEvents > 0) SetEntryRange(0, args.maxEvents);
    if (!args.treeDir.empty()) SetTreeDirectory(args.treeDir);
    SetReconvert(args.reconvert);
    SetConvertOnly(args.convertOnly);
}

std::vector<std::string> TCASorter::PrepareInputs(const std::vector<std::string>& inputFiles)
{
    std::vector<std::string> runFiles;
    for (const auto& input : inputFiles)
    {
        if (!CAListfileConverter::IsListfile(input))
        {
            runFiles.push_back(input);
            continue;
        }

        const std::string runFile = CAListfileConverter::GetRunFileName(input, fTreeDirectory);
        bool              reuse   = false;
        if (!fReconvert && fs::exists(runFile))
        {
            std::error_code ec;
            const bool      newer = fs::last_write_time(runFile, ec) >= fs::last_write_time(input, ec) && !ec;
            const bool      valid = GetRunFileFormat(runFile) == CARawFormat::kFormatVersion;
            reuse                 = newer && valid;
            if (!reuse)
                printf("[INFO] Existing %s is %s; converting again\n", runFile.c_str(),
                       !valid ? "not a current CALib run file" : "older than its listfile");
        }

        if (reuse)
            printf("[INFO] Using existing run file %s (--reconvert to convert %s again)\n", runFile.c_str(),
                   input.c_str());
        else
            CAListfileConverter::Convert(input, runFile, fConverterOptions);
        runFiles.push_back(runFile);
    }
    return runFiles;
}

TCASorter::~TCASorter()
{
}

TCATask* TCASorter::GetTask(const std::string& name) const
{
    for (const auto& task : fTasks)
        if (name == task->GetName()) return task.get();
    return nullptr;
}

TCATask& TCASorter::AddTask(const char* name, TCATask::TaskFunction function, TCATask::EStage stage)
{
    if (GetTask(name)) throw std::runtime_error("[ERROR] A task named \"" + std::string(name) + "\" already exists");
    if (!function) throw std::runtime_error("[ERROR] Task \"" + std::string(name) + "\" has no function");
    fTasks.push_back(std::make_unique<TCATask>(name, std::move(function), stage));
    return *fTasks.back();
}

TCAVariableHandle TCASorter::RegisterVariable(const std::string& name)
{
    for (size_t i = 0; i < fVariableNames.size(); i++)
        if (fVariableNames[i] == name) return TCAVariableHandle(i);
    fVariableNames.push_back(name);
    return TCAVariableHandle(fVariableNames.size() - 1);
}

void TCASorter::OrderTasks()
{
    std::stable_sort(fTasks.begin(), fTasks.end(),
                     [](const auto& a, const auto& b) { return a->GetStage() < b->GetStage(); });
}

void TCASorter::ValidateInput(const std::vector<std::string>& inputFiles, Long64_t& nEntries)
{
    using ESource = TCAInputLayout::ESource;
    if (inputFiles.empty()) throw std::runtime_error("[ERROR] No input files given");

    // --- Format: every input must have the same one ---
    const std::string format = GetRunFileFormat(inputFiles.front());
    if (!format.empty() && format != CARawFormat::kFormatVersion)
        throw std::runtime_error("[ERROR] " + inputFiles.front() + " has run file format \"" + format +
                                 "\", this CALib reads \"" + CARawFormat::kFormatVersion + "\" (convert it again)");
    for (size_t i = 1; i < inputFiles.size(); i++)
        if (GetRunFileFormat(inputFiles[i]) != format)
            throw std::runtime_error("[ERROR] Input files mix CALib run files and mvme trees (" + inputFiles.front() +
                                     ", " + inputFiles[i] + "); sort them separately");

    fLayout        = TCAInputLayout();
    fLayout.format = format.empty() ? TCAInputLayout::EFormat::kMvmeArrays : TCAInputLayout::EFormat::kCALibRaw;

    // Tree name: CALib run files always use the raw tree; mvme trees use the configuration or the first TTree
    std::string treeName = fExperiment->GetTreeName();
    if (fLayout.IsCALibRaw()) treeName = CARawFormat::kRawTreeName;
    if (treeName.empty()) treeName = CAUtilities::FindTreeName(inputFiles.front());
    if (treeName.empty()) throw std::runtime_error("[ERROR] No TTree found in " + inputFiles.front());
    fLayout.treeName = treeName;

    std::unique_ptr<TFile> file(TFile::Open(inputFiles.front().c_str()));
    if (!file || file->IsZombie()) throw std::runtime_error("[ERROR] Cannot open input file " + inputFiles.front());
    auto* tree = file->Get<TTree>(treeName.c_str());
    if (!tree) throw std::runtime_error("[ERROR] No TTree \"" + treeName + "\" in " + inputFiles.front());

    // --- Resolve every configured (module, filter). Missing ones read as NaN. ---
    const size_t nModules = fExperiment->GetNDAQModules();
    fLayout.filters.assign(nModules, {});
    fLayout.moduleStored.assign(nModules, false);
    fLayout.valueNames.assign(nModules, {});
    for (size_t m = 0; m < nModules; m++)
    {
        const auto*       module = fExperiment->GetDAQModule(m);
        const std::string name   = module->GetName();
        fLayout.filters[m].assign(module->GetNFilters(), TCAInputLayout::Filter());

        if (!fLayout.IsCALibRaw())
        {
            for (size_t f = 0; f < module->GetNFilters(); f++)
            {
                const std::string branch = module->GetBranchName(f);
                if (tree->GetBranch(branch.c_str()))
                    fLayout.filters[m][f].source = ESource::kArray;
                else
                    printf("[WARN] Branch \"%s\" not found in tree \"%s\"; it will read as NaN\n", branch.c_str(),
                           treeName.c_str());
            }
            continue;
        }

        const std::string metaPath = std::string(CARawFormat::kMetaDirectory) + "/" + CARawFormat::kModulesDirectory + "/" + name;
        auto*             meta     = file->Get<TNamed>(metaPath.c_str());
        if (!meta)
        {
            printf("[WARN] Module \"%s\" is not in run file %s; it will read as NaN\n", name.c_str(),
                   inputFiles.front().c_str());
            continue;
        }
        fLayout.moduleStored[m] = true;
        fLayout.valueNames[m]   = ParseValueNames(meta->GetTitle());

        const auto& values = fLayout.valueNames[m];
        for (size_t f = 0; f < module->GetNFilters(); f++)
        {
            auto&             filter     = fLayout.filters[m][f];
            const std::string filterName = module->GetFilterName(f);
            const auto        it         = std::find(values.begin(), values.end(), filterName);
            if (it != values.end())
            {
                filter.source     = ESource::kHitValue;
                filter.valueIndex = static_cast<int>(it - values.begin());
                filter.dither     = true;
            } else if (filterName == CARawFormat::kPileupFilter)
            {
                filter.source   = ESource::kHitFlag;
                filter.flagMask = CARawFormat::kPileup;
            } else if (filterName == CARawFormat::kOverflowFilter)
            {
                filter.source   = ESource::kHitFlag;
                filter.flagMask = CARawFormat::kOverflow;
            } else if (filterName == CARawFormat::kTimestampFilter)
            {
                filter.source = ESource::kModuleTimestamp;
            } else if (filterName == CARawFormat::kTrigTimeSuffix)
            {
                filter.source = ESource::kTriggerTime;
                filter.dither = true;
            } else
            {
                printf("[WARN] Filter \"%s\" of module \"%s\" is not stored in CALib run files; it will read as NaN\n",
                       filterName.c_str(), name.c_str());
            }
        }
    }

    // Count entries over all files
    TChain chain(treeName.c_str());
    for (const auto& name : inputFiles) chain.Add(name.c_str());
    nEntries = chain.GetEntries();
}

void TCASorter::Sort(const std::vector<std::string>& inputFiles, const std::string& outputFile)
{
    // --- Threading: must be configured before any TThreadedObject is created ---
    if (!ROOT::IsImplicitMTEnabled()) ROOT::EnableImplicitMT(fNThreads);
    ROOT::EnableThreadSafety();
    printf("[INFO] ROOT multithreading enabled with %u threads\n", ROOT::GetThreadPoolSize());

    // --- Convert listfiles (if any) ---
    const std::vector<std::string> runFiles = PrepareInputs(inputFiles);
    if (fConvertOnly)
    {
        printf("[INFO] Conversion only: not sorting\n");
        return;
    }
    if (outputFile.empty()) throw std::runtime_error("[ERROR] No output file given");

    // --- Validate input and prepare everything that is shared between workers ---
    Long64_t nEntries = 0;
    ValidateInput(runFiles, nEntries);
    const std::string& treeName = fLayout.treeName;

    const Long64_t first   = std::clamp<Long64_t>(fEntryRange.first, 0, nEntries);
    const Long64_t last    = fEntryRange.second > 0 ? std::min(fEntryRange.second, nEntries) : nEntries;
    const Long64_t nToSort = std::max<Long64_t>(0, last - first);
    printf("[INFO] Tree \"%s\": %lld entries in %zu file(s), sorting entries [%lld, %lld)\n", treeName.c_str(),
           nEntries, runFiles.size(), first, last);

    OrderTasks();
    std::vector<TCATask*> activeTasks;
    for (const auto& task : fTasks)
        if (task->IsEnabled()) activeTasks.push_back(task.get());
    if (activeTasks.empty()) printf("[WARN] No enabled tasks: the sort will not do anything\n");

    fHistogramManager.BuildAll();
    PrintInfo();

    // --- Event loop ---
    std::atomic<uint64_t> processed(0), rejected(0);
    std::atomic<bool>     done(false);
    std::thread           progressThread;
    if (fShowProgress)
        progressThread = std::thread(CAUtilities::DisplayProgressBar, std::cref(processed),
                                     static_cast<uint64_t>(nToSort), std::cref(done));

    // One task per worker limits TBB work stealing between TTreeProcessorMT tasks (see TylerSort)
    ROOT::TTreeProcessorMT::SetTasksPerWorkerHint(1);
    std::vector<std::string_view> fileViews(runFiles.begin(), runFiles.end());
    ROOT::TTreeProcessorMT        processor(fileViews, treeName, 0u, {first, last});

    const size_t nVariables   = fVariableNames.size();
    auto         processRange = [&](TTreeReader& reader) {
        TCAEvent event(fExperiment, reader, &fHistogramManager, fLayout, nVariables);

        uint64_t localProcessed = 0, localRejected = 0;
        while (reader.Next())
        {
            event.Reset();
            for (auto* task : activeTasks)
            {
                task->Execute(&event);
                if (event.IsRejected())
                {
                    localRejected++;
                    break;
                }
            }
            // Update the shared counter in batches to avoid contention between threads
            if (++localProcessed == 1000)
            {
                processed += localProcessed;
                localProcessed = 0;
            }
        }
        processed += localProcessed;
        rejected += localRejected;
    };

    TStopwatch timer;
    timer.Start();
    processor.Process(processRange);
    timer.Stop();

    done = true;
    if (progressThread.joinable()) progressThread.join();

    fNProcessed = static_cast<Long64_t>(processed.load());
    fNRejected  = static_cast<Long64_t>(rejected.load());
    printf("[INFO] Processed %lld entries in %.2f s (%.0f entries/s), %lld rejected by tasks\n", fNProcessed,
           timer.RealTime(), fNProcessed / std::max(timer.RealTime(), 1e-9), fNRejected);

    // --- Output ---
    std::unique_ptr<TFile> outFile(TFile::Open(outputFile.c_str(), "RECREATE"));
    if (!outFile || outFile->IsZombie()) throw std::runtime_error("[ERROR] Cannot create output file " + outputFile);
    fHistogramManager.WriteAll(outFile.get());

    // Run start / stop / total time of every sorted run (from the run files' meta/ directory)
    std::vector<CARunInfo::RunTimes> runTimes;
    for (const auto& runFile : runFiles)
    {
        CARunInfo::RunTimes times;
        CARunInfo::ReadRunFile(runFile, times); // Leaves times invalid if the file has none (e.g. an mvme tree)
        runTimes.push_back(times);
    }
    std::string note;
    if (first > 0 || last < nEntries)
        note = "Only entries [" + std::to_string(first) + ", " + std::to_string(last) + ") of " +
               std::to_string(nEntries) + " were sorted; the run times are those of the complete runs";
    CARunInfo::WriteSummary(outFile.get(), runTimes, note);
    printf("[INFO] Run times:\n");
    CARunInfo::Print(runTimes);
    if (!note.empty()) printf("[WARN] %s\n", note.c_str());

    outFile->Close();
    printf("[INFO] Saved %zu histograms to %s\n", fHistogramManager.GetNHistograms(), outputFile.c_str());
}

void TCASorter::PrintInfo() const
{
    printf("=================== Sort configuration =================\n");
    printf("  Experiment: %s\n", fExperiment->GetName());
    printf("  Tasks (execution order):\n");
    for (const auto& task : fTasks) task->PrintInfo();
    if (!fVariableNames.empty())
    {
        printf("  Event variables:");
        for (const auto& name : fVariableNames) printf(" %s", name.c_str());
        printf("\n");
    }
    fHistogramManager.PrintInfo();
    printf("========================================================\n");
}

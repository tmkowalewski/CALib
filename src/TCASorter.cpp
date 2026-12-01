// Standard C++ includes
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <thread>

// ROOT includes
#include <ROOT/TTreeProcessorMT.hxx>
#include <TChain.h>
#include <TFile.h>
#include <TROOT.h>
#include <TStopwatch.h>
#include <TTree.h>

// Project includes
#include "CAConfiguration.hpp"
#include "CAUtilities.hpp"
#include "TCASorter.hpp"

TCASorter::TCASorter(TCAExperiment* experiment) : fExperiment(experiment), fNThreads(CAConfiguration::kMaxThreads)
{
    if (!experiment) throw std::runtime_error("[ERROR] TCASorter needs a valid TCAExperiment");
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

std::string TCASorter::ValidateInput(const std::vector<std::string>& inputFiles, Long64_t& nEntries)
{
    if (inputFiles.empty()) throw std::runtime_error("[ERROR] No input files given");

    // Tree name: from the configuration, otherwise the first TTree of the first file
    std::string treeName = fExperiment->GetTreeName();
    if (treeName.empty()) treeName = CAUtilities::FindTreeName(inputFiles.front());
    if (treeName.empty()) throw std::runtime_error("[ERROR] No TTree found in " + inputFiles.front());

    std::unique_ptr<TFile> file(TFile::Open(inputFiles.front().c_str()));
    if (!file || file->IsZombie()) throw std::runtime_error("[ERROR] Cannot open input file " + inputFiles.front());
    auto* tree = file->Get<TTree>(treeName.c_str());
    if (!tree) throw std::runtime_error("[ERROR] No TTree \"" + treeName + "\" in " + inputFiles.front());

    // Check every configured "<module>.<filter>" branch. Missing ones are disabled (NaN on access).
    fAvailableFilters.assign(fExperiment->GetNDAQModules(), {});
    for (size_t m = 0; m < fExperiment->GetNDAQModules(); m++)
    {
        const auto* module = fExperiment->GetDAQModule(m);
        fAvailableFilters[m].assign(module->GetNFilters(), false);
        for (size_t f = 0; f < module->GetNFilters(); f++)
        {
            const std::string branch = module->GetBranchName(f);
            fAvailableFilters[m][f]  = tree->GetBranch(branch.c_str()) != nullptr;
            if (!fAvailableFilters[m][f])
                printf("[WARN] Branch \"%s\" not found in tree \"%s\"; it will read as NaN\n", branch.c_str(),
                       treeName.c_str());
        }
    }

    // Count entries over all files
    TChain chain(treeName.c_str());
    for (const auto& name : inputFiles) chain.Add(name.c_str());
    nEntries = chain.GetEntries();

    return treeName;
}

void TCASorter::Sort(const std::vector<std::string>& inputFiles, const std::string& outputFile)
{
    // --- Threading: must be configured before any TThreadedObject is created ---
    if (!ROOT::IsImplicitMTEnabled()) ROOT::EnableImplicitMT(fNThreads);
    ROOT::EnableThreadSafety();
    printf("[INFO] ROOT multithreading enabled with %u threads\n", ROOT::GetThreadPoolSize());

    // --- Validate input and prepare everything that is shared between workers ---
    Long64_t          nEntries = 0;
    const std::string treeName = ValidateInput(inputFiles, nEntries);

    const Long64_t first   = std::clamp<Long64_t>(fEntryRange.first, 0, nEntries);
    const Long64_t last    = fEntryRange.second > 0 ? std::min(fEntryRange.second, nEntries) : nEntries;
    const Long64_t nToSort = std::max<Long64_t>(0, last - first);
    printf("[INFO] Tree \"%s\": %lld entries in %zu file(s), sorting entries [%lld, %lld)\n", treeName.c_str(),
           nEntries, inputFiles.size(), first, last);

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
    std::vector<std::string_view> fileViews(inputFiles.begin(), inputFiles.end());
    ROOT::TTreeProcessorMT        processor(fileViews, treeName, 0u, {first, last});

    const size_t nVariables   = fVariableNames.size();
    auto         processRange = [&](TTreeReader& reader) {
        TCAEvent event(fExperiment, reader, &fHistogramManager, fAvailableFilters, nVariables);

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

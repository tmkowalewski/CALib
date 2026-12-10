// Adds the run start, stop and total time to existing CALib run files ("*.CALib.tree.root") that were converted
// before the converter stored them, so the runs do not have to be converted again.
//
// The times are read from each run's listfile (CAListfileConverter::ReadRunTimes) and written to the run file's
// meta/ directory (see CARunInfo.hpp). The file is opened in UPDATE mode: ROOT appends the new objects and rewrites
// the directory index, the trees are not touched. Every file is reopened afterwards to check the result.
//
// Usage:  AddRunTimes [options] <run files...>
//         AddRunTimes -l /mnt/Data_B/70Ge_Kowalewski/listfiles data/trees/*.CALib.tree.root

// Standard C++ includes
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <memory>

// ROOT includes
#include <TFile.h>
#include <TNamed.h>
#include <TTree.h>

// CALib includes
#include "CALib.hpp"

namespace fs = std::filesystem;
namespace po = boost::program_options;

namespace
{
// Listfile of a run file: the path stored at conversion (meta/source), else <listfileDir>/<run>.mvmelst.zip
std::string FindListfile(TFile* file, const std::string& run, const std::string& listfileDir)
{
    std::unique_ptr<TNamed> source(file->Get<TNamed>((std::string(CARawFormat::kMetaDirectory) + "/source").c_str()));
    if (source && fs::exists(source->GetTitle())) return source->GetTitle();
    if (!listfileDir.empty())
        for (const char* ext : {".mvmelst.zip", ".mvlclst.zip", ".zip"})
        {
            const fs::path candidate = fs::path(listfileDir) / (run + ext);
            if (fs::exists(candidate)) return candidate.string();
        }
    return "";
}
} // namespace

int main(int argc, char* argv[])
{
    po::options_description desc("AddRunTimes: add run start/stop/total time to existing CALib run files");
    // clang-format off
    desc.add_options()
        ("help,h", "Show this help")
        ("listfile-dir,l", po::value<std::string>()->default_value(""), "Directory with the listfiles (used if meta/source is missing or moved)")
        ("full-scan", po::bool_switch()->default_value(false), "Read EndRun/Pause/Resume from the whole listfile instead of messages.log")
        ("force,f", po::bool_switch()->default_value(false), "Replace run times that are already stored")
        ("dry-run,n", po::bool_switch()->default_value(false), "Only print the times, do not change any file")
        ("input", po::value<std::vector<std::string>>()->multitoken(), "CALib run files");
    // clang-format on
    po::positional_options_description pos;
    pos.add("input", -1);
    po::variables_map vm;
    try
    {
        po::store(po::command_line_parser(argc, argv).options(desc).positional(pos).run(), vm);
        po::notify(vm);
    } catch (const po::error& e)
    {
        std::cerr << "[ERROR] " << e.what() << "\n" << desc << std::endl;
        return 1;
    }
    if (vm.count("help") || !vm.count("input"))
    {
        std::cout << "Usage: " << argv[0] << " [options] <run files...>\n" << desc << std::endl;
        return vm.count("help") ? 0 : 1;
    }

    const std::string listfileDir = vm["listfile-dir"].as<std::string>();
    const bool        fullScan    = vm["full-scan"].as<bool>();
    const bool        force       = vm["force"].as<bool>();
    const bool        dryRun      = vm["dry-run"].as<bool>();

    int nAdded = 0, nSkipped = 0, nFailed = 0;
    for (const auto& runFile : vm["input"].as<std::vector<std::string>>())
    {
        CARunInfo::RunTimes existing;
        const bool          hasTimes = CARunInfo::ReadRunFile(runFile, existing);
        const std::string   run      = existing.run;
        try
        {
            // --- Checks (read only) ---
            std::string listfile;
            Long64_t    entries = -1;
            {
                std::unique_ptr<TFile> file(TFile::Open(runFile.c_str(), "READ"));
                if (!file || file->IsZombie()) throw std::runtime_error("cannot open the file");
                std::unique_ptr<TNamed> format(file->Get<TNamed>(
                    (std::string(CARawFormat::kMetaDirectory) + "/" + CARawFormat::kFormatKey).c_str()));
                if (!format) throw std::runtime_error("not a CALib run file (no meta/format)");
                if (hasTimes && !force)
                {
                    printf("[SKIP] %-20s already has run times: %s\n", run.c_str(), CARunInfo::Summary(existing).c_str());
                    nSkipped++;
                    continue;
                }
                auto* tree = file->Get<TTree>(CARawFormat::kRawTreeName);
                if (!tree) throw std::runtime_error("no raw tree");
                entries  = tree->GetEntries();
                listfile = FindListfile(file.get(), run, listfileDir);
                if (listfile.empty()) throw std::runtime_error("listfile not found (give --listfile-dir)");
            }

            // --- Times from the listfile ---
            CARunInfo::RunTimes times = CAListfileConverter::ReadRunTimes(listfile, fullScan);
            times.run                 = run;
            if (!times.IsValid()) throw std::runtime_error("no valid run times in " + listfile);
            if (dryRun)
            {
                printf("[DRY]  %-20s %s  [%s]\n", run.c_str(), CARunInfo::Summary(times).c_str(), times.source.c_str());
                nAdded++;
                continue;
            }

            // --- Write ---
            {
                std::unique_ptr<TFile> file(TFile::Open(runFile.c_str(), "UPDATE"));
                if (!file || file->IsZombie()) throw std::runtime_error("cannot open the file for writing");
                TDirectory* meta = file->GetDirectory(CARawFormat::kMetaDirectory);
                if (!meta) throw std::runtime_error("no meta directory");
                CARunInfo::Write(meta, times);
                file->Close(); // Writes the updated directory index
            }

            // --- Verify ---
            CARunInfo::RunTimes check;
            if (!CARunInfo::ReadRunFile(runFile, check) || check.start != times.start || check.stop != times.stop ||
                check.paused != times.paused)
                throw std::runtime_error("verification failed: run times not read back correctly");
            {
                std::unique_ptr<TFile> file(TFile::Open(runFile.c_str(), "READ"));
                auto*                  tree = file ? file->Get<TTree>(CARawFormat::kRawTreeName) : nullptr;
                if (!tree || tree->GetEntries() != entries)
                    throw std::runtime_error("verification failed: raw tree entries changed");
            }
            printf("[OK]   %-20s %s\n", run.c_str(), CARunInfo::Summary(times).c_str());
            nAdded++;
        } catch (const std::exception& e)
        {
            printf("[FAIL] %-20s %s: %s\n", run.c_str(), runFile.c_str(), e.what());
            nFailed++;
        }
    }
    printf("[INFO] %s %d, skipped %d (already had times), failed %d\n", dryRun ? "would add" : "added", nAdded, nSkipped,
           nFailed);
    return nFailed ? 2 : 0;
}

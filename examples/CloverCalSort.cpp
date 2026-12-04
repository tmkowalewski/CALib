// CALib equivalent of `TylerSort --mode cal` restricted to the clover_cross and clover_back modules.
//
// Produces the same histograms (names, titles, binning and output directories) as TylerSort's "cal" mode:
//   clover_cross/cc_chE  calibrated energy vs. channel (0-15)
//   clover_cross/cc_sum  calibrated crystal energy vs. clover on the module (0-3)
//   clover_cross/cc_abE  add-back energy vs. clover on the module (0-3)
//   clover_back/cb_chE, cb_sum, cb_abE  (same for clover_back)
// No coincidences, no CeBr, no raw spectra.
//
// As in TylerSort, a crosstalk correction (-x) only affects the add-back: chE/sum are filled in the kBuild
// stage, i.e. before ApplyDetectorCorrections modifies the channel hits in kCorrect.
//
// Build:  make bin/CloverCalSort
// Run:    bin/CloverCalSort -c examples/70Ge_clovers.toml -g data/gain_correction/70Ge_run208.cags
//                           -o out.root data/trees/70Ge_run208.tree.root [-t 15] [-x xtalk.caxt]

// Standard C++ includes
#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>
#include <vector>

// ROOT includes
#include <TH2D.h>

// CALib includes (use <CALib/CALib.hpp> once the library is installed with `make install`)
#include "CALib.hpp"

/* #region Constants, histograms and lookup tables --------------------------------------------------------- */

constexpr double kMaxEnergy    = 10000.0; // keV
constexpr double kEnergyPerBin = 0.5;     // keV
constexpr int    kEnergyBins   = static_cast<int>(kMaxEnergy / kEnergyPerBin);
constexpr int    kChannels     = 16; // Channels per MDPP-16
constexpr int    kClovers      = 4;  // Clovers per module

// Module slots, in the order TylerSort uses them
const std::array<std::string, 2> kModules  = {"clover_cross", "clover_back"};
const std::array<std::string, 2> kPrefixes = {"cc", "cb"};
const std::array<std::string, 2> kTitles   = {"Clover Cross", "Clover Back"};

// Histogram handles, indexed by module slot
std::array<TCAHistogramHandle<TH2D>, 2> hChE, hSum, hAbE;

// Detector ID -> module slot / clover index on that module. Resolved in main(), read-only in the tasks.
std::vector<int> gSlot, gClover;

/* #endregion */

/* #region Tasks ------------------------------------------------------------------------------------------- */

// [kBuild, after BuildChannelHits] Calibrated energy of every crystal: per channel and per clover.
void FillChannelEnergies(TCAEvent* event)
{
    for (size_t d = 0; d < gSlot.size(); d++)
    {
        const int slot = gSlot[d];
        for (const auto& hit : event->GetChannelHits(d))
        {
            event->Fill(hChE[slot], hit.fEnergy, static_cast<double>(hit.fChannel->GetChannelIndex()));
            event->Fill(hSum[slot], hit.fEnergy, static_cast<double>(gClover[d]));
        }
    }
}

// [kFill] Add-back energy per clover.
void FillAddBack(TCAEvent* event)
{
    for (const auto& hit : event->GetDetectorHits())
    {
        const size_t d = hit.fDetector->GetDetectorID();
        event->Fill(hAbE[gSlot[d]], hit.fEnergy, static_cast<double>(gClover[d]));
    }
}

/* #endregion */

int main(int argc, char* argv[])
{
    auto args = CAUtilities::ParseArguments(argc, argv);
    CAUtilities::PrintConfiguration(args);

    // --- Experiment ---
    TCAExperiment experiment(args.configFile);
    experiment.LoadCalibrations(args.gainMatchFile, args.calibrationDir, args.xtalkFile);

    // Map every detector to (module slot, clover index on the module). Clover index = first channel / 4,
    // which is how TylerSort numbers the clovers (det = channel / 4).
    gSlot.assign(experiment.GetNDetectors(), -1);
    gClover.assign(experiment.GetNDetectors(), -1);
    for (const auto& detector : experiment.GetDetectors())
    {
        const auto* channel = detector->GetChannel(0);
        const auto  it      = std::find(kModules.begin(), kModules.end(), channel->GetModule()->GetName());
        if (!detector->IsType("clover") || it == kModules.end())
            throw std::runtime_error("[ERROR] CloverCalSort expects only clovers on clover_cross/clover_back; got " +
                                     std::string(detector->GetName()));
        gSlot[detector->GetDetectorID()]   = static_cast<int>(it - kModules.begin());
        gClover[detector->GetDetectorID()] = static_cast<int>(channel->GetChannelIndex() / 4);
    }

    const auto& detectors = experiment.GetDetectors();
    const bool  hasCrosstalk =
        std::any_of(detectors.begin(), detectors.end(), [](const auto& det) { return det->HasHitCorrection(); });

    // --- Sorter ---
    TCASorter sorter(&experiment);
    sorter.Configure(args); // threads, -n, and listfile conversion options (--tree-dir, --reconvert, --convert-only)

    // --- Histograms (same names/titles/binning as TylerSort's Histograms.hpp, "cal" mode) ---
    auto& hm = sorter.GetHistogramManager();
    for (size_t s = 0; s < kModules.size(); s++)
    {
        const char* dir = kModules[s].c_str();
        const char* p   = kPrefixes[s].c_str();
        const char* t   = kTitles[s].c_str();
        hChE[s]         = hm.Add<TH2D>(dir, Form("%s_chE", p), Form("%s Energy;Energy (keV);Channel;Counts/Bin", t),
                               kEnergyBins, 0.0, kMaxEnergy, kChannels, 0, kChannels);
        hSum[s] =
            hm.Add<TH2D>(dir, Form("%s_sum", p), Form("%s Energy (Detector Sum);Energy (keV);Detector;Counts/Bin", t),
                         kEnergyBins, 0.0, kMaxEnergy, kClovers, 0, kClovers);
        hAbE[s] = hm.Add<TH2D>(dir, Form("%s_abE", p),
                               Form("%s Energy (Detector Addback);Energy (keV);Detector;Counts/Bin", t), kEnergyBins,
                               0.0, kMaxEnergy, kClovers, 0, kClovers);
    }

    // --- Tasks ---
    sorter.AddTask("BuildChannelHits", CATasks::BuildChannelHits, TCATask::kBuild);
    sorter.AddTask("FillChannelEnergies", FillChannelEnergies, TCATask::kBuild); // before any crosstalk correction
    sorter.AddTask("ApplyCrosstalkCorrection", CATasks::ApplyDetectorCorrections, TCATask::kCorrect)
        .SetEnabled(hasCrosstalk);
    sorter.AddTask("CalcAddbackEnergies", CATasks::CalcAddbackEnergies, TCATask::kCompute);
    sorter.AddTask("FillAddBack", FillAddBack, TCATask::kFill);

    sorter.Sort(args.inputFiles, args.outputFile);
    return 0;
}

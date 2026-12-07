// Example CALib sorting program.
//
// Shows the intended structure of a user sort:
//   1. parse the command line and load the experiment configuration,
//   2. declare histograms and per-event variables,
//   3. write task functions with the signature void(TCAEvent*),
//   4. register library tasks and user tasks with the sorter, choosing when they run,
//   5. call Sort().
//
// Build:  make examples
// Run:    bin/ExampleSort -c examples/70Ge.toml -o out.root data/trees/70Ge_run001.tree.root -n 1000000

// Standard C++ includes
#include <algorithm>
#include <cmath>
#include <vector>

// ROOT includes
#include <TH1D.h>
#include <TH2D.h>

// CALib includes (use <CALib/CALib.hpp> once the library is installed with `make install`)
#include "CALib.hpp"

namespace po = boost::program_options;

/* #region Histograms and variables ------------------------------------------------------------------- */

// Constants
constexpr double kMaxEnergy    = 10000.0; // keV
constexpr double kEnergyPerBin = 0.5;     // keV
constexpr int    kADCBins      = 1 << 16; // 16-bit digitizers
constexpr int    kEnergyBins   = static_cast<int>(kMaxEnergy / kEnergyPerBin);

// Histogram handles (filled from tasks). One raw-amplitude histogram per module is created in main().
std::vector<TCAHistogramHandle<TH2D>> hRawEnergy; // [module] raw energy filter vs channel
TCAHistogramHandle<TH2D>              hChannelEnergy;
TCAHistogramHandle<TH2D>              hAddBackEnergy;
TCAHistogramHandle<TH2D>              hAddBackEnergyNoXT; // add-back before crosstalk correction (for comparison)
TCAHistogramHandle<TH1D>              hAddBackMult;
TCAHistogramHandle<TH2D>              hGeGe;

// Per-event variable: indices (into event->GetDetectorHits()) of clover hits
TCAVariableHandle vCloverHits;

/* #endregion */

/* #region User tasks -------------------------------------------------------------------------------- */

// [kFill] Raw spectra for every channel of every module, independent of detector assignment.
void FillRawSpectra(TCAEvent* event)
{
    const auto* experiment = event->GetExperiment();
    for (size_t m = 0; m < experiment->GetNDAQModules(); m++)
    {
        const auto* module = experiment->GetDAQModule(m);
        for (size_t ch = 0; ch < module->GetNChannels(); ch++)
        {
            const double raw = event->GetRaw(m, module->GetEnergyFilter(), ch);
            if (!std::isnan(raw)) event->Fill(hRawEnergy[m], raw, ch);
        }
    }
}

// [kFill] Calibrated energy of every channel hit, indexed by global channel ID.
void FillCalibratedSpectra(TCAEvent* event)
{
    for (size_t d = 0; d < event->GetExperiment()->GetNDetectors(); d++)
        for (const auto& hit : event->GetChannelHits(d)) event->Fill(hChannelEnergy, hit.fEnergy, hit.fChannel->GetChannelID());
}

// [kBuild, after BuildChannelHits] Add-back of every clover from the channel hits *before* the crosstalk
// correction modifies them in the kCorrect stage. Filled only to compare with the corrected "abE".
void FillUncorrectedAddBack(TCAEvent* event)
{
    for (const auto* detector : event->GetExperiment()->GetDetectorsOfType("clover"))
    {
        TCADetectorHit hit;
        if (CAAddBack::GetAddBackHit(event->GetChannelHits(detector), detector->GetAddBackThreshold(), detector->GetAddBackWindow(), hit))
            event->Fill(hAddBackEnergyNoXT, hit.fEnergy, detector->GetDetectorID());
    }
}

// [kCompute] Collect the clover detector hits so later tasks do not need to search for them again.
void SelectCloverHits(TCAEvent* event)
{
    auto&       cloverHits = event->GetVariable(vCloverHits);
    const auto& hits       = event->GetDetectorHits();
    for (size_t i = 0; i < hits.size(); i++)
        if (hits[i].fDetector->IsType("clover")) cloverHits.push_back(i);
}

// [kFill] Add-back spectra per clover detector and add-back crystal multiplicity.
void FillAddBackSpectra(TCAEvent* event)
{
    const auto& hits = event->GetDetectorHits();
    for (double idx : event->GetVariable(vCloverHits))
    {
        const auto& hit = hits[static_cast<size_t>(idx)];
        event->Fill(hAddBackEnergy, hit.fEnergy, hit.fDetector->GetDetectorID());
        event->Fill(hAddBackMult, hit.fMultiplicity);
    }
}

/* #endregion */

int main(int argc, char* argv[])
{
    // --- Command line (with program-specific options) ---
    po::options_description userOptions("ExampleSort options");
    userOptions.add_options()("no-raw", po::bool_switch()->default_value(false), "Do not fill raw spectra")("no-xtalk", po::bool_switch()->default_value(false),
                                                                                                            "Do not apply the crosstalk correction");
    auto args = CAUtilities::ParseArguments(argc, argv, &userOptions);
    CAUtilities::PrintConfiguration(args);

    // --- Experiment ---
    // LoadCalibrations reads [calibration] crosstalk_file (or -x/--xtfile) and installs one crosstalk
    // matrix per clover as that detector's hit correction (TCADetector::SetHitCorrection).
    TCAExperiment experiment(args.configFile);
    experiment.LoadCalibrations(args.gainMatchFile, args.calibrationDir, args.xtalkFile);
    experiment.PrintInfo();

    const auto& detectors    = experiment.GetDetectors();
    const bool  hasCrosstalk = std::any_of(detectors.begin(), detectors.end(), [](const auto& detector) { return detector->HasHitCorrection(); });

    // --- Sorter ---
    TCASorter sorter(&experiment);
    sorter.SetNThreads(args.threadCount);
    if (args.maxEvents > 0) sorter.SetEntryRange(0, args.maxEvents);

    // --- Histograms ---
    auto& hm = sorter.GetHistogramManager();
    for (const auto& module : experiment.GetDAQModules())
    {
        const int nCh = static_cast<int>(module->GetNChannels());
        hRawEnergy.push_back(hm.Add<TH2D>(module->GetName(), Form("%s_raw", module->GetName()), Form("%s raw %s;ADC;Channel;Counts", module->GetName(), module->GetModuleType().energyFilter.c_str()),
                                          kADCBins, 0, kADCBins, nCh, 0, nCh));
    }
    const int nChannels  = static_cast<int>(experiment.GetNChannels());
    const int nDetectors = static_cast<int>(experiment.GetNDetectors());
    hChannelEnergy       = hm.Add<TH2D>("energy", "chE", "Channel energy;Energy (keV);Channel ID;Counts", kEnergyBins, 0, kMaxEnergy, nChannels, 0, nChannels);
    hAddBackEnergy       = hm.Add<TH2D>("energy", "abE", "Add-back energy;Energy (keV);Detector ID;Counts", kEnergyBins, 0, kMaxEnergy, nDetectors, 0, nDetectors);
    hAddBackEnergyNoXT   = hm.Add<TH2D>("energy", "abE_noxt", "Add-back energy (no crosstalk corr.);Energy (keV);Detector ID;Counts", kEnergyBins, 0, kMaxEnergy, nDetectors, 0, nDetectors);
    hAddBackMult         = hm.Add<TH1D>("energy", "abM", "Add-back multiplicity;Crystals;Counts", 5, 0, 5);

    // --- Variables ---
    vCloverHits = sorter.RegisterVariable("clover_hits");

    // --- Tasks: library tasks first, then user tasks. Stages decide the order; conditions decide when. ---
    sorter.AddTask("BuildChannelHits", CATasks::BuildChannelHits, TCATask::kBuild);
    sorter.AddTask("FillUncorrectedAddBack", FillUncorrectedAddBack, TCATask::kBuild); // sees uncorrected hits

    // Crosstalk correction: runs every detector's hit correction (the loaded crosstalk matrices) on its channel
    // hits. It sits in kCorrect, so every kCompute/kFill task (add-back, channel spectra, ...) sees corrected
    // energies. Disabled if no matrices were loaded or --no-xtalk was given.
    sorter.AddTask("ApplyCrosstalkCorrection", CATasks::ApplyDetectorCorrections, TCATask::kCorrect).SetEnabled(hasCrosstalk && !args.vm["no-xtalk"].as<bool>());
    sorter.AddTask("CalcAddbackEnergies", CATasks::CalcAddbackEnergies, TCATask::kCompute);
    sorter.AddTask("SelectCloverHits", SelectCloverHits, TCATask::kCompute);

    sorter.AddTask("FillRawSpectra", FillRawSpectra, TCATask::kFill).SetEnabled(!args.vm["no-raw"].as<bool>());
    sorter.AddTask("FillCalibratedSpectra", FillCalibratedSpectra, TCATask::kFill);
    sorter.AddTask("FillAddBackSpectra", FillAddBackSpectra, TCATask::kFill);

    // --- Go ---
    sorter.Sort(args.inputFiles, args.outputFile);
    return 0;
}

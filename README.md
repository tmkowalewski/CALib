# CALib

A general, task-based framework for sorting clover-array NRF data recorded with the Mesytec DAQ
(MVLC controller + MDPP modules) and converted to ROOT trees (`<module>.<filter>` double-array branches).

The experiment layout (modules, detectors, calibrations) lives in a TOML file; the physics lives in small
user **task** functions `void Task(TCAEvent* event)` that a `TCASorter` runs on every event in parallel.

## Building

```bash
make            # lib/libCALib.so
make examples   # bin/ExampleSort (linked against the local library)
make install    # ~/.local/lib/libCALib.so + ~/.local/include/CALib/*.hpp
```

Dependencies: ROOT (with IMT), Boost.ProgramOptions, [toml++](https://github.com/marzer/tomlplusplus)
(header only, only needed to build the library: `make TOMLPP_DIR=/path/to/tomlplusplus/include`).

## Architecture

| Class / namespace | Role |
|---|---|
| `TCAExperiment` | Loads the TOML configuration; owns modules and detectors; loads calibrations |
| `TCADAQModule` | One digitizer (e.g. `clover_cross`, an MDPP-16 SCP); owns its `TCAChannel`s and knows its filters |
| `CAModuleTypes` | Registry of module types (channels, filters, energy/time filter, ns per time bin) |
| `TCAChannel` | One module input; links to its detector + segment; holds gain match & energy calibration |
| `TCADetector` | Generic detector (clover, CeBr, ...) made of channels; position, add-back settings, optional hit correction |
| `TCAChannelHit`, `TCADetectorHit` | Per-event hit records (channel level / detector level, e.g. add-back) |
| `TCAEvent` | Per-thread view of one entry: raw branch access, hits, user variables, thread-local histograms, veto |
| `TCATask` | A `void(TCAEvent*)` callable + stage (when) + optional condition (whether) + enabled flag |
| `TCAHistogram`, `TCAHistogramManager` | Thread-safe histograms declared up front, written to directories in the output file |
| `TCASorter` | Validates input, orders tasks, runs `ROOT::TTreeProcessorMT`, merges and writes histograms |
| `CATasks` | Library tasks: `BuildChannelHits`, `ApplyDetectorCorrections`, `CalcAddbackEnergies` |
| `CAAddBack`, `CACalibration`, `CAUtilities` | Add-back algorithm, calibration/gain-match readers, CLI parsing & helpers |

### Task stages

Tasks run in stage order; within a stage, in the order they were added.

| Stage | Typical use |
|---|---|
| `kBuild` | Raw data → channel hits (`CATasks::BuildChannelHits`) |
| `kCorrect` | Corrections on hits (crosstalk, time alignment) |
| `kCompute` | Derived quantities (add-back, multiplicities, coincidence lists) |
| `kFilter` | Event selection; call `event->Reject()` to skip the remaining tasks |
| `kFill` | Fill histograms |

## Writing a sort

```cpp
#include <CALib/CALib.hpp>

TCAHistogramHandle<TH2D> hAB;

void FillAddBack(TCAEvent* event)
{
    for (const auto& hit : event->GetDetectorHits())
        if (hit.fDetector->IsType("clover")) event->Fill(hAB, hit.fEnergy, hit.fDetector->GetDetectorID());
}

int main(int argc, char* argv[])
{
    auto args = CAUtilities::ParseArguments(argc, argv);
    TCAExperiment experiment(args.configFile);
    experiment.LoadCalibrations(args.gainMatchFile, args.calibrationDir);

    TCASorter sorter(&experiment);
    sorter.SetNThreads(args.threadCount);
    hAB = sorter.GetHistogramManager().Add<TH2D>("clover", "abE", "Add-back;E (keV);Detector", 20000, 0, 10000, 24, 0, 24);

    sorter.AddTask("BuildChannelHits", CATasks::BuildChannelHits, TCATask::kBuild);
    sorter.AddTask("CalcAddbackEnergies", CATasks::CalcAddbackEnergies, TCATask::kCompute);
    sorter.AddTask("FillAddBack", FillAddBack, TCATask::kFill);

    sorter.Sort(args.inputFiles, args.outputFile);
}
```

See [examples/ExampleSort.cpp](examples/ExampleSort.cpp) for user variables, conditional tasks and
custom command-line options, and [examples/70Ge.toml](examples/70Ge.toml) for the configuration format.

```bash
bin/ExampleSort -c examples/70Ge.toml -o out.root run001.tree.root [run002.tree.root ...] [-t 8] [-n 1000000]
```

### Rules for task functions

* Tasks run concurrently on different threads, each with its own `TCAEvent`. Only modify state through the
  event (hits, variables, histograms); read-only access to the experiment is safe.
* Declare histograms (`TCAHistogramManager::Add`) and variables (`TCASorter::RegisterVariable`) before `Sort()`.
* Resolve names to indices (module IDs, filter indices, handles) outside the event loop.

# CALib

A general, task-based framework for sorting clover-array NRF data recorded with the Mesytec DAQ
(MVLC controller + MDPP modules). Inputs can be mvme ROOT trees (`<module>.<filter>` double-array branches),
CALib run files (`*.CALib.tree.root`), or mvme listfiles (`*.mvmelst.zip`), which are converted to CALib run
files before sorting (see [Listfile conversion](#listfile-conversion-calibtreeroot)).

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

Listfile conversion uses the `mesytec-mvlc` library shipped with mvme. It is enabled automatically when
`$(MVLC_DIR)/include/mesytec-mvlc` exists (default `MVLC_DIR = ~/TUNL/Toolkits/mvme-1.17.99.12-Linux-x64`,
override with `make MVLC_DIR=/path/to/mvme`). Without it the library still builds, and passing a listfile is
an error. Only the `mesytec-mvlc/` and `spdlog/` headers of mvme are used, and the system `libstdc++` is put
first in the rpath so mvme's bundled copy is never loaded.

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
| `CAListfileConverter`, `CARawFormat` | Listfile → CALib run file conversion; names and layout of the run-file format |
| `TCAInputLayout` | How each module/filter is read from the input (mvme arrays or CALib sparse hits) |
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

Call `sorter.Configure(args)` to apply the standard command-line options (threads, `-n`, and the conversion
options below) in one go.

### Rules for task functions

* Tasks run concurrently on different threads, each with its own `TCAEvent`. Only modify state through the
  event (hits, variables, histograms); read-only access to the experiment is safe.
* Declare histograms (`TCAHistogramManager::Add`) and variables (`TCASorter::RegisterVariable`) before `Sort()`.
* Resolve names to indices (module IDs, filter indices, handles) outside the event loop.

## Listfile conversion (`*.CALib.tree.root`)

Any input ending in `.zip` is treated as an mvme listfile. `TCASorter::Sort` converts it to
`<tree_dir>/<run>.CALib.tree.root` (e.g. `70Ge_run208.mvmelst.zip` → `70Ge_run208.CALib.tree.root`) and then
sorts the run file. If the run file already exists, is newer than the listfile and has the right format, it is
reused, so later sorts can be given either the listfile or the run file.

```bash
bin/CloverCalSort -c examples/70Ge_clovers.toml -o out.root listfiles/70Ge_run208.mvmelst.zip   # convert + sort
bin/CloverCalSort -c examples/70Ge_clovers.toml -o out.root data/trees/70Ge_run208.CALib.tree.root
bin/CloverCalSort -c examples/70Ge_clovers.toml --convert-only listfiles/*.mvmelst.zip         # no -o needed
```

| Option | Meaning |
|---|---|
| `--tree-dir DIR` | Where run files are written (default `[conversion] tree_dir`; empty = next to the listfile) |
| `--reconvert` | Convert again even if an up-to-date run file exists |
| `--convert-only` | Only convert the listfiles, do not sort |

```toml
[conversion]
tree_dir         = "data/trees"
timestamp_window = 2        # ticks; module sub-events closer than this form one trigger
# keep_empty_events = false # also store triggers in which no module has data
```

**Event building.** The MDPP modules run in multi-event mode, so every readout holds several sub-events per
module. The converter splits each module block into sub-events (header word count) and groups sub-events from
different modules into one trigger by **timestamp**: the earliest pending sub-event defines the trigger time
and every module whose next sub-event is within `timestamp_window` ticks joins it. Only module types listed in
the mvme configuration as `mdpp16_scp` or `mdpp16_qdc` are converted; other modules (e.g. the V830 scaler) are
skipped. The conversion statistics (triggers, empty triggers, triggers with a module absent, malformed blocks,
repeated channels, time reversals) are printed at the end and stored in `meta/stats`.

**Format** (`calib-raw-v1`, see [include/CARawFormat.hpp](include/CARawFormat.hpp)). One entry per trigger in
the `raw` tree, raw integer values only, and only channels that fired are stored (no NaN padding):

| Branch | Type | Content |
|---|---|---|
| `timestamp` | `ULong64_t` | Trigger time (earliest module timestamp, in module clock ticks) |
| `<m>.ts_offset` | `Char_t` | Module timestamp − `timestamp`; `-128` if the module has no sub-event in this trigger |
| `<m>.nhits` | `UShort_t` | Number of channels with data |
| `<m>.channel[nhits]` | `UChar_t` | Channel number |
| `<m>.flags[nhits]` | `UChar_t` | Bit *i*: value *i* present; bit 5: pile-up; bit 6: overflow |
| `<m>.<value>[nhits]` | `UShort_t` | One branch per value, e.g. `amplitude`, `channel_time` (SCP) or `integration_long`, `channel_time`, `integration_short` (QDC) |
| `<m>.ntrig`, `<m>.trigger_channel[ntrig]`, `<m>.trigger_time[ntrig]` | `UShort_t`/`UChar_t`/`UShort_t` | Module trigger-time words |

The `meta/` directory holds the format tag, source listfile, conversion date, the crate and mvme
configurations, the statistics, and `meta/modules/<name>` (module type and value order). The name `raw` leaves
room for a calibrated/corrected tree (`cal`) in the same file later.

**Reading.** `TCAEvent` hides the format: `GetRaw(module, filter, channel)` returns the same quantities as for
mvme trees (`NAN` when absent), so tasks work unchanged. Integer values are dithered with uniform `[0,1)`
noise, as mvme does, but the noise is a hash of (entry, module, filter, channel), so results do not depend on
the thread count and repeated sorts are identical. `pileup`, `overflow` and `module_timestamp` are derived from
the flags and timestamps. `GetArray()` returns `nullptr` for CALib run files.

Run 208 (6.1 GB uncompressed listfile): conversion takes about 2 minutes, the run file is 1.35 GB (mvme tree:
7.8 GB), and `CloverCalSort` runs in 4 s instead of 37 s. Every clover hit matches the mvme tree
event by event.

## Run times

**Run files.** The converter records the run's start, stop and pause times from the listfile system events
(BeginRun, EndRun, Pause/Resume; UnixTimetick as fallback) and stores them in `meta/` as
`TParameter<Long64_t>`: `run_start`, `run_stop` (Unix seconds, UTC), `run_time` (live wall-clock time =
stop − start − paused, s), `run_paused`, `run_pauses`, plus the text objects `run_times` (readable summary) and
`run_time_source`. See [include/CARunInfo.hpp](include/CARunInfo.hpp) (`CARunInfo::ReadRunFile`, `Summary`).

**Backfilling old run files.** `bin/AddRunTimes` adds the times to run files converted before this feature
existed. It only appends the `meta/run_*` keys and does not touch the `raw` tree (the entry count is checked
afterwards). By default it reads the BeginRun from the listfile preamble and the stop and pauses from the
`messages.log` inside the zip (well under a second per run). This was checked against a full scan of the system
events on 14 runs, and the two agreed. `--full-scan` reads the whole listfile instead.

```bash
bin/AddRunTimes -l /mnt/Data_B/70Ge_Kowalewski/listfiles data/trees/*.CALib.tree.root  # -n: dry run, -f: redo
```

**Histogram files.** `TCASorter::Sort` writes a `run_info/` directory into the output file:

| Object | Content |
|---|---|
| `runs` (TTree) | One row per run: `run`, `file`, `start`, `stop`, `run_time`, `paused`, `pauses`, `source` (`-1` = unknown, e.g. mvme trees) |
| `run_start`, `run_stop` | Earliest start, latest stop (only if at least one run has times) |
| `run_time`, `run_paused`, `run_pauses` | Sums over the runs with times |
| `n_runs`, `n_runs_with_times` | Counts |
| `note` | Only for a partial sort (`-n`/entry range); the times are always those of the complete runs |

The TParameters carry hadd merge modes (min for start, max for stop, sum for the others), and hadd appends the rows of `runs`. So
`hadd total.root h*.root` gives the right combined values. There is no text summary, because hadd cannot merge text.

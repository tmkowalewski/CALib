// Standard C++ includes
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <deque>
#include <filesystem>
#include <map>
#include <regex>
#include <sstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

// ROOT includes
#include <TDirectory.h>
#include <TFile.h>
#include <TNamed.h>
#include <TObjString.h>
#include <TParameter.h>
#include <TTree.h>

// mesytec-mvlc includes (only when CALib is built with MVLC support)
#ifdef CALIB_WITH_MVLC
    #include <mesytec-mvlc/mvlc_listfile.h>
    #include <mesytec-mvlc/mvlc_listfile_util.h>
    #include <mesytec-mvlc/mvlc_listfile_zip.h>
    #include <mesytec-mvlc/mvlc_readout_config.h>
    #include <mesytec-mvlc/mvlc_readout_parser.h>
    #include <mesytec-mvlc/util/logging.h>
    #include <nlohmann/json.hpp>
#endif

// Project includes
#include "CAListfileConverter.hpp"
#include "CARawFormat.hpp"
#include "CARunInfo.hpp"

namespace fs = std::filesystem;

namespace
{
bool EndsWith(const std::string& str, const std::string& suffix)
{
    if (str.size() < suffix.size()) return false;
    return std::equal(suffix.rbegin(), suffix.rend(), str.rbegin(),
                      [](char a, char b) { return std::tolower(a) == std::tolower(b); });
}
// Run name of a listfile: file name without ".zip", ".mvlclst" and ".mvmelst"
std::string RunName(const std::string& listfile)
{
    std::string stem = fs::path(listfile).filename().string();
    for (const char* suffix : {".zip", ".mvlclst", ".mvmelst"})
        if (EndsWith(stem, suffix)) stem.erase(stem.size() - std::string(suffix).size());
    return stem;
}
} // namespace

bool CAListfileConverter::IsAvailable()
{
#ifdef CALIB_WITH_MVLC
    return true;
#else
    return false;
#endif
}

bool CAListfileConverter::IsListfile(const std::string& path)
{
    return EndsWith(path, ".zip");
}

std::string CAListfileConverter::GetRunFileName(const std::string& listfile, const std::string& dir)
{
    const fs::path    path(listfile);
    const std::string stem = RunName(listfile);

    const fs::path outDir = dir.empty() ? path.parent_path() : fs::path(dir);
    return (outDir / (stem + CARawFormat::kFileSuffix)).string();
}

void CAListfileConverter::PrintStatistics(const Statistics& stats)
{
    printf("[INFO] Conversion statistics (%.1f s):\n", stats.seconds);
    printf("         readouts %llu, module sub-events %llu, triggers %llu\n", (unsigned long long)stats.readouts,
           (unsigned long long)stats.subEvents, (unsigned long long)stats.triggers);
    printf("         written %llu, skipped empty %llu, with a module absent %llu\n", (unsigned long long)stats.written,
           (unsigned long long)stats.empty, (unsigned long long)stats.incomplete);
    if (stats.badBlocks || stats.duplicateHits || stats.timeReversals || stats.forcedFlushes)
        printf("[WARN]   bad blocks %llu, duplicate hits %llu, timestamp reversals %llu, forced flushes %llu\n",
               (unsigned long long)stats.badBlocks, (unsigned long long)stats.duplicateHits,
               (unsigned long long)stats.timeReversals, (unsigned long long)stats.forcedFlushes);
    if (stats.runTimes.IsValid())
        printf("[INFO]   run %s\n", CARunInfo::Summary(stats.runTimes).c_str());
    else
        printf("[WARN]   no run start/stop time found in the listfile\n");
}

#ifndef CALIB_WITH_MVLC

CAListfileConverter::Statistics CAListfileConverter::Convert(const std::string& listfile, const std::string&,
                                                             const Options&)
{
    throw std::runtime_error("[ERROR] Cannot convert " + listfile +
                             ": CALib was built without mesytec-mvlc support (rebuild with MVLC_DIR set)");
}

CARunInfo::RunTimes CAListfileConverter::ReadRunTimes(const std::string& listfile, bool)
{
    throw std::runtime_error("[ERROR] Cannot read run times from " + listfile +
                             ": CALib was built without mesytec-mvlc support (rebuild with MVLC_DIR set)");
}

#else // CALIB_WITH_MVLC

namespace
{
using mesytec::mvlc::u32;

// MDPP-16 data format (SCP and QDC firmware), see the Mesytec MDPP-16 manuals
constexpr u32 kHeaderMask   = 0xC0000000; // Header: bits 31-30 = 01, bits 9-0 = number of following words (incl. EOE)
constexpr u32 kHeaderFlag   = 0x40000000;
constexpr u32 kTypeMask     = 0xF0000000;
constexpr u32 kDataFlag     = 0x10000000; // Data: bits 21-16 channel/type, 15-0 value, 22 overflow, 23 pile-up
constexpr u32 kExtTsFlag    = 0x20000000; // Extended timestamp: bits 15-0 = timestamp bits 45-30
constexpr u32 kEoeMask      = 0xC0000000; // End of event: bits 31-30 = 11, bits 29-0 = timestamp
constexpr u32 kEoeFlag      = 0xC0000000;
constexpr u32 kWordCountMax = 0x3FF;

constexpr int kChannels = 16;

enum class EFirmware
{
    kSCP, // amplitude (ch 0-15), channel_time (16-31), trigger_time (32-33)
    kQDC  // integration_long (0-15), channel_time (16-31), trigger_time (32-33), integration_short (48-63)
};

struct Hit
{
    std::uint8_t                                     channel = 0;
    std::uint8_t                                     flags   = 0;
    std::array<std::uint16_t, CARawFormat::kMaxValues> value{};
};

struct SubEvent
{
    std::uint64_t                                           timestamp = 0;
    std::uint8_t                                            nHits     = 0;
    std::uint8_t                                            nTrig     = 0;
    std::array<Hit, kChannels>                              hits;
    std::array<std::uint8_t, CARawFormat::kMaxTriggers>     trigChannel{};
    std::array<std::uint16_t, CARawFormat::kMaxTriggers>    trigTime{};
};

// One converted module: decoder settings, queue of decoded sub-events and the tree branch buffers
struct Module
{
    std::string              name;
    std::string              type;   // mvme type, e.g. "mdpp16_scp"
    EFirmware                firmware;
    std::vector<std::string> values; // Stored value names; index = flag bit
    int                      energyIdx = 0, timeIdx = 1, shortIdx = -1;
    std::deque<SubEvent>     queue;
    std::uint64_t            lastTimestamp = 0;

    // Branch buffers
    Char_t   offset = CARawFormat::kAbsent;
    UShort_t nHits  = 0;
    UChar_t  channel[CARawFormat::kMaxHits]{};
    UChar_t  flags[CARawFormat::kMaxHits]{};
    UShort_t value[CARawFormat::kMaxValues][CARawFormat::kMaxHits]{};
    UShort_t nTrig = 0;
    UChar_t  trigChannel[CARawFormat::kMaxTriggers]{};
    UShort_t trigTime[CARawFormat::kMaxTriggers]{};
};

std::unique_ptr<Module> MakeModule(const std::string& name, const std::string& type)
{
    auto module  = std::make_unique<Module>();
    module->name = name;
    module->type = type;
    if (type == "mdpp16_scp")
    {
        module->firmware  = EFirmware::kSCP;
        module->values    = {"amplitude", "channel_time"};
        module->energyIdx = 0;
        module->timeIdx   = 1;
    } else if (type == "mdpp16_qdc")
    {
        module->firmware  = EFirmware::kQDC;
        module->values    = {"integration_long", "integration_short", "channel_time"};
        module->energyIdx = 0;
        module->shortIdx  = 1;
        module->timeIdx   = 2;
    } else
    {
        return nullptr;
    }
    return module;
}

// Stores one value for `channel` in a sub-event (creating the hit if needed). Returns false for a repeated value.
bool SetValue(SubEvent& sub, int channel, int valueIdx, std::uint16_t value, std::uint8_t extraFlags)
{
    Hit* hit = nullptr;
    for (int i = 0; i < sub.nHits; i++)
        if (sub.hits[i].channel == channel) hit = &sub.hits[i];
    if (!hit)
    {
        hit          = &sub.hits[sub.nHits++];
        hit->channel = static_cast<std::uint8_t>(channel);
        hit->flags   = 0;
    }
    const std::uint8_t bit = static_cast<std::uint8_t>(1u << valueIdx);
    if (hit->flags & bit) return false;
    hit->flags |= bit | extraFlags;
    hit->value[valueIdx] = value;
    return true;
}

// Unix time (s) stored in a BeginRun / EndRun / Pause / Resume / UnixTimetick system event (64 bit, little endian).
// Returns -1 if the payload does not hold a plausible time.
Long64_t SystemEventTime(const u32* payload, size_t nWords)
{
    if (nWords < 2) return -1;
    const std::uint64_t t = static_cast<std::uint64_t>(payload[0]) | (static_cast<std::uint64_t>(payload[1]) << 32);
    return (t > 1000000000ull && t < 10000000000ull) ? static_cast<Long64_t>(t) : -1; // 2001 .. 2286
}

// Collects the run start, stop and pauses from the system events of a listfile
class RunTimeCollector
{
  public:
    void Add(std::uint8_t subtype, const u32* payload, size_t nWords)
    {
        namespace se     = mesytec::mvlc::system_event::subtype;
        const Long64_t t = SystemEventTime(payload, nWords);
        if (t < 0) return;
        if (subtype == se::BeginRun && fBegin < 0) fBegin = t;
        if (subtype == se::EndRun) fEnd = t;
        if (subtype == se::UnixTimetick)
        {
            if (fFirstTick < 0) fFirstTick = t;
            fLastTick = t;
        }
        if (subtype == se::Pause && fPauseStart < 0)
        {
            fPauseStart = t;
            fNPauses++;
        }
        if (subtype == se::Resume && fPauseStart >= 0)
        {
            fPaused += t - fPauseStart;
            fPauseStart = -1;
        }
    }

    CARunInfo::RunTimes Finish(const std::string& run) const
    {
        CARunInfo::RunTimes times;
        times.run     = run;
        times.start   = fBegin > 0 ? fBegin : fFirstTick;
        times.stop    = fEnd > 0 ? fEnd : fLastTick;
        times.paused  = fPaused;
        times.nPauses = fNPauses;
        if (fPauseStart >= 0 && times.stop >= fPauseStart) times.paused += times.stop - fPauseStart; // never resumed
        times.source = "listfile system events";
        if (fBegin <= 0) times.source += " (no BeginRun: start = first UnixTimetick)";
        if (fEnd <= 0) times.source += " (no EndRun: stop = last UnixTimetick)";
        return times;
    }

  private:
    Long64_t fBegin = -1, fEnd = -1, fFirstTick = -1, fLastTick = -1, fPauseStart = -1, fPaused = 0, fNPauses = 0;
};

class Converter
{
  public:
    Converter(const CAListfileConverter::Options& options, CAListfileConverter::Statistics& stats)
        : fOptions(options), fStats(stats)
    {
    }

    void Run(const std::string& listfile, const std::string& partFile);

  private:
    void DecodeBlock(Module& module, const u32* words, u32 nWords);
    void BuildTriggers(bool flush);
    void SetupModules(const mesytec::mvlc::readout_parser::ReadoutParserState& parser,
                      const mesytec::mvlc::listfile::Preamble&                 preamble);
    void SetupTree(TFile* file);
    void WriteMetadata(TFile* file, const std::string& listfile, const std::string& crateConfig,
                       const std::string& mvmeConfig);

    RunTimeCollector                          fRunTimes;
    const CAListfileConverter::Options&       fOptions;
    CAListfileConverter::Statistics&          fStats;
    std::vector<std::unique_ptr<Module>>      fModules;   // Converted modules
    std::vector<std::vector<Module*>>         fReadoutMap; // [event index][module index] -> module (or nullptr)
    TTree*                                    fTree      = nullptr;
    ULong64_t                                 fTimestamp = 0;
};

void Converter::DecodeBlock(Module& module, const u32* words, u32 nWords)
{
    u32 i = 0;
    while (i < nWords)
    {
        const u32 word = words[i];
        if ((word & kHeaderMask) != kHeaderFlag)
        {
            i++; // Fill words between sub-events
            continue;
        }

        const u32 length = word & kWordCountMax; // Words following the header, including the end-of-event word
        if (i + length >= nWords)
        {
            fStats.badBlocks++;
            return;
        }

        SubEvent sub;
        u32      extended = 0, timestamp = 0;
        for (u32 k = 1; k <= length; k++)
        {
            const u32 w = words[i + k];
            if ((w & kTypeMask) == kDataFlag)
            {
                const int           ch    = static_cast<int>((w >> 16) & 0x3F);
                const std::uint16_t value = static_cast<std::uint16_t>(w & 0xFFFF);
                bool                ok    = true;
                if (ch < kChannels)
                {
                    std::uint8_t extra = 0;
                    if ((w >> 22) & 1) extra |= CARawFormat::kOverflow;
                    if ((w >> 23) & 1) extra |= CARawFormat::kPileup;
                    ok = SetValue(sub, ch, module.energyIdx, value, extra);
                } else if (ch < 2 * kChannels)
                {
                    ok = SetValue(sub, ch - kChannels, module.timeIdx, value, 0);
                } else if (ch < 2 * kChannels + CARawFormat::kMaxTriggers)
                {
                    if (sub.nTrig < CARawFormat::kMaxTriggers)
                    {
                        sub.trigChannel[sub.nTrig] = static_cast<std::uint8_t>(ch - 2 * kChannels);
                        sub.trigTime[sub.nTrig]    = value;
                        sub.nTrig++;
                    } else
                    {
                        ok = false;
                    }
                } else if (module.shortIdx >= 0 && ch >= 3 * kChannels)
                {
                    ok = SetValue(sub, ch - 3 * kChannels, module.shortIdx, value, 0);
                }
                if (!ok) fStats.duplicateHits++;
            } else if ((w & kTypeMask) == kExtTsFlag)
            {
                extended = w & 0xFFFF;
            } else if ((w & kEoeMask) == kEoeFlag)
            {
                timestamp = w & 0x3FFFFFFF;
            }
        }

        sub.timestamp = (static_cast<std::uint64_t>(extended) << 30) | timestamp;
        if (sub.timestamp < module.lastTimestamp) fStats.timeReversals++;
        module.lastTimestamp = sub.timestamp;
        module.queue.push_back(sub);
        fStats.subEvents++;

        i += length + 1;
    }
}

void Converter::BuildTriggers(bool flush)
{
    while (true)
    {
        bool   anyEmpty = false, anyQueued = false;
        size_t longest  = 0;
        for (const auto& module : fModules)
        {
            if (module->queue.empty())
                anyEmpty = true;
            else
            {
                anyQueued = true;
                longest   = std::max(longest, module->queue.size());
            }
        }
        if (!anyQueued) return;

        // A module whose queue is empty may still deliver an earlier sub-event in the next readout: wait for it,
        // unless the run is over or the other modules have built up a large backlog (module stopped sending).
        if (anyEmpty && !flush)
        {
            if (longest < fOptions.maxQueuedEvents) return;
            fStats.forcedFlushes++;
        }

        std::uint64_t t0 = UINT64_MAX;
        for (const auto& module : fModules)
            if (!module->queue.empty()) t0 = std::min(t0, module->queue.front().timestamp);

        bool hasData = false, absent = false;
        for (auto& module : fModules)
        {
            module->nHits = 0;
            module->nTrig = 0;
            if (module->queue.empty() || module->queue.front().timestamp - t0 > fOptions.timestampWindow)
            {
                module->offset = CARawFormat::kAbsent;
                absent         = true;
                continue;
            }

            const SubEvent& sub = module->queue.front();
            module->offset      = static_cast<Char_t>(sub.timestamp - t0);
            module->nHits       = sub.nHits;
            for (int h = 0; h < sub.nHits; h++)
            {
                module->channel[h] = sub.hits[h].channel;
                module->flags[h]   = sub.hits[h].flags;
                for (size_t v = 0; v < module->values.size(); v++) module->value[v][h] = sub.hits[h].value[v];
            }
            module->nTrig = sub.nTrig;
            for (int t = 0; t < sub.nTrig; t++)
            {
                module->trigChannel[t] = sub.trigChannel[t];
                module->trigTime[t]    = sub.trigTime[t];
            }
            hasData = hasData || sub.nHits > 0 || sub.nTrig > 0;
            module->queue.pop_front();
        }

        fStats.triggers++;
        if (absent) fStats.incomplete++;
        if (!hasData && !fOptions.keepEmptyEvents)
        {
            fStats.empty++;
            continue;
        }
        fTimestamp = t0;
        fTree->Fill();
        fStats.written++;
    }
}

void Converter::SetupModules(const mesytec::mvlc::readout_parser::ReadoutParserState& parser,
                             const mesytec::mvlc::listfile::Preamble&                 preamble)
{
    // mvme stores its VME configuration (JSON) in the preamble; it has the hardware type of every module.
    std::vector<std::map<std::string, std::string>> types;
    if (auto section = preamble.findSystemEvent(mesytec::mvlc::system_event::subtype::MVMEConfig))
    {
        try
        {
            auto json = nlohmann::json::parse(section->contentsToString());
            for (const auto& event : json.at("VMEConfig").at("events"))
            {
                auto& eventTypes = types.emplace_back();
                for (const auto& module : event.value("modules", nlohmann::json::array()))
                    eventTypes[module.value("name", "")] = module.value("type", "");
            }
        } catch (const std::exception& e)
        {
            printf("[WARN] Could not read module types from the mvme configuration: %s\n", e.what());
            types.clear();
        }
    }

    fReadoutMap.resize(parser.readoutStructure.size());
    for (size_t ev = 0; ev < parser.readoutStructure.size(); ev++)
    {
        const auto& structure = parser.readoutStructure[ev];
        fReadoutMap[ev].assign(structure.size(), nullptr);
        for (size_t m = 0; m < structure.size(); m++)
        {
            const std::string& name = structure[m].name;
            if (name == "readout_end") continue; // mvme marker, carries no data

            std::string type;
            if (ev < types.size() && types[ev].count(name)) type = types[ev].at(name);
            if (type.empty()) // Old listfile without mvme configuration: guess from the name
                type = name.find("qdc") != std::string::npos   ? "mdpp16_qdc"
                       : name.find("scp") != std::string::npos ? "mdpp16_scp"
                                                               : "";

            auto module = MakeModule(name, type);
            if (!module)
            {
                printf("[INFO] Skipping module \"%s\" (type \"%s\"): not supported by the converter\n", name.c_str(),
                       type.c_str());
                continue;
            }
            for (const auto& other : fModules)
                if (other->name == name)
                    throw std::runtime_error("[ERROR] Module name \"" + name + "\" appears twice in the listfile");

            printf("[INFO] Converting module \"%s\" (%s, readout event %zu)\n", name.c_str(), type.c_str(), ev);
            fReadoutMap[ev][m] = module.get();
            fModules.push_back(std::move(module));
        }
    }
    if (fModules.empty()) throw std::runtime_error("[ERROR] The listfile contains no module the converter supports");
}

void Converter::SetupTree(TFile* file)
{
    using CARawFormat::BranchName;
    file->cd();
    fTree = new TTree(CARawFormat::kRawTreeName, "CALib raw events (one entry per trigger)");

    // NOTE: do not enable ROOT::Experimental::EIOFeatures::kGenerateOffsetMap here. It saves the per-entry offsets
    // of the variable-length arrays, but with leaf-list arrays whose count is in another branch it returned
    // inconsistent (misaligned) values on read-back (run 208).
    fTree->Branch(CARawFormat::kTimestampBranch, &fTimestamp, (std::string(CARawFormat::kTimestampBranch) + "/l").c_str());

    for (auto& module : fModules)
    {
        auto branch = [&](const std::string& suffix, void* address, const std::string& leaf) {
            const std::string name = BranchName(module->name, suffix);
            fTree->Branch(name.c_str(), address, (name + leaf).c_str());
        };
        const std::string nHits = "[" + BranchName(module->name, CARawFormat::kNHitsSuffix) + "]";
        const std::string nTrig = "[" + BranchName(module->name, CARawFormat::kNTrigSuffix) + "]";

        branch(CARawFormat::kOffsetSuffix, &module->offset, "/B");
        branch(CARawFormat::kNHitsSuffix, &module->nHits, "/s");
        branch(CARawFormat::kChannelSuffix, module->channel, nHits + "/b");
        branch(CARawFormat::kFlagsSuffix, module->flags, nHits + "/b");
        for (size_t v = 0; v < module->values.size(); v++) branch(module->values[v], module->value[v], nHits + "/s");
        branch(CARawFormat::kNTrigSuffix, &module->nTrig, "/s");
        branch(CARawFormat::kTrigChanSuffix, module->trigChannel, nTrig + "/b");
        branch(CARawFormat::kTrigTimeSuffix, module->trigTime, nTrig + "/s");
    }
}

void Converter::WriteMetadata(TFile* file, const std::string& listfile, const std::string& crateConfig,
                              const std::string& mvmeConfig)
{
    TDirectory* meta = file->mkdir(CARawFormat::kMetaDirectory);
    meta->cd();

    char        date[64];
    std::time_t now = std::time(nullptr);
    std::strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", std::localtime(&now));

    TNamed(CARawFormat::kFormatKey, CARawFormat::kFormatVersion).Write();
    TNamed("source", fs::absolute(listfile).string().c_str()).Write();
    TNamed("converted", date).Write();
    TObjString(crateConfig.c_str()).Write("crate_config");
    if (!mvmeConfig.empty()) TObjString(mvmeConfig.c_str()).Write("mvme_config");

    auto write = [](const char* name, std::uint64_t value) { TParameter<Long64_t>(name, value).Write(); };
    write("timestamp_window", fOptions.timestampWindow);
    write("keep_empty_events", fOptions.keepEmptyEvents);
    write("readouts", fStats.readouts);
    write("sub_events", fStats.subEvents);
    write("triggers", fStats.triggers);
    write("written", fStats.written);
    write("empty", fStats.empty);
    write("incomplete", fStats.incomplete);
    write("bad_blocks", fStats.badBlocks);
    write("duplicate_hits", fStats.duplicateHits);
    write("time_reversals", fStats.timeReversals);
    write("forced_flushes", fStats.forcedFlushes);
    if (fStats.runTimes.IsValid()) CARunInfo::Write(meta, fStats.runTimes);

    TDirectory* modules = meta->mkdir(CARawFormat::kModulesDirectory);
    modules->cd();
    for (const auto& module : fModules)
    {
        std::string values;
        for (const auto& v : module->values) values += (values.empty() ? "" : ",") + v;
        TNamed(module->name.c_str(), ("type=" + module->type + ";values=" + values).c_str()).Write();
    }
    file->cd();
}

void Converter::Run(const std::string& listfile, const std::string& partFile)
{
    namespace mvlc = mesytec::mvlc;
    mvlc::set_global_log_level(spdlog::level::err); // The parser warns about every empty scaler frame

    // --- Open the listfile inside the zip archive ---
    mvlc::listfile::ZipReader zip;
    zip.openArchive(listfile);
    const std::string entry = zip.firstListfileEntryName();
    if (entry.empty()) throw std::runtime_error("[ERROR] No listfile entry found in " + listfile);
    auto* handle = zip.openEntry(entry);
    if (!handle) throw std::runtime_error("[ERROR] Cannot open listfile entry " + entry + " in " + listfile);
    const double totalBytes = static_cast<double>(zip.entryInfo().uncompressedSize);

    auto reader = mvlc::listfile::make_listfile_reader_helper(handle);
    if (reader.preamble.magic != mvlc::listfile::get_filemagic_eth() &&
        reader.preamble.magic != mvlc::listfile::get_filemagic_usb())
        throw std::runtime_error("[ERROR] " + listfile + " is not an MVLC listfile");

    auto configSection = reader.preamble.findCrateConfig();
    if (!configSection) throw std::runtime_error("[ERROR] No MVLC crate configuration in " + listfile);
    const std::string crateConfigYaml = configSection->contentsToString();
    const auto        crateConfig     = mvlc::crate_config_from_yaml(crateConfigYaml);
    std::string       mvmeConfig;
    if (auto section = reader.preamble.findSystemEvent(mvlc::system_event::subtype::MVMEConfig))
        mvmeConfig = section->contentsToString();

    auto parser = mvlc::readout_parser::make_readout_parser(crateConfig.stacks);
    SetupModules(parser, reader.preamble);

    // --- Output ---
    std::unique_ptr<TFile> file(TFile::Open(partFile.c_str(), "RECREATE", "", fOptions.compression));
    if (!file || file->IsZombie()) throw std::runtime_error("[ERROR] Cannot create " + partFile);
    SetupTree(file.get());

    // --- Parse ---
    mvlc::readout_parser::ReadoutParserCounters  counters;
    mvlc::readout_parser::ReadoutParserCallbacks callbacks;
    callbacks.eventData = [this](void*, int, int eventIndex, const mvlc::readout_parser::ModuleData* data,
                                 unsigned nModules) {
        if (eventIndex < 0 || static_cast<size_t>(eventIndex) >= fReadoutMap.size()) return;
        const auto& map     = fReadoutMap[eventIndex];
        bool        counted = false;
        for (unsigned m = 0; m < nModules && m < map.size(); m++)
        {
            if (!map[m] || data[m].data.size == 0) continue;
            DecodeBlock(*map[m], data[m].data.data, data[m].data.size);
            if (!counted) fStats.readouts++;
            counted = true;
        }
    };
    callbacks.systemEvent = [this](void*, int, const u32* header, u32 size) {
        if (size >= 1) fRunTimes.Add(mvlc::system_event::extract_subtype(header[0]), header + 1, size - 1);
    };
    if (auto begin = reader.preamble.findSystemEvent(mvlc::system_event::subtype::BeginRun))
        fRunTimes.Add(begin->type, reinterpret_cast<const u32*>(begin->contents.data()), begin->contents.size() / 4);

    auto   lastPrint = std::chrono::steady_clock::now();
    size_t lastRead  = 0;
    while (true)
    {
        auto buffer = mvlc::listfile::read_next_buffer(reader);
        if (reader.totalBytesRead == lastRead) break; // Nothing new read: end of the listfile
        lastRead = reader.totalBytesRead;

        mvlc::readout_parser::parse_readout_buffer(*buffer, parser, callbacks, counters);
        reader.destBuf().clear();
        BuildTriggers(false);

        const auto now = std::chrono::steady_clock::now();
        if (fOptions.showProgress && now - lastPrint > std::chrono::seconds(1))
        {
            printf("\r[INFO] Converting: %5.1f%% of %.0f MB, %llu triggers written   ",
                   100.0 * counters.bytesProcessed / totalBytes, totalBytes / 1048576.0,
                   (unsigned long long)fStats.written);
            fflush(stdout);
            lastPrint = now;
        }
    }
    BuildTriggers(true);
    if (fOptions.showProgress) printf("\r[INFO] Converting: 100.0%% of %.0f MB, %llu triggers written   \n",
                                      totalBytes / 1048576.0, (unsigned long long)fStats.written);
    zip.closeArchive();

    // --- Write ---
    fStats.runTimes = fRunTimes.Finish(RunName(listfile));
    file->cd();
    fTree->Write();
    WriteMetadata(file.get(), listfile, crateConfigYaml, mvmeConfig);
    file->Close();
}
} // namespace

namespace
{
// Reads the run times from the system events of the whole data stream (module data is not decoded).
CARunInfo::RunTimes ScanRunTimes(const std::string& listfile)
{
    namespace mvlc = mesytec::mvlc;
    mvlc::set_global_log_level(spdlog::level::err);
    mvlc::listfile::ZipReader zip;
    zip.openArchive(listfile);
    auto* handle = zip.openEntry(zip.firstListfileEntryName());
    if (!handle) throw std::runtime_error("[ERROR] Cannot open the listfile entry in " + listfile);
    auto reader        = mvlc::listfile::make_listfile_reader_helper(handle);
    auto configSection = reader.preamble.findCrateConfig();
    if (!configSection) throw std::runtime_error("[ERROR] No MVLC crate configuration in " + listfile);
    auto parser = mvlc::readout_parser::make_readout_parser(
        mvlc::crate_config_from_yaml(configSection->contentsToString()).stacks);

    RunTimeCollector collector;
    if (auto begin = reader.preamble.findSystemEvent(mvlc::system_event::subtype::BeginRun))
        collector.Add(begin->type, reinterpret_cast<const u32*>(begin->contents.data()), begin->contents.size() / 4);

    mvlc::readout_parser::ReadoutParserCounters  counters;
    mvlc::readout_parser::ReadoutParserCallbacks callbacks;
    callbacks.eventData   = [](void*, int, int, const mvlc::readout_parser::ModuleData*, unsigned) {};
    callbacks.systemEvent = [&](void*, int, const u32* header, u32 size) {
        if (size >= 1) collector.Add(mvlc::system_event::extract_subtype(header[0]), header + 1, size - 1);
    };
    size_t lastRead = 0;
    while (true)
    {
        auto buffer = mvlc::listfile::read_next_buffer(reader);
        if (reader.totalBytesRead == lastRead) break;
        lastRead = reader.totalBytesRead;
        mvlc::readout_parser::parse_readout_buffer(*buffer, parser, callbacks, counters);
        reader.destBuf().clear();
    }
    zip.closeArchive();
    return collector.Finish(RunName(listfile));
}

// "YYYY-MM-DD" + "HH:MM:SS" read as if it were UTC (the caller adds the DAQ computer's UTC offset)
Long64_t AsUTC(const std::string& date, const std::string& time)
{
    std::tm tm{};
    if (sscanf(date.c_str(), "%d-%d-%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday) != 3) return -1;
    if (sscanf(time.c_str(), "%d:%d:%d", &tm.tm_hour, &tm.tm_min, &tm.tm_sec) != 3) return -1;
    tm.tm_year -= 1900;
    tm.tm_mon -= 1;
    return static_cast<Long64_t>(timegm(&tm));
}

// Run times from the preamble BeginRun and mvme's messages.log. Returns an invalid RunTimes (and says why in
// `reason`) if the archive does not have what is needed.
CARunInfo::RunTimes QuickRunTimes(const std::string& listfile, std::string& reason)
{
    namespace mvlc = mesytec::mvlc;
    mvlc::set_global_log_level(spdlog::level::err);
    CARunInfo::RunTimes times;
    times.run = RunName(listfile);

    mvlc::listfile::ZipReader zip;
    zip.openArchive(listfile);

    // BeginRun is the last section of the preamble, so only the first few hundred kB are read
    Long64_t begin = -1;
    {
        auto* handle = zip.openEntry(zip.firstListfileEntryName());
        if (!handle) throw std::runtime_error("[ERROR] Cannot open the listfile entry in " + listfile);
        auto reader = mvlc::listfile::make_listfile_reader_helper(handle);
        if (auto section = reader.preamble.findSystemEvent(mvlc::system_event::subtype::BeginRun))
            begin = SystemEventTime(reinterpret_cast<const u32*>(section->contents.data()), section->contents.size() / 4);
        zip.closeCurrentEntry();
    }
    if (begin < 0)
    {
        reason = "no BeginRun in the listfile preamble";
        return times;
    }

    const auto names = zip.entryNameList();
    if (std::find(names.begin(), names.end(), "messages.log") == names.end())
    {
        reason = "no messages.log in the archive";
        return times;
    }
    std::string log;
    {
        auto* handle = zip.openEntry("messages.log");
        std::vector<mvlc::u8> buffer(1 << 16);
        while (size_t n = handle->read(buffer.data(), buffer.size())) log.append(reinterpret_cast<char*>(buffer.data()), n);
        zip.closeCurrentEntry();
    }
    zip.closeArchive();

    // mvme writes "HH:MM:SS: DAQ starting on YYYY-MM-DDTHH:MM:SS", "HH:MM:SS: MVLC readout paused" / "resumed",
    // "HH:MM:SS: DAQ stopped on YYYY-MM-DDTHH:MM:SS" and dated "[YYYY-MM-DD HH:MM:SS.mmm]" readout messages.
    static const std::regex kStart(R"(DAQ starting on (\d{4}-\d\d-\d\d)T(\d\d:\d\d:\d\d))");
    static const std::regex kStop(R"(DAQ stopped on (\d{4}-\d\d-\d\d)T(\d\d:\d\d:\d\d))");
    static const std::regex kDated(R"(^\[(\d{4}-\d\d-\d\d) (\d\d:\d\d:\d\d))");
    static const std::regex kPause(R"(^(\d\d:\d\d:\d\d): .*readout (paused|resumed)\s*$)");

    Long64_t    start = -1, stop = -1, last = -1, pauseStart = -1;
    std::string date;
    std::vector<std::pair<Long64_t, bool>> pauses; // (local time as UTC, true = pause)
    std::istringstream stream(log);
    std::string        line;
    std::smatch        m;
    while (std::getline(stream, line))
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (std::regex_search(line, m, kStart) && start < 0)
        {
            date  = m[1];
            start = last = AsUTC(m[1], m[2]);
        } else if (std::regex_search(line, m, kStop))
        {
            date = m[1];
            stop = last = AsUTC(m[1], m[2]);
        } else if (std::regex_search(line, m, kDated))
        {
            date = m[1];
            last = AsUTC(m[1], m[2]);
        } else if (std::regex_search(line, m, kPause) && !date.empty())
        {
            Long64_t t = AsUTC(date, m[1]);
            if (last > 0 && t < last - 43200) t += 86400; // Past midnight since the last dated line
            last = t;
            pauses.emplace_back(t, m[2] == "paused");
        }
    }
    if (start < 0 || stop < 0)
    {
        reason = "messages.log has no \"DAQ starting on\" / \"DAQ stopped on\" line";
        return times;
    }

    // UTC offset of the DAQ computer: BeginRun is written a few seconds after "DAQ starting on"
    const Long64_t offset = 900 * std::llround((begin - start) / 900.0); // Offsets are multiples of 15 min
    if (std::llabs(begin - (start + offset)) > 300)
    {
        reason = "messages.log start time does not match BeginRun";
        return times;
    }

    times.start = begin;
    times.stop  = stop + offset;
    for (const auto& [t, isPause] : pauses)
    {
        if (isPause && pauseStart < 0)
        {
            pauseStart = t + offset;
            times.nPauses++;
        } else if (!isPause && pauseStart >= 0)
        {
            times.paused += t + offset - pauseStart;
            pauseStart = -1;
        }
    }
    if (pauseStart >= 0) times.paused += times.stop - pauseStart;

    char tz[32];
    snprintf(tz, sizeof(tz), "%+03lld:%02lld", (long long)(-offset / 3600), (long long)(std::llabs(offset) % 3600 / 60));
    times.source = std::string("listfile BeginRun + messages.log (stop, pauses; DAQ clock UTC") + tz + ")";
    if (!times.IsValid()) reason = "inconsistent times in messages.log";
    return times;
}
} // namespace

CARunInfo::RunTimes CAListfileConverter::ReadRunTimes(const std::string& listfile, bool fullScan)
{
    if (!fs::exists(listfile)) throw std::runtime_error("[ERROR] Listfile not found: " + listfile);
    if (!fullScan)
    {
        std::string reason;
        auto        times = QuickRunTimes(listfile, reason);
        if (times.IsValid()) return times;
        printf("[WARN] %s: %s; reading the whole listfile instead\n", listfile.c_str(), reason.c_str());
    }
    return ScanRunTimes(listfile);
}

CAListfileConverter::Statistics CAListfileConverter::Convert(const std::string& listfile,
                                                             const std::string& outputFile, const Options& options)
{
    if (!fs::exists(listfile)) throw std::runtime_error("[ERROR] Listfile not found: " + listfile);
    if (options.timestampWindow > 100)
        throw std::runtime_error("[ERROR] Timestamp window must be <= 100 ticks (stored as an 8-bit offset)");

    const fs::path out(outputFile);
    if (out.has_parent_path()) fs::create_directories(out.parent_path());
    const std::string partFile = outputFile + ".part";

    printf("[INFO] Converting %s -> %s\n", listfile.c_str(), outputFile.c_str());
    Statistics stats;
    const auto start = std::chrono::steady_clock::now();
    try
    {
        Converter converter(options, stats);
        converter.Run(listfile, partFile);
    } catch (...)
    {
        std::error_code ec;
        fs::remove(partFile, ec);
        throw;
    }
    fs::rename(partFile, outputFile);
    stats.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    PrintStatistics(stats);
    return stats;
}

#endif // CALIB_WITH_MVLC

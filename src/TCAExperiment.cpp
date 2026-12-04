// Standard C++ includes
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <stdexcept>

// toml++ includes (header only, kept out of the public headers)
#include <toml++/toml.hpp>

// ROOT includes

// Project includes
#include "CACalibration.hpp"
#include "CACrosstalkCorrection.hpp"
#include "TCAExperiment.hpp"

namespace
{
// Default energy calibration file name pattern (matches C1E1.cal_params.txt, B2E4.cal_params.txt, ...)
const std::string kDefaultEnergyPattern = "{detector}E{segment}.cal_params.txt";

void ReplaceAll(std::string& str, const std::string& from, const std::string& to)
{
    for (size_t pos = str.find(from); pos != std::string::npos; pos = str.find(from, pos + to.size()))
        str.replace(pos, from.size(), to);
}

// Returns the array of tables stored under the first existing key (lets old CASort key names still work).
const toml::array* GetTableArray(const toml::table& config, std::initializer_list<const char*> keys)
{
    for (const char* key : keys)
        if (auto arr = config[key].as_array()) return arr;
    return nullptr;
}

std::string RequireString(const toml::table& table, const char* key, const std::string& context)
{
    auto value = table[key].value<std::string>();
    if (!value) throw std::runtime_error("[ERROR] " + context + ": missing required string \"" + key + "\"");
    return *value;
}
} // namespace

TCAExperiment::TCAExperiment() : TNamed("experiment", "CALib experiment")
{
}

TCAExperiment::TCAExperiment(const std::string& configFileName) : TCAExperiment()
{
    LoadConfiguration(configFileName);
}

TCAExperiment::~TCAExperiment()
{
}

TCADAQModule* TCAExperiment::GetDAQModule(const std::string& name) const
{
    for (const auto& module : fDAQModules)
        if (name == module->GetName()) return module.get();
    return nullptr;
}

TCADetector* TCAExperiment::GetDetector(const std::string& name) const
{
    for (const auto& detector : fDetectors)
        if (name == detector->GetName()) return detector.get();
    return nullptr;
}

std::vector<TCADetector*> TCAExperiment::GetDetectorsOfType(const std::string& type) const
{
    std::vector<TCADetector*> result;
    for (const auto& detector : fDetectors)
        if (detector->IsType(type)) result.push_back(detector.get());
    return result;
}

TCADAQModule* TCAExperiment::AddDAQModule(std::unique_ptr<TCADAQModule> module)
{
    if (GetDAQModule(module->GetName()))
        throw std::runtime_error("[ERROR] Duplicate DAQ module name \"" + std::string(module->GetName()) + "\"");
    module->SetModuleID(fDAQModules.size());
    fDAQModules.push_back(std::move(module));
    RebuildChannelList();
    return fDAQModules.back().get();
}

TCADetector* TCAExperiment::AddDetector(std::unique_ptr<TCADetector> detector)
{
    if (GetDetector(detector->GetName()))
        throw std::runtime_error("[ERROR] Duplicate detector name \"" + std::string(detector->GetName()) + "\"");
    detector->SetDetectorID(fDetectors.size());
    fDetectors.push_back(std::move(detector));
    return fDetectors.back().get();
}

void TCAExperiment::ConnectChannel(TCADetector* detector, const std::string& moduleName, size_t channelIdx)
{
    auto module = GetDAQModule(moduleName);
    if (!module)
        throw std::runtime_error("[ERROR] Detector \"" + std::string(detector->GetName()) +
                                 "\" refers to unknown module \"" + moduleName + "\"");
    if (channelIdx >= module->GetNChannels())
        throw std::runtime_error("[ERROR] Detector \"" + std::string(detector->GetName()) + "\": channel " +
                                 std::to_string(channelIdx) + " does not exist on module \"" + moduleName + "\"");
    detector->AddChannel(module->GetChannel(channelIdx));
}

void TCAExperiment::RebuildChannelList()
{
    fChannels.clear();
    for (const auto& module : fDAQModules)
        for (const auto& channel : module->GetChannels())
        {
            channel->SetChannelID(fChannels.size());
            fChannels.push_back(channel.get());
        }
}

void TCAExperiment::LoadConfiguration(const std::string& configFileName)
{
    toml::table config;
    try
    {
        config = toml::parse_file(configFileName);
    } catch (const toml::parse_error& err)
    {
        throw std::runtime_error("[ERROR] Failed to parse configuration file \"" + configFileName +
                                 "\": " + std::string(err.description()));
    }
    fConfigFileName = configFileName;

    // --- [experiment] ---
    if (auto experiment = config["experiment"].as_table())
    {
        SetName((*experiment)["name"].value_or(std::string(GetName())).c_str());
        fTarget   = (*experiment)["target"].value_or(std::string());
        fTreeName = (*experiment)["tree_name"].value_or(std::string());
    }

    // --- [calibration] ---
    if (auto calibration = config["calibration"].as_table())
    {
        fGainMatchFile    = (*calibration)["gain_match_file"].value_or(std::string());
        fEnergyCalDir     = (*calibration)["energy_dir"].value_or(std::string());
        fEnergyCalPattern = (*calibration)["energy_pattern"].value_or(kDefaultEnergyPattern);
        fCrosstalkFile    = (*calibration)["crosstalk_file"].value_or(std::string());
    }

    // --- [conversion] (listfile -> CALib run file) ---
    if (auto conversion = config["conversion"].as_table())
    {
        fConversionDir   = (*conversion)["tree_dir"].value_or(std::string());
        fTimestampWindow = static_cast<unsigned int>((*conversion)["timestamp_window"].value_or(int64_t(2)));
        fKeepEmptyEvents = (*conversion)["keep_empty_events"].value_or(false);
    }

    // --- [[module]] ---
    const toml::array* modules = GetTableArray(config, {"module", "daq_module", "daq_modules"});
    if (!modules || modules->empty())
        throw std::runtime_error("[ERROR] Configuration file \"" + configFileName + "\" defines no [[module]] tables");

    for (const auto& node : *modules)
    {
        const auto* table = node.as_table();
        if (!table) throw std::runtime_error("[ERROR] Every [[module]] entry must be a table");

        const std::string name     = RequireString(*table, "name", "[[module]]");
        const std::string typeName = RequireString(*table, "type", "module \"" + name + "\"");

        // Start from the registered type (if any) and apply any overrides from the file.
        CAModuleTypes::ModuleType type;
        if (CAModuleTypes::HasModuleType(typeName))
            type = CAModuleTypes::GetModuleType(typeName);
        else if (!(*table)["filters"].as_array())
            CAModuleTypes::GetModuleType(typeName); // throws a helpful "unknown type" error
        type.name = typeName;

        if (auto n = (*table)["channels"].value<int64_t>()) type.nChannels = static_cast<size_t>(*n);
        if (auto filters = (*table)["filters"].as_array())
        {
            type.filters.clear();
            for (const auto& f : *filters) type.filters.push_back(f.value_or(std::string()));
        }
        type.energyFilter = (*table)["energy_filter"].value_or(type.energyFilter);
        type.timeFilter   = (*table)["time_filter"].value_or(type.timeFilter);
        type.nsPerTimeBin = (*table)["ns_per_time_bin"].value_or(type.nsPerTimeBin);

        AddDAQModule(std::make_unique<TCADAQModule>(name.c_str(), type));
    }

    // --- [[detector]] ---
    const toml::array* detectors = GetTableArray(config, {"detector", "detectors"});
    if (detectors)
    {
        for (const auto& node : *detectors)
        {
            const auto* table = node.as_table();
            if (!table) throw std::runtime_error("[ERROR] Every [[detector]] entry must be a table");

            const std::string name     = RequireString(*table, "name", "[[detector]]");
            const std::string context  = "detector \"" + name + "\"";
            const std::string type     = (*table)["type"].value_or(std::string("generic"));
            auto              detector = AddDetector(std::make_unique<TCADetector>(name.c_str(), type.c_str()));

            // Channels: either integers on `module`, or "module:channel" strings (detectors spanning modules)
            const std::string defaultModule = (*table)["module"].value_or(std::string());
            const auto*       channels      = (*table)["channels"].as_array();
            if (!channels || channels->empty()) throw std::runtime_error("[ERROR] " + context + " has no channels");
            for (const auto& ch : *channels)
            {
                if (auto idx = ch.value<int64_t>())
                {
                    if (defaultModule.empty())
                        throw std::runtime_error("[ERROR] " + context + ": integer channels require \"module\"");
                    ConnectChannel(detector, defaultModule, static_cast<size_t>(*idx));
                } else if (auto spec = ch.value<std::string>())
                {
                    const auto colon = spec->rfind(':');
                    if (colon == std::string::npos)
                        throw std::runtime_error("[ERROR] " + context + ": channel \"" + *spec +
                                                 "\" must have the form \"module:channel\"");
                    ConnectChannel(detector, spec->substr(0, colon), std::stoul(spec->substr(colon + 1)));
                } else
                {
                    throw std::runtime_error("[ERROR] " + context + ": invalid channel entry");
                }
            }

            if (auto position = (*table)["position"].as_array())
            {
                if (position->size() != 2)
                    throw std::runtime_error("[ERROR] " + context + ": position must be [theta, phi] in degrees");
                detector->SetPosition((*position)[0].value_or(0.0), (*position)[1].value_or(0.0));
            }

            detector->SetAddBackThreshold((*table)["addback_threshold"].value_or(detector->GetAddBackThreshold()));
            detector->SetAddBackWindow((*table)["addback_window"].value_or(detector->GetAddBackWindow()));

            if (auto files = (*table)["calibration_files"].as_array())
            {
                auto& list = fDetectorCalFiles[name];
                for (const auto& f : *files) list.push_back(f.value_or(std::string()));
                if (list.size() != detector->GetNChannels())
                    throw std::runtime_error("[ERROR] " + context +
                                             ": calibration_files must have one entry per channel");
            }
        }
    }

    printf("[INFO] Loaded experiment \"%s\" from %s: %zu modules, %zu detectors\n", GetName(), configFileName.c_str(),
           fDAQModules.size(), fDetectors.size());
}

void TCAExperiment::LoadGainMatch(const std::string& fileName)
{
    printf("[INFO] Loading gain match from %s\n", fileName.c_str());
    auto gainMatch = CACalibration::MakeGainMatch(fileName);
    for (const auto& [moduleName, functions] : gainMatch)
    {
        auto module = GetDAQModule(moduleName);
        if (!module)
        {
            printf("[WARN] Gain match file has section \"%s\" which is not a configured module; ignored\n",
                   moduleName.c_str());
            continue;
        }
        for (size_t ch = 0; ch < functions.size() && ch < module->GetNChannels(); ch++)
            if (functions[ch]) module->GetChannel(ch)->SetGainMatch(functions[ch]);
    }
}

void TCAExperiment::LoadEnergyCalibrations(const std::string& directory, const std::string& pattern)
{
    size_t nLoaded = 0, nMissing = 0;
    for (const auto& detector : fDetectors)
    {
        auto explicitFiles = fDetectorCalFiles.find(detector->GetName());
        for (size_t seg = 0; seg < detector->GetNChannels(); seg++)
        {
            auto        channel = detector->GetChannel(seg);
            std::string fileName;
            if (explicitFiles != fDetectorCalFiles.end())
            {
                fileName = explicitFiles->second[seg];
            } else
            {
                if (directory.empty()) continue;
                fileName = pattern;
                ReplaceAll(fileName, "{detector}", detector->GetName());
                ReplaceAll(fileName, "{segment}", std::to_string(seg + 1));
                ReplaceAll(fileName, "{module}", channel->GetModule()->GetName());
                ReplaceAll(fileName, "{channel}", std::to_string(channel->GetChannelIndex()));
                fileName = (std::filesystem::path(directory) / fileName).string();
            }

            if (!std::filesystem::exists(fileName))
            {
#if DEBUG >= 2
                printf("[WARN] No energy calibration for %s segment %zu (%s)\n", detector->GetName(), seg + 1,
                       fileName.c_str());
#endif
                nMissing++;
                continue;
            }
            channel->SetCalibration(CACalibration::MakeCalibration(fileName));
            nLoaded++;
        }
    }
    printf("[INFO] Loaded %zu energy calibrations (%zu connected channels without one)\n", nLoaded, nMissing);
}

void TCAExperiment::LoadCrosstalkCorrection(const std::string& fileName)
{
    printf("[INFO] Loading crosstalk correction from %s\n", fileName.c_str());

    // Legacy index order used by CAXTalkCorr: multi-channel detectors sorted by name
    std::vector<TCADetector*> legacyOrder;
    for (const auto& detector : fDetectors)
        if (detector->GetNChannels() > 1) legacyOrder.push_back(detector.get());
    std::sort(legacyOrder.begin(), legacyOrder.end(),
              [](const TCADetector* a, const TCADetector* b) { return std::string(a->GetName()) < b->GetName(); });

    for (auto& [section, matrix] : CACrosstalkCorrection::LoadMatrices(fileName))
    {
        TCADetector* detector = GetDetector(section);
        if (!detector && section.rfind("Detector ", 0) == 0)
        {
            const size_t idx = std::stoul(section.substr(9));
            if (idx < legacyOrder.size()) detector = legacyOrder[idx];
        }
        if (!detector)
        {
            printf("[WARN] Crosstalk section \"%s\" does not match any detector; ignored\n", section.c_str());
            continue;
        }
        if (matrix.size() != detector->GetNChannels())
            throw std::runtime_error("[ERROR] Crosstalk matrix \"" + section + "\" is " +
                                     std::to_string(matrix.size()) + "x" + std::to_string(matrix.size()) +
                                     " but detector " + detector->GetName() + " has " +
                                     std::to_string(detector->GetNChannels()) + " channels");

        detector->SetHitCorrection(CACrosstalkCorrection::MakeHitCorrection(matrix));
        printf("[INFO]   %-12s -> %s\n", section.c_str(), detector->GetName());
    }
}

void TCAExperiment::LoadCalibrations(const std::string& gainMatchFileOverride, const std::string& calDirOverride,
                                     const std::string& crosstalkFileOverride)
{
    const std::string gainMatchFile = gainMatchFileOverride.empty() ? fGainMatchFile : gainMatchFileOverride;
    const std::string calDir        = calDirOverride.empty() ? fEnergyCalDir : calDirOverride;
    const std::string pattern       = fEnergyCalPattern.empty() ? kDefaultEnergyPattern : fEnergyCalPattern;
    const std::string crosstalkFile = crosstalkFileOverride.empty() ? fCrosstalkFile : crosstalkFileOverride;

    if (!gainMatchFile.empty()) LoadGainMatch(gainMatchFile);
    if (!calDir.empty() || !fDetectorCalFiles.empty()) LoadEnergyCalibrations(calDir, pattern);
    if (!crosstalkFile.empty()) LoadCrosstalkCorrection(crosstalkFile);
}

void TCAExperiment::PrintInfo() const
{
    printf("================ Experiment: %s ================\n", GetName());
    if (!fTarget.empty()) printf("  Target: %s\n", fTarget.c_str());
    printf("  Tree:   %s\n", fTreeName.empty() ? "(auto-detect)" : fTreeName.c_str());
    for (const auto& module : fDAQModules) module->PrintInfo();
    for (const auto& detector : fDetectors) detector->PrintInfo();
}

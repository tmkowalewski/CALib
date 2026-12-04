#ifndef TCAEXPERIMENT_HPP
#define TCAEXPERIMENT_HPP

// Standard C++ includes
#include <map>
#include <memory>
#include <string>
#include <vector>

// ROOT includes
#include <TNamed.h>

// Project includes
#include "TCADAQModule.hpp"
#include "TCADetector.hpp"

// Experiment class
// Describes one experimental setup: which DAQ modules were read out, which detectors are plugged into
// which module channels, and where the calibrations live. It is normally built from a TOML file
// (see examples/70Ge.toml), but can also be assembled programmatically with AddDAQModule()/AddDetector().
//
// The experiment owns all modules (and through them all channels) and all detectors.
class TCAExperiment : public TNamed
{
  public:
    // Constructors
    TCAExperiment();
    explicit TCAExperiment(const std::string& configFileName);

    // Destructor
    virtual ~TCAExperiment();

    // Getters
    inline const std::string& GetConfigFileName() const { return fConfigFileName; }
    inline const std::string& GetTarget() const { return fTarget; }
    inline const std::string& GetTreeName() const { return fTreeName; } // Empty = auto-detect

    // Listfile conversion settings, from the [conversion] table
    inline const std::string& GetConversionDirectory() const { return fConversionDir; } // Empty = next to listfile
    inline unsigned int       GetTimestampWindow() const { return fTimestampWindow; }
    inline bool               GetKeepEmptyEvents() const { return fKeepEmptyEvents; }

    inline size_t        GetNDAQModules() const { return fDAQModules.size(); }
    inline TCADAQModule* GetDAQModule(size_t idx) const { return fDAQModules.at(idx).get(); }
    TCADAQModule*        GetDAQModule(const std::string& name) const; // nullptr if not found
    inline const std::vector<std::unique_ptr<TCADAQModule>>& GetDAQModules() const { return fDAQModules; }

    inline size_t       GetNDetectors() const { return fDetectors.size(); }
    inline TCADetector* GetDetector(size_t idx) const { return fDetectors.at(idx).get(); }
    TCADetector*        GetDetector(const std::string& name) const; // nullptr if not found
    inline const std::vector<std::unique_ptr<TCADetector>>& GetDetectors() const { return fDetectors; }
    std::vector<TCADetector*>                               GetDetectorsOfType(const std::string& type) const;

    inline size_t      GetNChannels() const { return fChannels.size(); }
    inline TCAChannel* GetChannel(size_t channelID) const { return fChannels.at(channelID); }

    // Setters
    inline void SetTarget(const std::string& target) { fTarget = target; }
    inline void SetTreeName(const std::string& treeName) { fTreeName = treeName; }

    // Methods

    // Reads modules, detectors and calibration settings from a TOML configuration file.
    void LoadConfiguration(const std::string& configFileName);

    // Takes ownership of a module / detector and assigns its experiment-wide ID.
    TCADAQModule* AddDAQModule(std::unique_ptr<TCADAQModule> module);
    TCADetector*  AddDetector(std::unique_ptr<TCADetector> detector);

    // Connects channel `channelIdx` of module `moduleName` as the next segment of `detector`.
    void ConnectChannel(TCADetector* detector, const std::string& moduleName, size_t channelIdx);

    // Loads a gain match (.cags) file and assigns the corrections to channels. Sections in the file are
    // matched to modules by name (e.g. "# clover_cross").
    void LoadGainMatch(const std::string& fileName);

    // Loads energy calibration files for every connected channel. The file name is built from `pattern`
    // by substituting {detector}, {segment} (1-based), {module} and {channel} (0-based).
    void LoadEnergyCalibrations(const std::string& directory, const std::string& pattern);

    // Loads crosstalk matrices (.caxt) and installs them as detector hit corrections. A section named after a
    // detector ("# C1") is assigned to that detector. Legacy CAXTalkCorr sections ("# Detector N") are assigned
    // to the N-th multi-channel detector sorted by name (B1, B2, B3, B5, C1, ...), which is the order
    // CAXTalkCorr writes them in.
    void LoadCrosstalkCorrection(const std::string& fileName);

    // Loads the calibrations listed in the [calibration] table of the configuration file (if any).
    // Command-line style overrides can be given; empty strings mean "use the config file value".
    void LoadCalibrations(const std::string& gainMatchFileOverride = "", const std::string& calDirOverride = "",
                          const std::string& crosstalkFileOverride = "");

    virtual void PrintInfo() const;

  private:
    void RebuildChannelList();

    std::string                                     fConfigFileName;   // Configuration file path
    std::string                                     fTarget;           // Target name
    std::string                                     fTreeName;         // Name of TTree in run files (empty = auto)
    std::string                                     fGainMatchFile;    // From [calibration] gain_match_file
    std::string                                     fEnergyCalDir;     // From [calibration] energy_dir
    std::string                                     fEnergyCalPattern; // From [calibration] energy_pattern
    std::string                                     fCrosstalkFile;    // From [calibration] crosstalk_file
    std::string                                     fConversionDir;    // From [conversion] tree_dir
    unsigned int                                    fTimestampWindow = 2;     // From [conversion] timestamp_window
    bool                                            fKeepEmptyEvents = false; // From [conversion] keep_empty_events
    std::map<std::string, std::vector<std::string>> fDetectorCalFiles; // Detector -> explicit calibration files
    std::vector<std::unique_ptr<TCADAQModule>>      fDAQModules;       // Owned DAQ modules
    std::vector<std::unique_ptr<TCADetector>>       fDetectors;        // Owned detectors
    std::vector<TCAChannel*>                        fChannels;         // All channels, indexed by channel ID
};

#endif // TCAEXPERIMENT_HPP

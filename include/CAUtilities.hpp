#ifndef CAUTILITIES_HPP
#define CAUTILITIES_HPP

// Standard C++ includes
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

// Boost includes
#include <boost/program_options.hpp>

// ROOT includes

// Project includes

namespace CAUtilities
{
// Standard command-line arguments understood by every CALib based sorting program.
struct Args
{
    std::string                           configFile;     // Experiment TOML file
    std::vector<std::string>              inputFiles;     // Run file(s) to sort
    std::string                           outputFile;     // Output ROOT file
    std::string                           calibrationDir; // Overrides [calibration] energy_dir
    std::string                           gainMatchFile;  // Overrides [calibration] gain_match_file
    std::string                           xtalkFile;      // Overrides [calibration] crosstalk_file
    std::string                           treeDir;        // Overrides [conversion] tree_dir
    bool                                  reconvert   = false; // Convert listfiles even if a run file exists
    bool                                  convertOnly = false; // Only convert listfiles, do not sort
    unsigned int                          threadCount = 1;
    long long                             maxEvents   = 0; // 0 = all
    boost::program_options::variables_map vm;              // Full parse result (incl. user options)
};

// Parses the standard options. A sorting program can add its own options through `userOptions`;
// their values are available in Args::vm afterwards.
Args ParseArguments(int argc, char* argv[], const boost::program_options::options_description* userOptions = nullptr);

void PrintConfiguration(const Args& args);

void DisplayProgressBar(const std::atomic<uint64_t>& processedEntries, uint64_t totalEntries,
                        const std::atomic<bool>& done);

// Returns the name of the first TTree found in a ROOT file (empty if none).
std::string FindTreeName(const std::string& fileName);

// Reads a CASort-style sectioned text file ("# section" headers followed by numeric rows).
// Returns section name -> rows of numbers.
std::vector<std::pair<std::string, std::vector<std::vector<double>>>> ReadSectionedFile(const std::string& fileName);

} // namespace CAUtilities

#endif // CAUTILITIES_HPP

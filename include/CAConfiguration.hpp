#ifndef CACONFIGURATION_HPP
#define CACONFIGURATION_HPP

// Standard C++ includes
#include <algorithm>
#include <thread>

// Library-wide compile-time configuration.
// Anything experiment specific (module names, detectors, calibration files, ...) belongs in the
// experiment TOML file read by TCAExperiment, NOT here.

// Debug verbosity (0 = quiet, 1 = info, 2 = verbose, 3 = per-event output)
#ifndef DEBUG
    #define DEBUG 1
#endif

namespace CAConfiguration
{
// Default maximum number of hardware threads used for processing
inline const unsigned int kMaxThreads = std::max(1U, std::min(15U, std::thread::hardware_concurrency()));

// Default time conversion for Mesytec MDPP channel/trigger time (ns per TDC bin)
inline constexpr double kDefaultNsPerTimeBin = 0.098;

} // namespace CAConfiguration

#endif // CACONFIGURATION_HPP

#ifndef CAADDBACK_HPP
#define CAADDBACK_HPP

// Standard C++ includes
#include <vector>

// ROOT includes

// Project includes
#include "TCAHit.hpp"

// Add-back for segmented detectors (clovers), generalized from CASort's CAAddBack to any number of
// segments and to work directly on the channel hits stored in TCAEvent.
namespace CAAddBack
{
// Default constants (can be overridden per detector in the TOML file: addback_threshold / addback_window)
inline constexpr double kAddBackThreshold = 150; // Energy threshold (keV) for add-back
inline constexpr double kAddBackWindow    = 150; // Time window (ns) around primary hit for add-back

// Builds the add-back hit of one detector from its channel hits:
//   * the primary is the highest-energy hit above `threshold`,
//   * every other hit above `threshold` within `window` ns of the primary is added to it.
// Returns false (and leaves `result` untouched) if no hit is above threshold.
bool GetAddBackHit(const std::vector<TCAChannelHit>& hits, double threshold, double window, TCADetectorHit& result);

} // namespace CAAddBack

#endif // CAADDBACK_HPP

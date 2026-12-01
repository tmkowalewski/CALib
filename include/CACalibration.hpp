#ifndef CACALIBRATION_HPP
#define CACALIBRATION_HPP

// Standard C++ includes
#include <functional>
#include <map>
#include <string>
#include <vector>

// ROOT includes
#include <TSpline.h>

// Project includes

// Energy calibration and gain-match file readers (ported from CASort's CACalibration / CAGainCorrection).
namespace CACalibration
{
inline constexpr double kMaxCalibrationEnergy = 7282.92; // Spline correction only trusted below this energy (keV)

// --- Energy calibration (*.cal_params.txt: "offset slope" line followed by optional spline knots) -------

TSpline3 LoadSplineCorrParams(const std::string& fileName);

std::vector<double> LoadLinearCalParams(const std::string& fileName);

// Returns E(x) = slope * x + offset (+ spline correction below kMaxCalibrationEnergy).
// Returns an empty std::function if the file cannot be opened.
std::function<double(double)> MakeCalibration(const std::string& fileName);

// --- Gain match (*.cags: "# <module_name>" sections of "channel offset gain" lines) ---------------------

// Returns module name -> per-channel gain match functions (indexed by channel number).
std::map<std::string, std::vector<std::function<double(double)>>> MakeGainMatch(const std::string& fileName);

} // namespace CACalibration

#endif // CACALIBRATION_HPP

// Standard C++ includes
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>

// ROOT includes

// Project includes
#include "CACalibration.hpp"
#include "CAUtilities.hpp"

namespace
{
// Returns the numeric (non-empty, non-comment) lines of a calibration file.
std::vector<std::string> ReadDataLines(const std::string& fileName, bool& opened)
{
    std::vector<std::string> lines;
    std::ifstream            file(fileName);
    opened = file.is_open();
    if (!opened) return lines;

    std::string line;
    while (std::getline(file, line))
    {
        const size_t first = line.find_first_not_of(" \t\r\n\f\v");
        if (first == std::string::npos || line[first] == '#') continue;
        lines.push_back(line.substr(first));
    }
    return lines;
}
} // namespace

TSpline3 CACalibration::LoadSplineCorrParams(const std::string& fileName)
{
    bool opened = false;
    auto lines  = ReadDataLines(fileName, opened);
    if (!opened)
    {
        fprintf(stderr, "[WARN] Failed to open calibration file %s, no spline correction used\n", fileName.c_str());
        return TSpline3();
    }

    // The first data line holds the linear parameters; the remaining lines are "x y" spline knots.
    std::vector<double> knotX, knotY;
    for (size_t i = 1; i < lines.size(); i++)
    {
        std::istringstream iss(lines[i]);
        double             x, y;
        if (iss >> x >> y)
        {
            knotX.push_back(x);
            knotY.push_back(y);
        }
    }
    if (knotX.empty()) return TSpline3();

    // "b1e1": first derivative fixed (to 0) at both ends, avoiding unphysical behaviour at the edges
    return TSpline3("spline", knotX.data(), knotY.data(), static_cast<int>(knotX.size()), "b1e1");
}

std::vector<double> CACalibration::LoadLinearCalParams(const std::string& fileName)
{
    std::vector<double> params = {0.0, 1.0}; // offset, slope (identity)
    bool                opened = false;
    for (const auto& line : ReadDataLines(fileName, opened))
    {
        std::istringstream iss(line);
        double             offset, slope;
        if (iss >> offset >> slope)
        {
            params = {offset, slope};
            break;
        }
    }
    if (!opened) fprintf(stderr, "[WARN] Failed to open calibration file %s\n", fileName.c_str());
    return params;
}

std::function<double(double)> CACalibration::MakeCalibration(const std::string& fileName)
{
    if (!std::ifstream(fileName).is_open()) return {};

    const auto   linear = LoadLinearCalParams(fileName);
    const double offset = linear[0];
    const double slope  = linear[1];
    TSpline3     spline = LoadSplineCorrParams(fileName);

    if (spline.GetNp() == 0) return [slope, offset](double x) { return slope * x + offset; };

    // Linear calibration plus the spline correction. Outside the knot range the correction is held at its end value
    // (the spline is evaluated at the nearest end knot) instead of extrapolating the end cubic, which can diverge.
    // The "b1e1" end conditions give zero slope at the end knots, so the held correction joins smoothly: no step or
    // kink that could split a peak at the boundary.
    const double xMin = spline.GetXmin();
    const double xMax = spline.GetXmax();
    return [slope, offset, spline, xMin, xMax](double x) {
        const double linearE = slope * x + offset;
        return linearE + spline.Eval(std::clamp(linearE, xMin, xMax));
    };
}

std::map<std::string, std::vector<std::function<double(double)>>>
    CACalibration::MakeGainMatch(const std::string& fileName)
{
    std::map<std::string, std::vector<std::function<double(double)>>> result;

    for (const auto& [section, rows] : CAUtilities::ReadSectionedFile(fileName))
    {
        auto& functions = result[section];
        for (const auto& row : rows)
        {
            if (row.size() != 3)
                throw std::runtime_error("[ERROR] Unexpected format in gain match file " + fileName +
                                         " (expected: channel offset gain)");
            const size_t channel = static_cast<size_t>(row[0]);
            const double offset  = row[1];
            const double gain    = row[2];
            if (functions.size() <= channel) functions.resize(channel + 1);
            functions[channel] = [offset, gain](double x) { return gain * x + offset; };
        }
    }
    return result;
}

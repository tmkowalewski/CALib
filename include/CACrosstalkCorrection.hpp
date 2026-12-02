#ifndef CACROSSTALKCORRECTION_HPP
#define CACROSSTALKCORRECTION_HPP

// Standard C++ includes
#include <string>
#include <utility>
#include <vector>

// ROOT includes

// Project includes
#include "TCADetector.hpp"

// Crystal-to-crystal crosstalk correction for segmented detectors (ported from CASort's CACrosstalkCorrection).
//
// For the hits of one detector in one event, each segment energy is corrected with
//     E_i' = E_i - sum_j a(i,j) * E_j        (sum over the other hit segments j, using the measured E_j)
// The matrices are produced by CAXTalkCorr and stored in a .caxt file:
//     # Channel  a_i0  a_i1  a_i2  a_i3      <- column header (ignored)
//     # C1                                   <- section: detector name ...
//     0   0.0   1.2e-4  3.5e-4  -9.2e-5
//     ...
//     # Detector 0                           <- ... or legacy CAXTalkCorr index
// See TCAExperiment::LoadCrosstalkCorrection for how sections are assigned to detectors.
namespace CACrosstalkCorrection
{
typedef std::vector<std::vector<double>> Matrix; // Matrix[i][j] = a(i,j), indexed by detector segment

inline constexpr size_t kMaxSegments = 32; // Largest supported matrix (segments per detector)

// Reads all matrices of a .caxt file, in file order, together with their section names.
std::vector<std::pair<std::string, Matrix>> LoadMatrices(const std::string& fileName);

// Wraps a matrix into a detector hit correction (see TCADetector::SetHitCorrection).
TCADetector::HitCorrection MakeHitCorrection(const Matrix& matrix);

} // namespace CACrosstalkCorrection

#endif // CACROSSTALKCORRECTION_HPP

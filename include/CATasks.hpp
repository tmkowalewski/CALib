#ifndef CATASKS_HPP
#define CATASKS_HPP

// Standard C++ includes

// ROOT includes

// Project includes
#include "TCAEvent.hpp"

// Library-provided tasks. Each has the task signature `void(TCAEvent*)` and can be added directly:
//     sorter.AddTask("BuildChannelHits", CATasks::BuildChannelHits, TCATask::kBuild);
// They also serve as templates for writing your own tasks.
namespace CATasks
{
// [kBuild] For every connected channel with valid (non-NaN) energy and time data, creates a TCAChannelHit
// with the gain-matched, calibrated energy and the time in ns, stored under the channel's detector.
void BuildChannelHits(TCAEvent* event);

// [kCorrect] Runs each detector's optional hit correction (TCADetector::SetHitCorrection) on its hits.
void ApplyDetectorCorrections(TCAEvent* event);

// [kCompute] For every detector, combines the coincident channel hits (crystals of the same detector)
// into one TCADetectorHit using the detector's add-back threshold and window. Single-channel detectors
// simply produce one detector hit per channel hit above threshold.
void CalcAddbackEnergies(TCAEvent* event);

} // namespace CATasks

#endif // CATASKS_HPP

#ifndef TCAHIT_HPP
#define TCAHIT_HPP

// Standard C++ includes
#include <cmath>
#include <cstddef>

// ROOT includes

// Project includes

// Forward declarations
class TCAChannel;
class TCADetector;

// A valid signal in one channel during an event (raw value, calibrated energy and time).
// Created by CATasks::BuildChannelHits (or a user-supplied equivalent) and stored in TCAEvent,
// grouped by the detector the channel belongs to.
class TCAChannelHit
{
  public:
    const TCAChannel* fChannel = nullptr; // Channel that recorded the hit
    int               fIndex   = -1;      // Segment index inside the detector (e.g. clover crystal 0..3)
    double            fRaw     = NAN;     // Raw value of the module's energy filter
    double            fEnergy  = NAN;     // Calibrated energy (keV)
    double            fTime    = NAN;     // Hit time (ns)
};

// A reconstructed hit in a whole detector (e.g. the add-back energy of a clover).
// Created by CATasks::CalcAddbackEnergies (or a user-supplied equivalent).
class TCADetectorHit
{
  public:
    const TCADetector* fDetector     = nullptr; // Detector that was hit
    double             fEnergy       = NAN;     // Total (e.g. add-back) energy (keV)
    double             fTime         = NAN;     // Time of the hit (ns), e.g. time of the primary crystal
    int                fPrimary      = -1;      // Segment index of the primary (highest energy) channel
    unsigned int       fMultiplicity = 0;       // Number of channels that contributed
};

#endif // TCAHIT_HPP

// Standard C++ includes
#include <cstdio>

// ROOT includes
#include <TString.h>

// Project includes
#include "TCAChannel.hpp"
#include "TCADAQModule.hpp"
#include "TCADetector.hpp"

TCAChannel::TCAChannel(TCADAQModule* module, size_t channelIndex)
    : TNamed(Form("%s_ch%02zu", module->GetName(), channelIndex),
             Form("%s channel %zu", module->GetName(), channelIndex)),
      fChannelIndex(channelIndex), fModule(module)
{
}

TCAChannel::~TCAChannel()
{
}

void TCAChannel::SetDetector(TCADetector* detector, int detectorIndex)
{
    fDetector      = detector;
    fDetectorIndex = detectorIndex;
}

void TCAChannel::PrintInfo() const
{
    printf("    Channel %-20s (ID %3zu)  detector: %-8s segment: %2d  gain match: %-3s  calibration: %-3s\n", GetName(),
           fChannelID, fDetector ? fDetector->GetName() : "-", fDetectorIndex, HasGainMatch() ? "yes" : "no",
           HasCalibration() ? "yes" : "no");
}

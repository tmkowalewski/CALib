// Standard C++ includes
#include <cstdio>
#include <stdexcept>
#include <string>

// ROOT includes

// Project includes
#include "CAAddBack.hpp"
#include "TCAChannel.hpp"
#include "TCADAQModule.hpp"
#include "TCADetector.hpp"

TCADetector::TCADetector(const char* name, const char* type)
    : TNamed(name, type), fType(type), fAddBackThreshold(CAAddBack::kAddBackThreshold),
      fAddBackWindow(CAAddBack::kAddBackWindow)
{
}

TCADetector::~TCADetector()
{
}

void TCADetector::SetPosition(double theta, double phi)
{
    fTheta       = theta;
    fPhi         = phi;
    fHasPosition = true;
}

void TCADetector::AddChannel(TCAChannel* channel)
{
    if (channel->IsConnected())
        throw std::runtime_error("[ERROR] Channel " + std::string(channel->GetName()) +
                                 " is already used by detector " + channel->GetDetector()->GetName() +
                                 ", cannot also connect it to " + GetName());
    channel->SetDetector(this, static_cast<int>(fChannels.size()));
    fChannels.push_back(channel);
}

void TCADetector::PrintInfo() const
{
    std::string channels;
    for (const auto* ch : fChannels)
        channels += std::string(channels.empty() ? "" : ", ") + ch->GetModule()->GetName() + ":" +
                    std::to_string(ch->GetChannelIndex());

    printf("  Detector %-8s (ID %2zu)  type: %-10s", GetName(), fDetectorID, GetType());
    if (fHasPosition)
        printf("  (theta, phi) = (%6.2f, %6.2f)", fTheta, fPhi);
    else
        printf("  (theta, phi) = (   n/a,    n/a)");
    printf("  channels: [%s]\n", channels.c_str());
}

// Standard C++ includes
#include <cstdio>

// ROOT includes

// Project includes
#include "TCAHistogramManager.hpp"

TCAHistogramBase* TCAHistogramManager::GetHistogram(const std::string& directory, const std::string& name) const
{
    auto it = fIndex.find(MakeKey(directory, name));
    return it == fIndex.end() ? nullptr : fHistograms[it->second].get();
}

void TCAHistogramManager::BuildAll()
{
    for (auto& histogram : fHistograms) histogram->Build();
}

void TCAHistogramManager::WriteAll(TDirectory* outputDir)
{
    for (auto& histogram : fHistograms)
    {
        if (!histogram->IsBuilt()) continue;

        TDirectory* dir = outputDir;
        if (!histogram->GetDirectory().empty())
        {
            dir = outputDir->GetDirectory(histogram->GetDirectory().c_str());
            if (!dir) dir = outputDir->mkdir(histogram->GetDirectory().c_str(), "", true);
        }
        dir->cd();
        histogram->Merge()->Write();
    }
    outputDir->cd();
}

void TCAHistogramManager::PrintInfo() const
{
    printf("  Histograms (%zu):\n", fHistograms.size());
    for (const auto& histogram : fHistograms)
        printf("    %-40s %s\n",
               (histogram->GetDirectory().empty() ? std::string(histogram->GetName())
                                                  : histogram->GetDirectory() + "/" + histogram->GetName())
                   .c_str(),
               histogram->GetTitle());
}

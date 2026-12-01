#ifndef TCAHISTOGRAMMANAGER_HPP
#define TCAHISTOGRAMMANAGER_HPP

// Standard C++ includes
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

// ROOT includes
#include <TDirectory.h>

// Project includes
#include "TCAHistogram.hpp"

// Registry of all histograms filled during a sort.
//
// Usage (during set up, before TCASorter::Sort()):
//     auto hAB = sorter.GetHistogramManager().Add<TH2D>("clover", "abE", "Add-back;E (keV);Det", 20000, 0, 10000,
//                                                       8, 0, 8);
// then inside a task:
//     event->Fill(hAB, energy, detID);
class TCAHistogramManager
{
  public:
    // Constructors
    TCAHistogramManager()                           = default;
    TCAHistogramManager(const TCAHistogramManager&) = delete;

    // Destructor
    ~TCAHistogramManager() = default;

    // Getters
    inline size_t            GetNHistograms() const { return fHistograms.size(); }
    inline TCAHistogramBase* GetHistogram(size_t idx) const { return fHistograms.at(idx).get(); }
    TCAHistogramBase*        GetHistogram(const std::string& directory, const std::string& name) const;

    template <typename T> inline TCAHistogram<T>* GetHistogram(TCAHistogramHandle<T> handle) const
    {
        return static_cast<TCAHistogram<T>*>(fHistograms.at(handle.GetIndex()).get());
    }

    // Methods

    // Declares a histogram of type T (TH1D, TH2D, TH3I, ...) in `directory` of the output file.
    // Remaining arguments are the usual ROOT constructor arguments after name and title.
    template <typename T, typename... Args>
    TCAHistogramHandle<T> Add(const std::string& directory, const char* name, const char* title, Args... args)
    {
        const std::string key = MakeKey(directory, name);
        if (fIndex.count(key)) throw std::runtime_error("[ERROR] Histogram \"" + key + "\" already registered");
        fHistograms.push_back(std::make_unique<TCAHistogram<T>>(directory, name, title, args...));
        fIndex[key] = fHistograms.size() - 1;
        return TCAHistogramHandle<T>(fHistograms.size() - 1);
    }

    // Creates the underlying thread-safe objects. Called by TCASorter after ROOT MT is configured.
    void BuildAll();

    // Merges every histogram over all threads and writes it into `outputDir`, creating sub-directories.
    void WriteAll(TDirectory* outputDir);

    void PrintInfo() const;

  private:
    static std::string MakeKey(const std::string& directory, const std::string& name)
    {
        return directory.empty() ? name : directory + "/" + name;
    }

    std::vector<std::unique_ptr<TCAHistogramBase>> fHistograms; // Owned histograms, index == handle
    std::unordered_map<std::string, size_t>        fIndex;      // "dir/name" -> index
};

#endif // TCAHISTOGRAMMANAGER_HPP

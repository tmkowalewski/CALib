#ifndef TCAINPUTLAYOUT_HPP
#define TCAINPUTLAYOUT_HPP

// Standard C++ includes
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// ROOT includes

// Project includes

// Describes where every (module, filter) of the experiment is found in the input tree. TCASorter builds it from the
// first input file (TCASorter::ValidateInput) and every TCAEvent uses it to attach its branch readers.
//
// Two input formats are supported:
//   kMvmeArrays  Trees exported by mvme: one fixed-size double array branch "<module>.<filter>" per filter, NaN
//                where a channel has no data.
//   kCALibRaw    CALib run files ("*.CALib.tree.root", see CARawFormat.hpp): only channels with data are stored,
//                raw values are 16-bit integers (dithered on read).
struct TCAInputLayout
{
    enum class EFormat
    {
        kMvmeArrays,
        kCALibRaw
    };

    enum class ESource
    {
        kMissing,         // Not in the input: reads as NaN
        kArray,           // kMvmeArrays: "<module>.<filter>" double array
        kHitValue,        // kCALibRaw: per-hit value branch (valueIndex = branch / flag bit index)
        kHitFlag,         // kCALibRaw: per-hit flag bit (flagMask), read as 0/1
        kModuleTimestamp, // kCALibRaw: event timestamp + module offset
        kTriggerTime      // kCALibRaw: trigger time list, element = trigger input (0 = T0, 1 = T1)
    };

    struct Filter
    {
        ESource       source     = ESource::kMissing;
        int           valueIndex = -1; // kHitValue
        std::uint8_t  flagMask   = 0;  // kHitFlag
        bool          dither     = false;
    };

    EFormat                               format = EFormat::kMvmeArrays;
    std::string                           treeName;
    std::vector<std::vector<Filter>>      filters;      // [module][filter]
    std::vector<bool>                     moduleStored; // kCALibRaw: module has branches in the tree
    std::vector<std::vector<std::string>> valueNames;   // kCALibRaw: [module] value branches (index = flag bit)

    inline bool IsCALibRaw() const { return format == EFormat::kCALibRaw; }
    inline bool HasFilter(size_t moduleID, size_t filterIdx) const
    {
        return moduleID < filters.size() && filterIdx < filters[moduleID].size() &&
               filters[moduleID][filterIdx].source != ESource::kMissing;
    }
};

#endif // TCAINPUTLAYOUT_HPP

#ifndef CARAWFORMAT_HPP
#define CARAWFORMAT_HPP

// Standard C++ includes
#include <cstdint>
#include <string>

// ROOT includes

// Project includes

// Layout of CALib run files ("<run>.CALib.tree.root"), written by CAListfileConverter and read by TCAEvent.
//
// A CALib run file holds
//   * TTree "raw":   one entry per trigger, built from the MVLC listfile by matching module timestamps,
//   * TTree "cal":   reserved for a future calibrated / corrected tree,
//   * TDirectory "meta": format version, source listfile, DAQ configuration, conversion statistics and one
//                         TNamed per module ("meta/modules/<module>", title = type and stored value names).
//
// Raw tree branches. Only channels that fired are stored (no NaN padding); raw ADC/TDC values are stored as the
// exact 16-bit integers from the digitizer and dithered with [0,1) noise when read (TCAEvent):
//
//   timestamp                                   ULong64_t  Event time: earliest module timestamp (ext16 << 30 | ts30)
//   <module>.ts_offset                          Char_t     Module timestamp - event timestamp; kAbsent if the module
//                                                          has no sub-event in this trigger
//   <module>.nhits                              UShort_t   Number of channels with data
//   <module>.channel[<module>.nhits]            UChar_t    Channel number (0..15)
//   <module>.flags[<module>.nhits]              UChar_t    Bit i (i < kMaxValues): value i present; kPileup; kOverflow
//   <module>.<value>[<module>.nhits]            UShort_t   One branch per stored value, e.g. "amplitude",
//                                                          "channel_time" (SCP) or "integration_long",
//                                                          "integration_short", "channel_time" (QDC)
//   <module>.ntrig                              UShort_t   Number of trigger-time words
//   <module>.trigger_channel[<module>.ntrig]    UChar_t    Trigger input (0 = T0, 1 = T1)
//   <module>.trigger_time[<module>.ntrig]       UShort_t   Trigger time
//
// Value names match the CAModuleTypes filter names, so tasks read the new files exactly like the old mvme trees
// through TCAEvent::GetRaw(module, filter, channel). "pileup" and "overflow" are served from the flags,
// "module_timestamp" from timestamp + ts_offset.
namespace CARawFormat
{
// File contents
inline constexpr const char* kRawTreeName        = "raw";
inline constexpr const char* kCalibratedTreeName = "cal"; // Reserved for a calibrated/corrected tree
inline constexpr const char* kMetaDirectory      = "meta";
inline constexpr const char* kModulesDirectory   = "modules"; // Inside kMetaDirectory
inline constexpr const char* kFormatKey          = "format";  // TNamed: name = key, title = kFormatVersion
inline constexpr const char* kFormatVersion      = "calib-raw-v1";
inline constexpr const char* kFileSuffix         = ".CALib.tree.root";

// Branch names
inline constexpr const char* kTimestampBranch = "timestamp";
inline constexpr const char* kOffsetSuffix    = "ts_offset";
inline constexpr const char* kNHitsSuffix     = "nhits";
inline constexpr const char* kChannelSuffix   = "channel";
inline constexpr const char* kFlagsSuffix     = "flags";
inline constexpr const char* kNTrigSuffix     = "ntrig";
inline constexpr const char* kTrigChanSuffix  = "trigger_channel";
inline constexpr const char* kTrigTimeSuffix  = "trigger_time";

// Filter names that are not stored as value branches but derived from other branches
inline constexpr const char* kPileupFilter    = "pileup";
inline constexpr const char* kOverflowFilter  = "overflow";
inline constexpr const char* kTimestampFilter = "module_timestamp";

// Limits and flag bits
inline constexpr int          kMaxValues   = 5;              // Value branches per module (flag bits 0..4)
inline constexpr std::uint8_t kPileup      = 1u << 5;        // Pile-up bit of the energy word
inline constexpr std::uint8_t kOverflow    = 1u << 6;        // Overflow bit of the energy word
inline constexpr std::int8_t  kAbsent      = -128;           // ts_offset of a module missing from the trigger
inline constexpr int          kMaxHits     = 64;             // Upper bound on hits per module and trigger
inline constexpr int          kMaxTriggers = 2;              // Trigger inputs T0, T1

inline std::string BranchName(const std::string& module, const std::string& suffix)
{
    return module + "." + suffix;
}
} // namespace CARawFormat

#endif // CARAWFORMAT_HPP

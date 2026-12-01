#ifndef TCADETECTOR_HPP
#define TCADETECTOR_HPP

// Standard C++ includes
#include <functional>
#include <string>
#include <vector>

// ROOT includes
#include <TNamed.h>

// Project includes

// Forward declarations
class TCAChannel;
class TCAChannelHit;

// A physical detector (clover, single-crystal HPGe, CeBr3, paddle, ...) read out by one or more channels.
//
// Detectors are generic: the type is a free-form string from the configuration ("clover", "cebr", ...)
// that tasks can test with IsType(). Multi-channel detectors (e.g. a 4-crystal clover) list their
// channels in segment order; the position of a channel in that list is its "detector index".
class TCADetector : public TNamed
{
  public:
    // Optional detector-level correction applied to all channel hits of the detector in an event
    // (e.g. clover crystal-to-crystal crosstalk correction). Run by CATasks::ApplyDetectorCorrections.
    typedef std::function<void(std::vector<TCAChannelHit>& hits)> HitCorrection;

    // Constructors
    TCADetector() = delete;
    TCADetector(const char* name, const char* type);

    // Destructor
    virtual ~TCADetector();

    // Getters
    inline size_t                          GetDetectorID() const { return fDetectorID; }
    inline const char*                     GetType() const { return fType.c_str(); }
    inline bool                            IsType(const std::string& type) const { return fType == type; }
    inline size_t                          GetNChannels() const { return fChannels.size(); }
    inline TCAChannel*                     GetChannel(size_t idx) const { return fChannels.at(idx); }
    inline const std::vector<TCAChannel*>& GetChannels() const { return fChannels; }
    inline double                          GetTheta() const { return fTheta; } // Polar angle (deg)
    inline double                          GetPhi() const { return fPhi; }     // Azimuthal angle (deg)
    inline bool                            HasPosition() const { return fHasPosition; }
    inline double                          GetAddBackThreshold() const { return fAddBackThreshold; }
    inline double                          GetAddBackWindow() const { return fAddBackWindow; }
    inline const HitCorrection&            GetHitCorrection() const { return fHitCorrection; }
    inline bool                            HasHitCorrection() const { return static_cast<bool>(fHitCorrection); }

    // Setters
    inline void SetDetectorID(size_t id) { fDetectorID = id; }
    void        SetPosition(double theta, double phi);
    inline void SetAddBackThreshold(double threshold) { fAddBackThreshold = threshold; }
    inline void SetAddBackWindow(double window) { fAddBackWindow = window; }
    inline void SetHitCorrection(const HitCorrection& func) { fHitCorrection = func; }

    // Methods

    // Appends a channel to this detector and links the channel back to it.
    void AddChannel(TCAChannel* channel);

    virtual void PrintInfo() const;

  protected:
    size_t                   fDetectorID = 0;      // Unique ID within the experiment (index in experiment list)
    std::string              fType;                // Detector type (e.g. "clover", "cebr")
    std::vector<TCAChannel*> fChannels;            // Channels in segment order (not owned)
    double                   fTheta       = 0.0;   // Polar angle (deg)
    double                   fPhi         = 0.0;   // Azimuthal angle (deg)
    bool                     fHasPosition = false; // True if position was configured
    double                   fAddBackThreshold;    // Minimum crystal energy (keV) used in add-back
    double                   fAddBackWindow;       // Coincidence window (ns) relative to primary crystal
    HitCorrection            fHitCorrection;       // Optional detector-level correction
};

#endif // TCADETECTOR_HPP

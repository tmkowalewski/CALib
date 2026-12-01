#ifndef TCACHANNEL_HPP
#define TCACHANNEL_HPP

// Standard C++ includes
#include <functional>

// ROOT includes
#include <TNamed.h>

// Project includes

// Forward declarations
class TCADAQModule;
class TCADetector;

// One physical input of a DAQ module (e.g. channel 5 of the "clover_back" MDPP-16).
//
// A channel knows which module it lives on and, if it is plugged into a detector, which detector and
// which segment/crystal of that detector it reads out. It also owns the per-channel energy corrections
// (gain match followed by energy calibration) so that every task converts raw values the same way.
class TCAChannel : public TNamed
{
  public:
    typedef std::function<double(double)> Correction;

    // Constructors
    TCAChannel() = delete;
    TCAChannel(TCADAQModule* module, size_t channelIndex);

    // Destructor
    virtual ~TCAChannel();

    // Getters
    inline size_t        GetChannelID() const { return fChannelID; }       // Unique ID within the experiment
    inline size_t        GetChannelIndex() const { return fChannelIndex; } // Index on the module (0..N-1)
    inline TCADAQModule* GetModule() const { return fModule; }
    inline TCADetector*  GetDetector() const { return fDetector; }
    inline int           GetDetectorIndex() const { return fDetectorIndex; } // Segment index in detector (-1 if none)
    inline bool          IsConnected() const { return fDetector != nullptr; }
    inline bool          HasGainMatch() const { return static_cast<bool>(fGainMatch); }
    inline bool          HasCalibration() const { return static_cast<bool>(fCalibration); }

    // Setters
    inline void SetChannelID(size_t id) { fChannelID = id; }
    void        SetDetector(TCADetector* detector, int detectorIndex);
    inline void SetGainMatch(const Correction& func) { fGainMatch = func; }
    inline void SetCalibration(const Correction& func) { fCalibration = func; }

    // Methods

    // Applies gain match then energy calibration (each only if set) to a raw value.
    inline double CalibrateEnergy(double raw) const
    {
        const double matched = fGainMatch ? fGainMatch(raw) : raw;
        return fCalibration ? fCalibration(matched) : matched;
    }

    virtual void PrintInfo() const;

  protected:
    size_t        fChannelID     = 0;       // Unique ID for the channel within the experiment
    size_t        fChannelIndex  = 0;       // Channel number on the module
    TCADAQModule* fModule        = nullptr; // Module this channel belongs to (not owned)
    TCADetector*  fDetector      = nullptr; // Detector plugged into this channel (not owned)
    int           fDetectorIndex = -1;      // Index of this channel inside the detector (e.g. clover crystal)
    Correction    fGainMatch;               // Raw -> gain matched raw
    Correction    fCalibration;             // Gain matched raw -> energy (keV)
};

#endif // TCACHANNEL_HPP

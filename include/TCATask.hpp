#ifndef TCATASK_HPP
#define TCATASK_HPP

// Standard C++ includes
#include <functional>
#include <string>

// ROOT includes
#include <TNamed.h>

// Project includes

// Forward declarations
class TCAEvent;

// A unit of per-event work run by TCASorter.
//
// A task wraps any callable with the signature `void(TCAEvent*)`, e.g.
//     void CalcAddbackEnergies(TCAEvent* event);
// and tells the sorter *when* to run it:
//   * Stage     - coarse ordering. All tasks of an earlier stage run before any task of a later one;
//                 within a stage tasks run in the order they were added.
//   * Condition - optional predicate; the task is skipped for events where it returns false.
//   * Enabled   - tasks can be switched on/off (e.g. from command-line options) without removing them.
//
// Task functions are called concurrently from several threads with different TCAEvent objects, so they
// must not modify shared state other than through the event (histograms, hits, variables).
class TCATask : public TNamed
{
  public:
    typedef std::function<void(TCAEvent*)>       TaskFunction;
    typedef std::function<bool(const TCAEvent*)> ConditionFunction;

    enum EStage
    {
        kBuild   = 0, // Build basic objects from raw data (channel hits)
        kCorrect = 1, // Apply corrections to hits (crosstalk, time alignment, ...)
        kCompute = 2, // Compute derived quantities (add-back, multiplicities, coincidences, ...)
        kFilter  = 3, // Event selection / vetoes (call event->Reject())
        kFill    = 4, // Fill histograms
        kNStages
    };

    // Constructors
    TCATask() = delete;
    TCATask(const char* name, TaskFunction function, EStage stage = kCompute);

    // Destructor
    virtual ~TCATask();

    // Getters
    inline EStage GetStage() const { return fStage; }
    inline bool   IsEnabled() const { return fEnabled; }
    inline bool   HasCondition() const { return static_cast<bool>(fCondition); }

    // Setters (return *this so they can be chained after TCASorter::AddTask)
    inline TCATask& SetStage(EStage stage)
    {
        fStage = stage;
        return *this;
    }
    inline TCATask& SetEnabled(bool enabled)
    {
        fEnabled = enabled;
        return *this;
    }
    inline TCATask& SetCondition(const ConditionFunction& condition)
    {
        fCondition = condition;
        return *this;
    }

    // Methods

    // Runs the task on an event if its condition (if any) is satisfied. Returns true if it ran.
    inline bool Execute(TCAEvent* event)
    {
        if (fCondition && !fCondition(event)) return false;
        fFunction(event);
        return true;
    }

    static const char* GetStageName(EStage stage);

    virtual void PrintInfo() const;

  protected:
    TaskFunction      fFunction;       // Work to do on each event
    ConditionFunction fCondition;      // Optional predicate deciding whether to run
    EStage            fStage;          // Ordering stage
    bool              fEnabled = true; // If false the task is skipped entirely
};

#endif // TCATASK_HPP

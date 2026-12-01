#ifndef TCAHISTOGRAM_HPP
#define TCAHISTOGRAM_HPP

// Standard C++ includes
#include <functional>
#include <memory>
#include <string>
#include <tuple>

// ROOT includes
#include <ROOT/TThreadedObject.hxx>
#include <TH1.h>
#include <TNamed.h>

// Project includes

// Type-erased base for thread-safe histograms managed by TCAHistogramManager.
//
// Histograms are *declared* while the sorting program is being set up, but the underlying
// ROOT::TThreadedObject is only *built* by TCASorter::Sort() once ROOT multithreading has been
// configured (Build()). During the event loop each TCAEvent caches the thread-local pointer of every
// histogram once (GetThreadLocal()), so filling from a task is just a pointer dereference.
class TCAHistogramBase : public TNamed
{
  public:
    TCAHistogramBase(const char* name, const char* title, const std::string& directory)
        : TNamed(name, title), fDirectory(directory)
    {
    }
    virtual ~TCAHistogramBase() = default;

    // Getters
    inline const std::string& GetDirectory() const { return fDirectory; }
    virtual bool              IsBuilt() const = 0;

    // Methods
    virtual void                 Build()          = 0; // Create the TThreadedObject
    virtual std::shared_ptr<TH1> GetThreadLocal() = 0; // Thread-local copy (call once per thread / reader)
    virtual std::shared_ptr<TH1> Merge()          = 0; // Merge all thread copies into one histogram

  protected:
    std::string fDirectory; // Directory in the output file (e.g. "clover_cross/addback"), "" = top level
};

template <typename T> class TCAHistogram : public TCAHistogramBase
{
  public:
    // The constructor arguments after `directory` are forwarded to T's constructor at Build() time,
    // e.g. TCAHistogram<TH1D>("dir", "name", "title;x;y", 100, 0, 100).
    template <typename... Args>
    explicit TCAHistogram(const std::string& directory, const char* name, const char* title, Args... args)
        : TCAHistogramBase(name, title, directory)
    {
        std::string nameStr(name), titleStr(title);
        fFactory = [nameStr, titleStr, args...]() {
            return std::make_unique<ROOT::TThreadedObject<T>>(nameStr.c_str(), titleStr.c_str(), args...);
        };
    }
    virtual ~TCAHistogram() = default;

    inline bool IsBuilt() const override { return fHistogram != nullptr; }

    void Build() override
    {
        if (!fHistogram) fHistogram = fFactory();
    }
    std::shared_ptr<TH1> GetThreadLocal() override { return fHistogram->Get(); }
    std::shared_ptr<TH1> Merge() override { return fHistogram->Merge(); }

    // Typed access (e.g. for post-processing after the sort)
    inline std::shared_ptr<T> GetTypedThreadLocal() { return fHistogram->Get(); }
    inline std::shared_ptr<T> GetTypedMerged() { return fHistogram->Merge(); }

  protected:
    std::function<std::unique_ptr<ROOT::TThreadedObject<T>>()> fFactory;   // Deferred construction
    std::unique_ptr<ROOT::TThreadedObject<T>>                  fHistogram; // Built in Build()
};

// Lightweight, typed reference to a histogram registered in a TCAHistogramManager.
// Store these (e.g. as globals or members) and pass them to TCAEvent::Fill / TCAEvent::GetHistogram.
template <typename T> class TCAHistogramHandle
{
  public:
    static constexpr size_t kInvalid = static_cast<size_t>(-1);

    TCAHistogramHandle() = default;
    explicit TCAHistogramHandle(size_t index) : fIndex(index) {}

    inline size_t GetIndex() const { return fIndex; }
    inline bool   IsValid() const { return fIndex != kInvalid; }

  private:
    size_t fIndex = kInvalid;
};

#endif // TCAHISTOGRAM_HPP

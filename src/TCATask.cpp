// Standard C++ includes
#include <cstdio>

// ROOT includes

// Project includes
#include "TCATask.hpp"

TCATask::TCATask(const char* name, TaskFunction function, EStage stage)
    : TNamed(name, name), fFunction(std::move(function)), fStage(stage)
{
}

TCATask::~TCATask()
{
}

const char* TCATask::GetStageName(EStage stage)
{
    switch (stage)
    {
        case kBuild:
            return "Build";
        case kCorrect:
            return "Correct";
        case kCompute:
            return "Compute";
        case kFilter:
            return "Filter";
        case kFill:
            return "Fill";
        default:
            return "Unknown";
    }
}

void TCATask::PrintInfo() const
{
    printf("    [%-7s] %-32s %s%s\n", GetStageName(fStage), GetName(), fEnabled ? "" : "(disabled) ",
           HasCondition() ? "(conditional)" : "");
}

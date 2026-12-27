#pragma once
#include "CoreMinimal.h"

class UWorld;

/** Optional instrumentation for the standalone game. Does not change game time. */
class FSquirrelRecording
{
public:
    bool Start(UWorld* World, const FString& Name, int32 FrameRate = 30);
    bool Finish(UWorld* World);
private:
    struct FState;
    TSharedPtr<FState, ESPMode::ThreadSafe> State;
};

#pragma once

#include "CoreMinimal.h"

class UTextureRenderTarget2D;

/** Single game-thread owner. Commands retain the immutable binding data in flight. */
class FSquirrelCoatCompute
{
public:
    FSquirrelCoatCompute() = default;
    FSquirrelCoatCompute(const FSquirrelCoatCompute&) = delete;
    FSquirrelCoatCompute& operator=(const FSquirrelCoatCompute&) = delete;
    ~FSquirrelCoatCompute();
    bool Initialize(TArray<FVector4f>&& Skin, TArray<FVector4f>&& Roots, TArray<FVector4f>&& Loose,
                    FString& Error);
    bool Animate(UTextureRenderTarget2D* Atlas, TConstArrayView<FVector4f> Motion, FString& Error);

private:
    struct FBindings;
    TSharedPtr<FBindings, ESPMode::ThreadSafe> Data;
};

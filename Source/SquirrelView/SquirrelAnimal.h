#pragma once

#include "CoreMinimal.h"

class AActor;
class UMaterialInterface;

enum class ESquirrelAcornState : uint8
{
    World,
    Held,
    Hidden
};

/**
 * Original squirrel performance and the small objects moving through the shot.
 * Frame numbers are zero based. Eye is the camera origin in UE world centimetres.
 * Subframes support the original +/- quarter frame shutter samples.
 */
class FSquirrelAnimal
{
public:
    bool Initialize(AActor& Owner, UMaterialInterface* TwoSidedVertexColor,
                    UMaterialInterface* Fur, UMaterialInterface* Leaf);
    void SetFrame(float Frame, FVector Eye);

    // Source body basis is (forward, right, up) about the eye, without gaze,
    // head shake or camera roll. Acorn returns the source-world transform.
    FTransform GetSourceBody(float Frame) const;
    FTransform GetAcorn(float Frame) const;

    // Relocate = GetSourceBody(PoseFrame).Inverse() * DesiredBody. WorldFrame
    // animates the forest's airborne objects independently of the chosen pose.
    void SetGamePose(float PoseFrame, FVector Eye, const FTransform& Relocate,
                     ESquirrelAcornState Acorn, const FTransform& AcornWorld, float WorldFrame);

private:
    struct FData;
    TSharedPtr<FData> Data;
};

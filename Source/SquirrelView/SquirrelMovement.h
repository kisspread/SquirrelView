#pragma once

#include "CoreMinimal.h"

struct FSquirrelLocomotion;

/** Squirrel-scale contact solver. All exposed positions are world centimetres.
 * The controller owns no actor or input bindings, and advances only via Step. */
class FSquirrelMovement
{
public:
    bool Initialize();
    void Reset(int32 Checkpoint = 0);
    void Step(float Dt, float ForwardAxis, float RightAxis, float YawDegrees,
              bool bSprint, bool bJumpPressed, bool bClimbHeld);
    bool Raycast(const FVector& Start, const FVector& NormalizedDirection, float MaxDistance,
                 float& HitDistance) const;
    bool RunSelfTest() const;

    FVector Eye = FVector::ZeroVector;
    FVector Feet = FVector::ZeroVector;
    FVector Velocity = FVector::ZeroVector;
    FVector Forward = FVector::ForwardVector;
    FVector Up = FVector::UpVector;
    FVector AcornCenter = FVector::ZeroVector;
    FVector NestCenter = FVector::ZeroVector;
    float Yaw = 0.f;
    float Pitch = 0.f;
    bool bGrounded = false;
    bool bClimbing = false;
    bool bInHollow = false;
    bool bOnBranch = false;
    bool bOnLog = false;
    bool bCanClimb = false;
    bool bAtJump = false;
    bool bLanded = false;
    bool bJumped = false;

private:
    TSharedPtr<FSquirrelLocomotion> State;
    void Sync();
};

#include "SquirrelMovement.h"

#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "../../Experiments/SquirrelView/Movement/RouteChecks.h"

struct FSquirrelLocomotion
{
    SquirrelContact::Scene Collision;
    TUniquePtr<SquirrelContact::Player> Player;
};

namespace SquirrelMoveBridge
{
    static FVector ToWorld(SquirrelContact::V Point)
    {
        return FVector(Point.X,Point.Y,Point.Z);
    }
    static SquirrelContact::V ToContact(const FVector& Point)
    {
        return {float(Point.X),float(Point.Y),float(Point.Z)};
    }
}

bool FSquirrelMovement::Initialize()
{
    using namespace SquirrelMoveBridge;
    const FString File=FPaths::ProjectDir()/TEXT("Experiments/SquirrelView/Movement/Collision.bin");
    TArray<uint8> Buffer;
    auto Loaded=MakeShared<FSquirrelLocomotion>();
    if (!FFileHelper::LoadFileToArray(Buffer,*File) || !Loaded->Collision.Load(Buffer.GetData(),Buffer.Num()))
    {
        UE_LOG(LogTemp,Error,TEXT("SQUIRREL_MOVEMENT_FAILED Missing or invalid contact scene %s"),*File);
        return false;
    }
    State=Loaded;
    State->Player=MakeUnique<SquirrelContact::Player>(State->Collision);
    AcornCenter=ToWorld(State->Collision.Acorn);
    NestCenter=ToWorld(State->Collision.Nest);
    Sync();
    UE_LOG(LogTemp,Display,TEXT("SQUIRREL_MOVEMENT_READY trees=%d near_triangles=%d bytes=%d"),
           int32(State->Collision.Trees.size()),int32(State->Collision.Faces.size()),Buffer.Num());
    return true;
}

void FSquirrelMovement::Sync()
{
    using namespace SquirrelMoveBridge;
    const SquirrelContact::Player& P=*State->Player;
    Eye=ToWorld(P.Eye);
    Feet=ToWorld(P.Feet);
    Velocity=ToWorld(P.Velocity);
    Forward=ToWorld(P.Forward);
    Up=ToWorld(P.Up);
    Yaw=P.Yaw;
    Pitch=P.Pitch;
    bGrounded=P.Grounded();
    bClimbing=P.Climbing();
    bInHollow=P.InHollow();
    bOnBranch=P.Branch();
    bOnLog=P.OnLog;
    bCanClimb=P.GripTarget()!=SquirrelContact::None;
    bAtJump=P.AtJump();
    bLanded=P.Landed;
    bJumped=P.Jumped;
}

void FSquirrelMovement::Reset(int32 Checkpoint)
{
    if (!State) return;
    State->Player->Reset(Checkpoint);
    Sync();
}

void FSquirrelMovement::Step(float Dt,float ForwardAxis,float RightAxis,float YawDegrees,
                             bool bSprint,bool bJumpPressed,bool bClimbHeld)
{
    if (!State || !FMath::IsFinite(Dt) || !FMath::IsFinite(ForwardAxis)
        || !FMath::IsFinite(RightAxis) || !FMath::IsFinite(YawDegrees)) return;
    State->Player->Step(Dt,{ForwardAxis,RightAxis,YawDegrees,bSprint,bJumpPressed,bClimbHeld});
    Sync();
}

bool FSquirrelMovement::Raycast(const FVector& Start,const FVector& NormalizedDirection,
                                float MaxDistance,float& HitDistance) const
{
    using namespace SquirrelMoveBridge;
    HitDistance=MaxDistance;
    if (!State || Start.ContainsNaN() || NormalizedDirection.ContainsNaN() || !FMath::IsFinite(MaxDistance)) return false;
    return State->Collision.Trace(ToContact(Start),ToContact(NormalizedDirection),HitDistance);
}

bool FSquirrelMovement::RunSelfTest() const
{
    if (!State) return false;
    for (int32 Hz : {30,60,120})
    {
        const char* Error=SquirrelContact::CheckRoutes(State->Collision,Hz);
        if (Error)
        {
            UE_LOG(LogTemp,Error,TEXT("SQUIRREL_MOVEMENT_TEST_FAILED hz=%d case=%s"),Hz,ANSI_TO_TCHAR(Error));
            return false;
        }
    }
    UE_LOG(LogTemp,Display,TEXT("SQUIRREL_MOVEMENT_TEST_OK 30/60/120 Hz, hollow, branch, leap, drop, log, pickup, climb"));
    return true;
}

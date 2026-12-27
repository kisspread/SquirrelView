#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "SquirrelMovement.h"
#include "../../Experiments/SquirrelView/Movement/WoodlandRoute.h"
#include "SquirrelPlay.generated.h"

class ASquirrelView;
class FSquirrelRecording;
class UAudioComponent;
class USoundWave;

UCLASS()
class ASquirrelHUD : public AHUD
{
    GENERATED_BODY()
public:
    virtual void DrawHUD() override;
};

struct FWoodInput
{
    float Forward=0, Right=0, Yaw=0, Pitch=0;
    bool Sprint=false, Jump=false, Climb=false, Use=false, Drop=false, Inspect=false;
    int32 Checkpoint=-1;
};

class FSquirrelPlay
{
public:
    explicit FSquirrelPlay(ASquirrelView& InOwner): Owner(InOwner) {}
    bool Initialize();
    void Enter();
    void Leave();
    void Tick(float Seconds,APlayerController& PC);
    void Draw(ASquirrelHUD& HUD,float Width,float Height) const;
    void Finish();

private:
    enum class ECarry : uint8 { Ground, Reach, Paws, Stow, Mouth, Lift, Release, Dropped, Stored };
    ASquirrelView& Owner;
    FSquirrelMovement Move;
    FWoodInput Input;
    FWoodlandRoute Route;
    TMap<FName,TStrongObjectPtr<USoundWave>> Sounds;
    TWeakObjectPtr<UAudioComponent> Woods, Breeze;
    TSharedPtr<FSquirrelRecording> Record;
    FString RecordName, RunName;
    FTransform Nut, RestNut, PlacedNut, ReachStart;
    FVector DropVelocity=FVector::ZeroVector, ReachSeed=FVector::ZeroVector;
    FQuat Look=FQuat::Identity, Body=FQuat::Identity;
    FVector Origin=FVector::ZeroVector;
    double StartTime=0, LastTick=0;
    float SimTime=0, Elapsed=0, Duration=0, StateTime=0, JumpTime=0, Landing=0;
    float Pitch=0,Yaw=0, StepPhase=0, Distance=0, Speed=0, Sway=0;
    float Focus=50, FStop=28, Bias=0, NextChirp=4, Blink=4, Help=9, StoredMessage=0;
    float SmoothRate=0, FrameMs=0, GpuMs=0, GripHeight=0;
    int32 Foot=0, Checkpoint=1, SubStep=0, Samples=0, RecordRate=30;
    float TreeLook=0, TreeTilt=0, ContactFrame=389.f;
    bool bShowStats=false,bShowUI=true,bStarted=false,bExercise=false,bMeasure=false,bGuide=false;
    bool bVisibleSeed=false,bCanTake=false,bCanStore=false,bCanDrop=false;
    bool bJumpTest=false,bGrabTest=false,bStashTest=false,bClimbed=false;
    ECarry Carry=ECarry::Ground;
    TArray<float> Milliseconds;
    FString Table;
    void ResetAt(int32 Id);
    void Controls(APlayerController& PC,float Dt);
    void Exercise(float Dt);
    void Frame(float Dt);
    void State(ECarry Next);
    void UpdateNut(float Dt,const FVector& Eye,const FQuat& Base);
    void Play(const FString& Name,float Gain=1.f,float Rate=1.f);
    void StartLoops();
    void TrackTiming(float Dt);
    void PublishStats();
};

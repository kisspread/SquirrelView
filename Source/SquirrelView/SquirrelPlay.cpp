#include "SquirrelPlay.h"
#include "SquirrelAnimal.h"
#include "SquirrelRecording.h"
#include "SquirrelView.h"
#include "Components/AudioComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Font.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundAttenuation.h"
#include "DynamicRHI.h"

namespace Woodland
{
    static float Smooth(float T)
    {
        T=FMath::Clamp(T,0.f,1.f);
        return T*T*(3.f-2.f*T);
    }
    static float Rate(float Speed,float Dt) { return 1.f-FMath::Exp(-Speed*Dt); }
    static FString Numbered(const FString& Group,int32 I)
    {
        return FString::Printf(TEXT("%s_%02d"),*Group,I+1);
    }
    static FTransform BodyAt(FVector Eye,FQuat Facing)
    {
        return FTransform(Facing,Eye,FVector::OneVector);
    }
}

bool FSquirrelPlay::Initialize()
{
    const TCHAR* Args=FCommandLine::Get();
    bExercise=FParse::Param(Args,TEXT("WoodlandExercise"));
    bMeasure=bExercise || FParse::Param(Args,TEXT("WoodlandBenchmark"));
    bShowStats=FParse::Param(Args,TEXT("WoodlandStats"));
    bShowUI=!FParse::Param(Args,TEXT("WoodlandClean"));
    FParse::Value(Args,TEXT("WoodlandRecord="),RecordName);
    FParse::Value(Args,TEXT("WoodlandRecordFPS="),RecordRate);
    RecordRate=RecordRate==60 ? 60 : 30;
    FParse::Value(Args,TEXT("WoodlandTime="),Duration);
    if (bMeasure && Duration<=0) Duration=36.f;
    if (!RecordName.IsEmpty() && Duration<=0) Duration=30;
    bMeasure|=Duration>0;
    RunName=RecordName.IsEmpty()?TEXT("Benchmark"):RecordName;
    FParse::Value(Args,TEXT("WoodlandReport="),RunName);
    if (RunName!=FPaths::MakeValidFileName(RunName) || RunName.Contains(TEXT(".."))) return false;
    if (!Move.Initialize()) return false;
    if (FParse::Param(Args,TEXT("WoodlandTest")) && !Move.RunSelfTest()) return false;

    auto Add=[this](const FString& Label)
    {
        const auto Path=FString::Printf(TEXT("/Game/Experiments/SquirrelView/Audio/SW_%s.SW_%s"),*Label,*Label);
        if (USoundWave* Sound=LoadObject<USoundWave>(nullptr,*Path))
            Sounds.Add(FName(*Label),TStrongObjectPtr<USoundWave>(Sound));
    };
    for (const TCHAR* Key : {TEXT("Woodland"),TEXT("Rush"),TEXT("Jump"),TEXT("Land"),TEXT("Pickup"),TEXT("Store")})
        Add(Key);
    for (const TCHAR* Group : {TEXT("Leaf"),TEXT("Branch"),TEXT("Climb"),TEXT("Bird")})
        for (int32 I=0; I<(FCString::Strcmp(Group,TEXT("Bird"))==0 ? 4 : 3); ++I)
            Add(Woodland::Numbered(Group,I));
    RestNut=Owner.Animal->GetAcorn(0);
    PlacedNut=Owner.Animal->GetAcorn(850);
    Nut=RestNut;
    Checkpoint=Owner.SpawnPoint;
    FParse::Value(Args,TEXT("WoodlandSpawn="),Checkpoint);
    Checkpoint=bExercise ? 0 : FMath::Clamp(Checkpoint,0,6);
    UE_LOG(LogTemp,Display,TEXT("WOODLAND_INIT sounds=%d nut=%s nest=%s"),Sounds.Num(),*RestNut.GetLocation().ToString(),*PlacedNut.GetLocation().ToString());
    return Sounds.Num()==19;
}

void FSquirrelPlay::Play(const FString& Name,float Gain,float Rate)
{
    const auto* Sound=Sounds.Find(FName(*Name));
    if (Sound && Sound->IsValid())
        UGameplayStatics::PlaySound2D(&Owner,Sound->Get(),Gain,Rate);
}

void FSquirrelPlay::StartLoops()
{
    auto Loop=[this](const TCHAR* Label, float Volume)
    {
        return UGameplayStatics::SpawnSound2D(&Owner,Sounds.FindChecked(FName(Label)).Get(),Volume,1.f,0.f,nullptr,false,true);
    };
    Woods=Loop(TEXT("Woodland"),.87f);
    Breeze=Loop(TEXT("Rush"),.005f);
}

void FSquirrelPlay::Enter()
{
    if (auto* P=Owner.GetWorld()->GetFirstPlayerController())
    {
        P->bShowMouseCursor=false;
        P->SetInputMode(FInputModeGameOnly());
        // Keep the development build's view-mode shortcuts off our help and stats keys.
        // bDisabled is transient and belongs only to this player's input object.
        if (UPlayerInput* Keys=P->PlayerInput)
        {
            for (FKeyBind& Bind : Keys->DebugExecBindings)
            {
                if (Bind.Control || Bind.Alt || Bind.Cmd || Bind.Shift) continue;
                if ((Bind.Key==EKeys::F1 && Bind.Command.Equals(TEXT("viewmode wireframe"),ESearchCase::IgnoreCase)) ||
                    (Bind.Key==EKeys::F3 && Bind.Command.Equals(TEXT("viewmode lit"),ESearchCase::IgnoreCase)))
                    Bind.bDisabled=true;
            }
        }
    }
    StartLoops();
    if (!bStarted) ResetAt(Checkpoint);
    else LastTick=FPlatformTime::Seconds();
    Help=bMeasure?0.f:9.f;
    Frame(0);
    UE_LOG(LogTemp,Display,TEXT("WOODLAND_CONTROL playable=1"));
}

void FSquirrelPlay::Leave()
{
    if (Woods.IsValid()) Woods->Stop();
    if (Breeze.IsValid()) Breeze->Stop();
    if (Carry==ECarry::Reach) State(StateTime>=.434f ? ECarry::Mouth : ECarry::Ground);
    if (Carry==ECarry::Paws || Carry==ECarry::Lift || Carry==ECarry::Stow)
        State(ECarry::Mouth);
}

void FSquirrelPlay::ResetAt(int32 Id)
{
    Checkpoint=FMath::Clamp(Id,0,6);
    Move.Reset(Checkpoint);
    Yaw=Move.Yaw;
    Pitch=Move.Pitch;
    Look=FRotator(Pitch,Yaw,0).Quaternion();
    Body=FRotationMatrix::MakeFromXZ(Move.Forward,Move.Up).ToQuat();
    Origin=Move.Eye;
    StepPhase=Speed=Sway=GripHeight=TreeLook=TreeTilt=0;
    Distance=0;
    Landing=0;
    JumpTime=0;
    ContactFrame=389.f;
    if (Carry==ECarry::Reach) State(StateTime<.44f ? ECarry::Ground : ECarry::Mouth);
    if (Carry==ECarry::Paws || Carry==ECarry::Lift || Carry==ECarry::Stow)
        State(ECarry::Mouth);
    Bias=Move.bInHollow?2.45f:.38f;
    Focus=Move.bInHollow?23.f:(Checkpoint==5 ? 13.8f : 125.f);
    FStop=Move.bInHollow?27.f:37.f;
    if (auto* P=Owner.GetWorld()->GetFirstPlayerController())
        if (P->PlayerCameraManager) P->PlayerCameraManager->SetGameCameraCutThisFrame();
    UE_LOG(LogTemp,Display,TEXT("WOODLAND_POINT %d eye=%s yaw=%.1f pitch=%.1f"),Id,*Move.Eye.ToString(),Yaw,Pitch);
}

void FSquirrelPlay::Controls(APlayerController& PC,float Dt)
{
    auto Just=[&](const FKey& K){return PC.WasInputKeyJustPressed(K);};
    auto Down=[&](const FKey& K){return PC.IsInputKeyDown(K);};
    Input={};
    Input.Forward=float(Down(EKeys::W))-float(Down(EKeys::S));
    Input.Right=float(Down(EKeys::D))-float(Down(EKeys::A));
    Input.Sprint=Down(EKeys::LeftShift) || Down(EKeys::RightShift);
    Input.Climb=Down(EKeys::C) || Down(EKeys::LeftControl);
    Input.Jump=Just(EKeys::SpaceBar);
    Input.Use=Just(EKeys::E) || Just(EKeys::LeftMouseButton);
    Input.Drop=Just(EKeys::Q);
    Input.Inspect=Down(EKeys::RightMouseButton);
    PC.GetInputMouseDelta(Input.Yaw,Input.Pitch);
    Input.Yaw*=Owner.MouseGain;
    Input.Pitch*=Owner.MouseGain;
    Input.Yaw+=(float(Down(EKeys::Right))-float(Down(EKeys::Left)))*110.f*Dt;
    Input.Pitch+=(float(Down(EKeys::Up))-float(Down(EKeys::Down)))*85.f*Dt;
    if (Just(EKeys::F1))
    {
        Help=bShowUI && Help>0 ? 0 : 3600.f;
        bShowUI=true;
    }
    if (Just(EKeys::F3))
    {
        bShowStats=!bShowUI || !bShowStats;
        bShowUI=true;
    }
    if (Just(EKeys::H)) bShowUI=!bShowUI;
    if (Just(EKeys::G))
    {
        bGuide=!bShowUI || !bGuide;
        bShowUI=true;
    }
    if (Just(EKeys::R))
    {
        Nut=RestNut;
        State(ECarry::Ground);
        Input.Checkpoint=Owner.SpawnPoint;
        StoredMessage=0;
    }
    const FKey Keys[]={ EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four,EKeys::Five,EKeys::Six,EKeys::Seven };
    for (int32 I=0;I<7;++I)
        if (Just(Keys[I])) Input.Checkpoint=I;
    if (Just(EKeys::Escape) && Owner.GetWorld()->WorldType==EWorldType::Game)
    {
        Finish();
        FPlatformMisc::RequestExit(false);
    }
}

void FSquirrelPlay::Exercise(float Dt)
{
    const int32 Old=Route.Stage;
    Route.Tick(Dt,Move,Yaw,Pitch,bCanTake,bCanStore,bGrabTest,bStashTest,Input);
    if (Old!=Route.Stage)
    {
        UE_LOG(LogTemp,Display,TEXT("WOODLAND_ROUTE %d at %.3f eye=%s"),Route.Stage,Elapsed,*Move.Eye.ToString());
    }
}

void FSquirrelPlay::State(ECarry Next)
{
    Carry=Next;
    StateTime=0;
    UE_LOG(LogTemp,Display,TEXT("WOODLAND_ACTION %d at %.3fs"),int32(Next),Elapsed);
}


void FSquirrelPlay::UpdateNut(float Dt,const FVector& Eye,const FQuat& Base)
{
    StateTime+=Dt;
    const FVector Delta=Nut.GetLocation()-Eye;
    const double Cos=(Delta.GetSafeNormal()|Look.GetForwardVector());
    bVisibleSeed=(Carry==ECarry::Ground || Carry==ECarry::Stored) && Cos>.52;
    bCanTake=Carry==ECarry::Ground && Move.bGrounded && !Move.bClimbing && Cos>.42 && Delta.Size()<24.;
    bCanStore=(Carry==ECarry::Paws || Carry==ECarry::Mouth) && Move.bInHollow && (Move.Eye-PlacedNut.GetLocation()).Size()<39.;
    bCanDrop=Carry==ECarry::Paws || Carry==ECarry::Mouth;
    if (Input.Use && bCanTake)
    {
        ReachSeed=Nut.GetLocation();
        ReachStart=FTransform(Look,Eye);
        State(ECarry::Reach);
    }
    else if (Input.Use && bCanStore)
    {
        if (Carry==ECarry::Mouth)
            Nut=FTransform(Base,Eye+Base.RotateVector(FVector(4.,0.,-2.)));
        ReachStart=Nut;
        State(ECarry::Release);
    }
    else if (Input.Drop && bCanDrop)
    {
        if (Carry==ECarry::Mouth) Nut=FTransform(Base,Eye+Base.RotateVector(FVector(4,0,-2)));
        DropVelocity=Move.Velocity*.28+Look.GetForwardVector()*37.+FVector::UpVector*19.;
        State(ECarry::Dropped);
        Play(TEXT("Leaf_01"),.5f);
    }
    else if (Input.Use && Carry==ECarry::Mouth) State(ECarry::Lift);
    else if (Input.Use && Carry==ECarry::Paws) State(ECarry::Stow);

    if (Carry==ECarry::Dropped)
    {
        float Remain=Dt;
        while (Remain>0.f)
        {
            const float Slice=FMath::Min(Remain,1.f/120.f);
            Remain-=Slice;
            const FVector P=Nut.GetLocation();
            DropVelocity.Z-=980.*Slice;
            const FVector V=DropVelocity*Slice;
            float Dist=0;
            if (Move.Raycast(P,V.GetSafeNormal(),V.Size()+1.08,Dist) || StateTime>2.5f)
            {
                Nut.SetLocation(P+V.GetSafeNormal()*FMath::Max(0.f,Dist-1.08f));
                Nut.SetRotation(RestNut.GetRotation());
                State(ECarry::Ground);
                Play(TEXT("Leaf_02"),.64f,.83f);
                break;
            }
            Nut.SetLocation(P+V);
            Nut.SetRotation(FQuat(FVector::RightVector,5.*Slice)*Nut.GetRotation());
        }
    }
    if (Carry==ECarry::Release)
    {
        const float U=Woodland::Smooth(StateTime/.51f);
        Nut.Blend(ReachStart,PlacedNut,U);
        Nut.AddToTranslation(FVector::UpVector*(3.8f*U*(1-U)));
        if (StateTime>=.51f)
        {
            State(ECarry::Stored);
            Nut=PlacedNut;
            Play(TEXT("Store"));
            bStashTest=true;
            StoredMessage=3.5f;
        }
    }
    if (Carry==ECarry::Reach && StateTime>=13.f/30 && StateTime-Dt<13.f/30)
    {
        bGrabTest=true;
        Play(TEXT("Pickup"));
    }
    if (Carry==ECarry::Reach && StateTime>=1.2f) State(ECarry::Paws);
    if (Carry==ECarry::Stow && StateTime>.43f) State(ECarry::Mouth);
    if (Carry==ECarry::Lift && StateTime>.43f) State(ECarry::Paws);
    if (Carry==ECarry::Paws && StateTime>.12f && (Speed>18.f || Move.bClimbing || !Move.bGrounded))
        State(ECarry::Stow);
}

void FSquirrelPlay::Frame(float Dt)
{
    using namespace Woodland;
    const auto Pet=Owner.Animal;
    const bool Busy=Carry==ECarry::Reach || Carry==ECarry::Release;
    const bool ClimbingBefore=Move.bClimbing;
    const FVector OldFeet=Move.Feet;
    if (!Busy)
    {
        Yaw=FRotator::NormalizeAxis(Yaw+Input.Yaw);
        Pitch=FMath::Clamp(Pitch+Input.Pitch,-82.f,83.f);
    }
    if (Dt>0)
        Move.Step(Dt,Busy?0:Input.Forward,Busy?0:Input.Right,Yaw,Input.Sprint,!Busy&&Input.Jump,Input.Climb);
    if (Move.bClimbing && !ClimbingBefore)
    {
        TreeLook=TreeTilt=0;
    }
    if (Move.bClimbing && !bExercise)
    {
        TreeLook=FMath::Clamp(TreeLook+Input.Yaw,-70.f,70.f);
        TreeTilt=FMath::Clamp(TreeTilt+Input.Pitch,-35.f,58.f);
    }
    if (ClimbingBefore && !Move.bClimbing)
    {
        Yaw=Move.Yaw;
        Pitch=Move.bInHollow?-12.f:-22.f;
    }
    if (Move.bJumped)
    {
        bJumpTest=true;
        Play(TEXT("Jump"));
        JumpTime=0;
        UE_LOG(LogTemp,Display,TEXT("WOODLAND_JUMP %.2f at %s"),Elapsed,*Move.Feet.ToString());
    }
    if (Move.bLanded)
    {
        Landing=1;
        if (Move.bOnBranch && Move.Feet.X>600) ContactFrame=364.f;
        Play(TEXT("Land"),.80f);
        UE_LOG(LogTemp,Display,TEXT("WOODLAND_LAND %.2f at %s"),Elapsed,*Move.Feet.ToString());
    }
    if (Move.bClimbing) bClimbed=true;
    const bool Descending=Move.bClimbing && (Move.Forward.Z<0 || Input.Forward<0);
    Landing=FMath::Max(0.f,Landing-Dt*5.f);
    SimTime+=Dt;
    StoredMessage=FMath::Max(0.f,StoredMessage-Dt);
    const float GroundSpeed=Move.bClimbing?Move.Velocity.Size():Move.Velocity.Size2D();
    Speed=FMath::Lerp(Speed,GroundSpeed,Rate(16,Dt));
    const float Blend=FMath::Clamp(Speed/195.f,0.f,1.f);
    Sway=FMath::Lerp(Sway,Input.Right,Rate(9,Dt));
    if (Move.bClimbing || Move.bGrounded)
    {
        const float StepDistance=(Move.Feet-OldFeet).Size();
        const float Stride=Move.bClimbing?(Descending?52.5f:68.f):FMath::Lerp(18.f,40.f,Blend);
        const float StepLength=Stride*(Move.bClimbing?.25f:.60f);
        Distance+=FMath::Min(StepDistance,32.f);
        StepPhase=FMath::Fmod(StepPhase+FMath::Min(StepDistance/Stride,.45f),1.f);
        if (Distance>StepLength && GroundSpeed>9.f)
        {
            Distance=FMath::Fmod(Distance,StepLength);
            ++Foot;
            const TCHAR* Kind=Move.bClimbing?TEXT("Climb"):(Move.bOnBranch||Move.bOnLog||Move.bInHollow?TEXT("Branch"):TEXT("Leaf"));
            Play(Numbered(Kind,Foot%3),.36f+Blend*.54f,1.f+.065f*FMath::Sin(Foot*1.606f));
        }
    }
    if (Breeze.IsValid()) Breeze->SetVolumeMultiplier(.004f+.56f*Blend*Blend);
    if (SimTime>=NextChirp)
    {
        NextChirp=SimTime+4.2f+1.4f*FMath::Sin(SimTime*4.8f);
        const auto* Bird=Sounds.Find(FName(*Numbered(TEXT("Bird"),int32(SimTime)%4)));
        if (Bird && Bird->IsValid())
        {
            const FVector P=Move.Eye+FVector(317*FMath::Cos(SimTime),276*FMath::Sin(SimTime),125.);
            auto* Sound=UGameplayStatics::CreateSound2D(&Owner,Bird->Get(),.58f,1.f,0.f,nullptr,false,true);
            if (Sound)
            {
                Sound->bAllowSpatialization=true;
                Sound->bOverrideAttenuation=true;
                Sound->AttenuationOverrides.bSpatialize=true;
                Sound->AttenuationOverrides.AttenuationShapeExtents=FVector(390.f);
                Sound->AttenuationOverrides.FalloffDistance=950.f;
                Sound->SetWorldLocation(P);
                Sound->Play();
            }
        }
    }

    const float Bob=FMath::Sin((Move.bClimbing ? 4.f:2.f)*PI*StepPhase);
    const float Breath=FMath::Sin(SimTime*4.5f);
    const float Nod=Move.bGrounded?Blend*.58f*Bob:0;
    ContactFrame=FMath::Min(389.f,ContactFrame+30.f*Dt);
    const FVector Bend=Move.bOnBranch && Move.Feet.X>600 ? Owner.BranchOffset(ContactFrame,Move.Feet):FVector::ZeroVector;
    const FVector Eye=Move.Eye+Bend+Move.Up*(.073f*Breath+Nod-.84f*FMath::Sin(Landing*PI));
    const FQuat Support=FRotationMatrix::MakeFromXZ(Move.Forward,Move.Up).ToQuat();
    Body=FQuat::Slerp(Body,Support,Rate(Move.bClimbing?22:35,Dt));
    const float Tilt=FMath::Clamp(Sway*Blend*3.0f,-4.f,4.f);
    const float Angle=Pitch+.13f*Breath+.62f*Bob*Blend;
    const FQuat Desired=Move.bClimbing?Support*FRotator(-18.f+(bExercise?.18f*Pitch:TreeTilt),TreeLook,Tilt).Quaternion():
        FRotator(Angle,Yaw,Tilt).Quaternion();
    Look=FQuat::Slerp(Look,Desired,Rate(Move.bClimbing?14:43,Dt));
    UpdateNut(Dt,Eye,Body);

    float Pose=247.f+2.1f*FMath::Sin(SimTime*.83f);
    if (Move.bClimbing) Pose=Descending?396.f+9.99f*StepPhase:786.f+12.99f*StepPhase;
    else if (!Move.bGrounded)
    {
        JumpTime+=Dt;
        Pose=FMath::Lerp(295.f,340.f,Smooth(JumpTime/.52f));
    }
    else if (GroundSpeed>4) Pose=144.f+6.99f*StepPhase;
    else if (Move.bInHollow) Pose=520.f+2.f*Breath;
    const bool Raise=Carry==ECarry::Paws || Carry==ECarry::Lift;
    const float Lift=Carry==ECarry::Reach ? Smooth((StateTime-.48f)/.63f) : (Raise?1.f:0.f);
    GripHeight=FMath::Lerp(GripHeight,Lift*4.f,Rate(14,Dt));
    FVector EyeActual=Eye+Move.Up*GripHeight;
    FQuat Face=Look;
    FVector HandOrigin=EyeActual;
    FQuat Hands=Body;
    ESquirrelAcornState State3D=ESquirrelAcornState::World;
    if (Carry==ECarry::Reach)
    {
        Pose=FMath::Min(584.f,548.f+StateTime*30.f);
        const float K=Smooth(StateTime/.405f);
        const float U=Smooth((StateTime-.46f)/.64f);
        const FVector Original=ReachStart.GetLocation();
        const FVector Seed=ReachSeed;
        const FQuat Aim=FRotator(0,(Seed-Original).Rotation().Yaw,0).Quaternion();
        const auto Src=Pet->GetSourceBody(561.f);
        const FVector Grip=Src.InverseTransformPosition(Pet->GetAcorn(561.f).GetLocation());
        const FVector Aligned=Seed-Aim.RotateVector(Grip);
        EyeActual=FMath::Lerp(FMath::Lerp(Original,Aligned,K),EyeActual,U);
        Hands=FQuat::Slerp(Body,Aim,K);
        HandOrigin=EyeActual;
        const FQuat CloseView=FRotator(-19.f,Aim.Rotator().Yaw,0.f).Quaternion();
        Face=FQuat::Slerp(ReachStart.GetRotation(),FQuat::Slerp((Seed-Aligned).Rotation().Quaternion(),CloseView,U),K);
        if (Pose>=561.f)
        {
            State3D=ESquirrelAcornState::Held;
            Pitch=Face.Rotator().Pitch;
            Yaw=Face.Rotator().Yaw;
            Look=Face;
        }
    }
    else if (Raise || Carry==ECarry::Stow)
    {
        const float U=Smooth(StateTime/.43f);
        Pose=Carry==ECarry::Stow?FMath::Lerp(620.f,649.f,U):
            (Carry==ECarry::Lift?FMath::Lerp(629.f,594.f,U):596.f+12.f*FMath::Sin(1.75f*StateTime-1.57f));
        Hands=Face*FRotator(17.f,0,0).Quaternion();
        State3D=ESquirrelAcornState::Held;
    }
    else if (Carry==ECarry::Mouth)
        State3D=ESquirrelAcornState::Hidden;
    else if (Carry==ECarry::Release)
    {
        // Keep the fingers registered to the moving acorn throughout release.
        Pose=FMath::Lerp(826.f,846.f,Smooth(StateTime/.51f));
        Face=FQuat::Slerp(Face,(PlacedNut.GetLocation()-EyeActual).Rotation().Quaternion(),Smooth(StateTime/.3f));
        const FVector Local=Pet->GetSourceBody(Pose).InverseTransformPosition(Pet->GetAcorn(Pose).GetLocation());
        const FVector DesiredNut=(Nut.GetLocation()-EyeActual).GetSafeNormal();
        Hands=FQuat::FindBetweenNormals(Body.RotateVector(Local.GetSafeNormal()),DesiredNut)*Body;
        HandOrigin=Nut.GetLocation()-Hands.RotateVector(Local);
        Pitch=Face.Rotator().Pitch;
        Yaw=Face.Rotator().Yaw;
        Look=Face;
    }
    else if (Move.bGrounded && !Move.bClimbing)
    {
        // Match wrist height to the surface in front of the animal. Claws
        // stay close to the contact plane while the eyes breathe independently.
        float Dist=0;
        const FVector Lead=Body.RotateVector(FVector(6,0,0));
        if (Move.Raycast(EyeActual+Lead+Move.Up*3.,-Move.Up,18.f,Dist))
            HandOrigin+=Move.Up*FMath::Clamp(3.f+6.6f-Dist,-1.55f,1.35f);
    }
    const FTransform Delta=Pet->GetSourceBody(Pose).Inverse()*BodyAt(HandOrigin,Hands);
    if (State3D==ESquirrelAcornState::Held)
        Nut=Pet->GetAcorn(Pose)*Delta;
    Origin=EyeActual;

    float Hit=0;
    const bool HasHit=Move.Raycast(EyeActual,Face.GetForwardVector(),1000.f,Hit);
    float Target=HasHit?FMath::Clamp(Hit,7.8f,800.f):560.f;
    if (!Input.Inspect && !Move.bInHollow) Target=FMath::Max(26.f,Target);
    if (Move.bClimbing) Target=16.f;
    if ((bVisibleSeed && FVector::Dist(EyeActual,Nut.GetLocation())<42.) || State3D==ESquirrelAcornState::Held || Carry==ECarry::Release)
    {
        // The nut is ~0.84 cm in radius, the cup ~1.05. Focus on the visible
        // shell, using camera-axis depth, not the hidden centre of the seed.
        const float AxisDepth=float((Nut.GetLocation()-EyeActual)|Face.GetForwardVector());
        Target=FMath::Clamp(AxisDepth-.74f,5.3f,42.f);
    }
    Focus=1.f/FMath::Lerp(1.f/Focus,1.f/Target,Rate(Input.Inspect || Raise ? 14.f:8.f,Dt));
    FStop=FMath::Lerp(FStop,Move.bClimbing?56.f:(Raise?32.f:(Input.Inspect?20.f:36.f+Blend*17.f)),Rate(7.f,Dt));
    const float Elevation=Face.GetForwardVector().Z;
    const float Ambient=FMath::Lerp(.71f,.36f,Smooth((Move.Eye.Z-12)/480.f));
    const float OpenBias=Ambient-.53f*Smooth((Elevation-.08f)/.75f);
    const float Adapt=Move.bInHollow ? 2.4f : (Raise?.65f:OpenBias+(Descending?.4f:0.f));
    Bias=FMath::Lerp(Bias,Adapt,Rate(5.f,Dt));
    float Lid=0;
    if (SimTime>Blink)
    {
        const float E=SimTime-Blink;
        if (E<.099f) Lid=.83f*FMath::Square(FMath::Sin(PI*E/.099f));
        else Blink=SimTime+5.9f+FMath::Sin(SimTime*2.13f);
    }
    const float WorldFrame=FMath::Fmod(110.f+30.f*SimTime,899.f);
    if (SubStep!=int32(SimTime*30.f) || ContactFrame<389.f)
    {
        SubStep=int32(SimTime*30.f);
        Owner.UpdateForest(WorldFrame,ContactFrame,Carry==ECarry::Reach && StateTime>.23f && StateTime<.6f);
    }
    Pet->SetGamePose(Pose,EyeActual,Delta,State3D,Nut,WorldFrame);
    Owner.SetLiveEye(EyeActual,Face,Focus,FStop,Bias,Lid,Move.bInHollow);
    if (Move.bClimbing) Owner.Eye->PostProcessSettings.MotionBlurAmount=.10f;
}

void FSquirrelPlay::TrackTiming(float Dt)
{
    const double Now=FPlatformTime::Seconds();
    if (!bStarted)
    {
        bStarted=true;
        StartTime=LastTick=Now;
        if (!RecordName.IsEmpty())
        {
            Record=MakeShared<FSquirrelRecording>();
            if (!Record->Start(Owner.GetWorld(),RecordName,RecordRate))
                UE_LOG(LogTemp,Error,TEXT("WOODLAND_RECORDER_FAILED %s"),*RecordName);
        }
        return;
    }
    const double Wall=Now-LastTick;
    LastTick=Now;
    Elapsed=Now-StartTime;
    FrameMs=1000.*Wall;
    GpuMs=FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles());
    SmoothRate=FMath::Lerp(SmoothRate,float(1./FMath::Max(.001,Wall)),Woodland::Rate(3.5f,Dt));
    ++Samples;
    if (bMeasure)
    {
        Milliseconds.Add(FrameMs);
        Table+=FString::Printf(TEXT("%.5f,%.4f,%.4f,%.3f,%.3f,%.3f,%.2f,%.2f,%.2f,%d,%d,%d,%d,%d,%d,%d,%.2f\n"),
            Elapsed,FrameMs,GpuMs,Origin.X,Origin.Y,Origin.Z,Pitch,Yaw,Speed,int32(Move.bGrounded),int32(Move.bClimbing),
            int32(Move.bInHollow),int32(Move.bOnBranch),int32(Carry),int32(Input.Jump),int32(Input.Use),Focus);
    }
}

void FSquirrelPlay::PublishStats()
{
    if (!bMeasure || Milliseconds.Num()<2) return;
    bMeasure=false;
    const FString Dir=FPaths::ProjectSavedDir()/TEXT("Experiments/SquirrelView/Gameplay");
    IFileManager::Get().MakeDirectory(*Dir,true);
    const FString File=Dir/(RunName+TEXT(".csv"));
    const FString Header=TEXT("sec,present_ms,gpu_ms,x_cm,y_cm,z_cm,pitch,yaw,speed_cm_s,grounded,climbing,in_hollow,on_branch,carry,jump,use,focus_cm\n");
    FFileHelper::SaveStringToFile(Header+Table,*File,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    Milliseconds.Sort();
    const int32 Total=Milliseconds.Num();
    const int32 Low=FMath::Max(1,Total/100);
    float Longest=0;
    for (int32 I=0;I<Low;++I) Longest+=Milliseconds[Total-1-I];
    UE_LOG(LogTemp,Display,TEXT("WOODLAND_STATS %s duration=%.3f frames=%d fps=%.2f slowest1=%.2f p50=%.2f p95=%.2f p99=%.2f ms"),
        *RunName,Elapsed,Samples,Samples/FMath::Max(.001f,Elapsed),1000*Low/Longest,Milliseconds[Total/2],
        Milliseconds[FMath::FloorToInt(.95f*Total)],Milliseconds[FMath::FloorToInt(.99f*Total)]);
    UE_LOG(LogTemp,Display,TEXT("WOODLAND_TEST jump=%d pickup=%d climbed=%d stored=%d"),bJumpTest,bGrabTest,bClimbed,bStashTest);
}

void FSquirrelPlay::Tick(float Seconds,APlayerController& PC)
{
    const float Dt=FMath::Clamp(Seconds,.0001f,.10f);
    TrackTiming(Dt);
    if (bExercise) Exercise(Dt); else Controls(PC,Dt);
    if (Input.Checkpoint>=0) ResetAt(Input.Checkpoint);
    Help=FMath::Max(0.f,Help-Dt);
    Frame(Dt);
    if (Duration>0 && Elapsed>=Duration)
    {
        PublishStats();
        const bool Captured=!Record || Record->Finish(Owner.GetWorld());
        const bool Ok=Captured && (!bExercise || (bJumpTest && bGrabTest && bClimbed && bStashTest && Route.Done()));
        Record.Reset();
        Owner.Finish(Ok);
    }
}

void FSquirrelPlay::Finish()
{
    PublishStats();
    if (Record) Record->Finish(Owner.GetWorld());
    Record.Reset();
    Leave();
}

void ASquirrelHUD::DrawHUD()
{
    Super::DrawHUD();
    if (!Canvas || !PlayerOwner) return;
    auto* Director=Cast<ASquirrelView>(PlayerOwner->GetViewTarget());
    if (Director && Director->bLive && Director->Play)
        Director->Play->Draw(*this,float(Canvas->SizeX),float(Canvas->SizeY));
}

void FSquirrelPlay::Draw(ASquirrelHUD& HUD,float W,float H) const
{
    if (!bShowUI || !GEngine) return;
    const float Unit=FMath::Clamp(FMath::Min(W/1600.f,H/900.f),.65f,2.2f);
    const auto Gold=FLinearColor(.97f,.80f,.43f);
    const auto Ivory=FLinearColor(1,.989f,.93f);
    const auto Ink=FLinearColor(.009f,.017f,.012f,.78f);
    auto Text=[&](const FString& S,float X,float Y,FLinearColor Color,float Scale=1)
    {
        HUD.DrawText(S,Color,X,Y,GEngine->GetMediumFont(),Scale*Unit);
    };
    auto Panel=[&](float X,float Y,float Width,float Height)
    {
        HUD.DrawRect(Ink,X,Y,Width*Unit,Height*Unit);
        HUD.DrawRect(Gold,X,Y,2.f*Unit,Height*Unit);
    };
    if (bShowStats)
    {
        Panel(24*Unit,22*Unit,330,66);
        Text(FString::Printf(TEXT("%3.0f FPS     %.1f ms     GPU %.1f ms"),SmoothRate,FrameMs,GpuMs),37*Unit,30*Unit,Ivory,1.10f);
        Text(FString::Printf(TEXT("UE 5.8    |    %.2f m/s    |    FOCUS %.0f cm"),Speed*.01f,Focus),37*Unit,58*Unit,Gold,.91f);
    }
    const bool HasNut=Carry==ECarry::Mouth || Carry==ECarry::Paws || Carry==ECarry::Lift || Carry==ECarry::Stow;
    if (bGuide)
    {
        FVector Target=HasNut ? PlacedNut.GetLocation() : Nut.GetLocation();
        FString Goal=HasNut?TEXT("树洞"):TEXT("橡子");
        if (HasNut && !Move.bInHollow) { Goal=TEXT("回家树"); Target=FVector(34,0,Move.Feet.Z); }
        else if (!HasNut && Move.bInHollow) { Goal=TEXT("出洞"); Target=FVector(64,-1,657); }
        else if (!HasNut && Move.bOnBranch && Move.Eye.X<600) { Goal=TEXT("起跳枝端"); Target=FVector(460,8,676); }
        else if (!HasNut && Move.bOnBranch) { Goal=TEXT("下树"); Target=FVector(1005,0,648); }
        const FVector D=Target-Origin;
        const float Bearing=FMath::FindDeltaAngleDegrees(Yaw,float(D.Rotation().Yaw));
        const FString Arrow=FMath::Abs(Bearing)<11?TEXT("↑"):(Bearing>0 ? TEXT("→"):TEXT("←"));
        FString Info=FString::Printf(TEXT("%s   %s   %.2f m"),*Arrow,*Goal,D.Size()*.01);
        if (Move.bClimbing) Info=HasNut?TEXT("W   往上爬"):TEXT("S   往下爬");
        if (Carry==ECarry::Stored) Info=TEXT("已归巢     R  重新开始");
        Panel(W*.5f-100*Unit,22*Unit,200,42);
        Text(Info,W*.5f-83*Unit,33*Unit,Gold,1.02f);
    }
    if (StoredMessage>0.f || (HasNut && Carry==ECarry::Mouth))
    {
        const float X=W-247*Unit;
        Panel(X,22*Unit,223,42);
        Text(StoredMessage>0.f ? TEXT("橡子已放进树洞") : TEXT("已叼住橡子   E  查看"),X+16*Unit,33*Unit,Gold,1.02f);
    }
    FString Hint;
    if (bCanStore) Hint=TEXT("E   把橡子放进巢里");
    else if (bCanTake && Carry==ECarry::Ground) Hint=TEXT("E   拾取橡子");
    else if (Move.bClimbing) Hint=TEXT("W / S   上下攀爬     A / D   绕树");
    else if (Move.bAtJump && ((Move.Eye.X<560 && Look.GetForwardVector().X>.65) ||
        (Move.Eye.X>560 && Look.GetForwardVector().X<-.65))) Hint=TEXT("W + 空格   跳到对面树枝");
    else if (Move.bCanClimb && !Move.bInHollow) Hint=Move.Eye.Z>160 ? TEXT("按住 C + S   向下爬") : TEXT("按住 C + W   爬树");
    else if (Carry==ECarry::Paws) Hint=TEXT("E   叼住     Q   放下");
    if (!Hint.IsEmpty())
    {
        float TW=0,TH=0;
        HUD.GetTextSize(Hint,TW,TH,GEngine->GetMediumFont(),Unit*1.17f);
        const float X=(W-TW)*.5f, Y=H*.913f;
        HUD.DrawRect(Ink,X-16*Unit,Y-9*Unit,TW+32*Unit,TH+18*Unit);
        Text(Hint,X,Y,Ivory,1.17f);
    }
    if (Help>0)
    {
        const bool Narrow=W<1500*Unit && !Hint.IsEmpty();
        const float Y=H-(Narrow?203:126)*Unit;
        Panel(26*Unit,Y,520,99);
        Text(TEXT("WASD  移动       鼠标  环顾       Shift  奔跑       空格  跳跃"),42*Unit,Y+10*Unit,Ivory);
        Text(TEXT("C  攀爬       E  拾取 / 收纳       Q  放下       右键  近看"),42*Unit,Y+38*Unit,Ivory);
        Text(TEXT("1–7  换位置    G  指路    Tab  巡游    F3  性能    F1  帮助"),42*Unit,Y+68*Unit,Gold,.96f);
    }
}

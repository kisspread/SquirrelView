#include "SquirrelView.h"
#include "SquirrelAnimal.h"
#include "SquirrelPlay.h"

#include "Camera/CameraComponent.h"
#include "Components/AudioComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/GameViewportClient.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "RenderCore.h"
#include "SceneManagement.h"
#include "SceneViewExtension.h"
#include "Sound/SoundWave.h"
#include "TextureResource.h"
#include "UnrealClient.h"

#if WITH_EDITOR
#include "Editor.h"
#include "LevelEditorViewport.h"
#endif

namespace SquirrelFilm
{
    constexpr int32 Length = 900;
    constexpr float FOV = 112.f;
    struct FSample
    {
        FVector Eye;
        FQuat Look;
        float Focus, FStop, Ev, Lid;
    };
    bool LoadTake(const FString& Name, TArray<FSample>& Samples)
    {
        TArray<FString> Lines;
        const FString Path = FPaths::ProjectDir()/TEXT("Experiments/SquirrelView/Optics")/Name;
        if (!FFileHelper::LoadFileToStringArray(Lines,*Path) || Lines.Num()!=Length+1) return false;
        for (int32 I=0; I<Length; ++I)
        {
            TArray<FString> Fields;
            Lines[I+1].ParseIntoArray(Fields,TEXT(","),false);
            if (Fields.Num()!=15 || FCString::Atoi(*Fields[0])!=I) return false;
            auto S = [&Fields](int32 J){ return FCString::Atod(*Fields[J]); };
            FSample& Pose = Samples.AddDefaulted_GetRef();
            Pose.Eye = FVector(S(1),S(2),S(3));
            Pose.Look = FQuat(S(4),S(5),S(6),S(7)).GetNormalized();
            Pose.Focus = S(8);
            Pose.FStop = S(9);
            Pose.Ev = S(10);
            Pose.Lid = S(11);
        }
        return true;
    }

    // Scene captures normally invalidate path-tracing accumulation on movement.
    // An offline view retains all shutter samples and resets only for a new frame.
    class FOfflineView final : public FSceneViewExtensionBase
    {
    public:
        FOfflineView(const FAutoRegister& R, const FRenderTarget* InTarget)
            : FSceneViewExtensionBase(R), Target(InTarget) {}
        virtual void SetupView(FSceneViewFamily& Family,FSceneView& View) override
        {
            if (Family.RenderTarget != Target) return;
            View.bIsOfflineRender = true;
            View.bForcePathTracerReset = bNewFrame;
            View.PathTracerSeedOffset = Seed;
            Family.EngineShowFlags.SetPathTracing(true);
            View.FinalPostProcessSettings.PathTracingSamplesPerPixel = Count;
        }
        bool bNewFrame = false;
        int32 Count = 1, Seed = 0;
        const FRenderTarget* Target;
    };

    static float Ease(float A,float B,float T)
    {
        const float X = FMath::Clamp((T-A)/(B-A),0.f,1.f);
        return X*X*(3.f-2.f*X);
    }

    static void Aperture(FPostProcessSettings& P, const FSample& Sample, float Diameter)
    {
        P.bOverride_DepthOfFieldSensorWidth = true;
        P.DepthOfFieldSensorWidth = 36.f;
        P.bOverride_DepthOfFieldSqueezeFactor = true;
        P.DepthOfFieldSqueezeFactor = 1.f;
        P.bOverride_DepthOfFieldFocalDistance = true;
        P.DepthOfFieldFocalDistance = Diameter>0 ? Sample.Focus : 0.f;
        P.bOverride_DepthOfFieldFstop = true;
        // Match the 50 mm aperture driver on the 21 mm equisolid source.
        P.DepthOfFieldFstop = .242823f * Sample.FStop / FMath::Max(.01f,Diameter);
        P.bOverride_DepthOfFieldMinFstop = true;
        P.DepthOfFieldMinFstop = 1.f;
        P.bOverride_AutoExposureMethod = true;
        P.AutoExposureMethod = AEM_Manual;
        P.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
        P.AutoExposureApplyPhysicalCameraExposure = false;
        P.bOverride_AutoExposureBias = true;
        P.AutoExposureBias = 0.f;
    }
}

// Protect late-visible procedural geometry in this large wood. With the
// default 400 MB cache, a leaf can lose its BLAS before it crosses the view.
// Share a tagged temporary override between PIE and an open Sequencer preview.
class FSquirrelResidency
{
    IConsoleVariable* Pool = nullptr;
    IConsoleVariable* PreviewAA = nullptr;
    float PreviousNear = -1.f;
    const FName Tag=TEXT("SquirrelView.Scene");
public:
    FSquirrelResidency()
    {
        auto* Var=IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.ResidentGeometryMemoryPoolSizeInMB"));
        if (Var && Var->GetInt()<3072 && (Var->GetFlags() & ECVF_SetByMask)<=ECVF_SetByTemp)
        {
            Pool=Var;
            Pool->Set(3072,ECVF_SetByTemp,Tag);
        }
        if (!FParse::Param(FCommandLine::Get(),TEXT("SquirrelCapture")))
        {
            // DiaphragmDOF estimates its foreground gather radius from
            // GNearClippingPlane, ignoring the camera-specific near plane.
            // Macro focus closer than the global near plane causes black tiles.
            if (GNearClippingPlane>.2f)
            {
                PreviousNear=GNearClippingPlane;
                SetNearClipPlaneGlobals(.2f);
            }
            Var=IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod"));
            if (Var && Var->GetInt()==0 && (Var->GetFlags() & ECVF_SetByMask)<=ECVF_SetByTemp)
            {
                PreviewAA=Var;
                PreviewAA->Set(2,ECVF_SetByTemp,Tag);
            }
        }
    }
    ~FSquirrelResidency()
    {
        if (PreviousNear>0.f && FMath::IsNearlyEqual(GNearClippingPlane,.2f))
            SetNearClipPlaneGlobals(PreviousNear);
        if (PreviewAA) PreviewAA->Unset(ECVF_SetByTemp,Tag);
        if (Pool) Pool->Unset(ECVF_SetByTemp,Tag);
    }
    static TSharedPtr<FSquirrelResidency> Acquire()
    {
        static TWeakPtr<FSquirrelResidency> Active;
        auto Owner=Active.Pin();
        if (!Owner) { Owner=MakeShared<FSquirrelResidency>(); Active=Owner; }
        return Owner;
    }
};

class FSquirrelRender
{
public:
    TSharedPtr<FSquirrelResidency> Residency=FSquirrelResidency::Acquire();
    TArray<SquirrelFilm::FSample> Center, Open, Close;
    TArray<int32> Order;
    TSharedPtr<SquirrelFilm::FOfflineView,ESPMode::ThreadSafe> View;
    FString Folder;
    int32 Width=1920, Height=1080, Samples=16, ShutterSteps=1, Bounces=5, Index=0, Pass=0;
    float Diameter=1.f, Shutter=.42f, Offset=0.f;
    bool bOffline=false, bDenoise=true, bRaster=false, bReview=false;
    bool bAutoSteps=false, bPlaybackAudit=false;
    int32 LiveTicks=0, PosesSeen=0;
    double Begin=0;

    void StartFrame(int32 I)
    {
        Begin=FPlatformTime::Seconds();
        if (View) View->Seed = 7*I;
        if (!bAutoSteps || bRaster) return;
        // Project the camera's rotation and translation across the shutter
        // onto the equisolid image. Near-field motion needs more time strata.
        const auto& A=Open[I];
        const auto& B=Close[I];
        const auto& C=Center[I];
        const FVector D=A.Eye-B.Eye;
        const FVector Lateral=D-0.55*(D|C.Look.GetForwardVector())*C.Look.GetForwardVector();
        const double Sweep=1120.*(2.*Shutter)*(A.Look.AngularDistance(B.Look)+Lateral.Length()/C.Focus);
        const int32 Wanted=FMath::Clamp(FMath::CeilToInt32(Sweep*.72),FMath::Min(6,Samples),Samples);
        ShutterSteps=Wanted;
        while (Samples%ShutterSteps) ++ShutterSteps;
    }

    bool Initialize(USceneCaptureComponent2D* C, UWorld* World)
    {
        using namespace SquirrelFilm;
        if (!LoadTake(TEXT("camera.csv"),Center) || !LoadTake(TEXT("camera_open.csv"),Open)
            || !LoadTake(TEXT("camera_close.csv"),Close)) return false;
        const TCHAR* Args = FCommandLine::Get();
        FParse::Value(Args,TEXT("SquirrelAperture="),Diameter);
        bPlaybackAudit=FParse::Param(Args,TEXT("SquirrelPlaybackAudit")) && World->WorldType == EWorldType::Game;
        bAutoSteps=FParse::Param(Args,TEXT("SquirrelAutoSteps"));
        bOffline = FParse::Param(Args,TEXT("SquirrelCapture")) && World->WorldType == EWorldType::Game;
        bReview = FParse::Param(Args,TEXT("SquirrelReview")) && World->WorldType == EWorldType::Game;
        if (!bOffline && !bReview) return true;
        FParse::Value(Args,TEXT("SquirrelWidth="),Width);
        Height = Width*9/16;
        FParse::Value(Args,TEXT("SquirrelSamples="),Samples);
        FParse::Value(Args,TEXT("SquirrelSteps="),ShutterSteps);
        FParse::Value(Args,TEXT("SquirrelShutter="),Shutter);
        FParse::Value(Args,TEXT("SquirrelOffset="),Offset);
        FParse::Value(Args,TEXT("SquirrelBounces="),Bounces);
        bDenoise = !FParse::Param(Args,TEXT("SquirrelNoDenoise"));
        bRaster = FParse::Param(Args,TEXT("SquirrelRaster"));
        if (bRaster) Samples=ShutterSteps=1;
        if (Width<160 || Width>7680 || Width%16!=0 || Samples<1 || ShutterSteps<1 ||
            ShutterSteps>Samples || Samples%ShutterSteps!=0) return false;
        FString Name=TEXT("Film");
        FParse::Value(Args,TEXT("SquirrelTake="),Name);
        if (Name.IsEmpty() || Name.Contains(TEXT("/")) || Name.Contains(TEXT("\\")) || Name.Contains(TEXT(".."))) return false;
        Folder=FPaths::ProjectSavedDir()/TEXT("Experiments/SquirrelView")/Name;
        IFileManager::Get().MakeDirectory(*Folder,true);
        FString List=TEXT("600");
        FParse::Value(Args,TEXT("SquirrelFrames="),List);
        TArray<FString> Ranges;
        List.ParseIntoArray(Ranges,TEXT("+"),true);
        for (const FString& Range : Ranges)
        {
            FString A,B;
            if (!Range.Split(TEXT("-"),&A,&B)) A=B=Range;
            const int32 Lo=FCString::Atoi(*A), Hi=FCString::Atoi(*B);
            if (!A.IsNumeric() || !B.IsNumeric() || Lo<0 || Hi>=Length || Lo>Hi) return false;
            for (int32 I=Lo;I<=Hi;++I)
            {
                if (FParse::Param(Args,TEXT("SquirrelResume")) &&
                    IFileManager::Get().FileSize(*File(I))==int64(Width)*Height*8) continue;
                Order.AddUnique(I);
            }
        }
        if (bReview) return !bOffline && !Order.IsEmpty();
        C->FOVAngle=FOV;
        C->CaptureSource=SCS_SceneColorSceneDepth;
        C->bAlwaysPersistRenderingState=true;
        C->bUseRayTracingIfEnabled=true;
        C->bOverride_CustomNearClippingPlane=true;
        C->CustomNearClippingPlane=.2f;
        C->ShowFlags.SetPathTracing(!bRaster);
        C->ShowFlags.SetDepthOfField(Diameter>0);
        C->ShowFlags.SetMotionBlur(false);
        C->ShowFlags.SetAntiAliasing(false);
        C->ShowFlags.SetTemporalAA(false);
        C->ShowFlags.SetEyeAdaptation(false);
        C->ShowFlags.SetFog(false);
        C->PostProcessBlendWeight=1.f;
        auto& P=C->PostProcessSettings;
        P.bOverride_PathTracingSamplesPerPixel=true;
        P.PathTracingSamplesPerPixel=Samples;
        P.bOverride_PathTracingMaxBounces=true;
        P.PathTracingMaxBounces=Bounces;
        P.bOverride_PathTracingEnableReferenceDOF=true;
        P.PathTracingEnableReferenceDOF=Diameter>0;
        P.bOverride_PathTracingEnableDenoiser=true;
        P.PathTracingEnableDenoiser=bDenoise;
        P.bOverride_PathTracingMaxPathIntensity=true;
        P.PathTracingMaxPathIntensity=16.f;
        C->TextureTarget=NewObject<UTextureRenderTarget2D>(C);
        C->TextureTarget->ClearColor=FLinearColor::Black;
        C->TextureTarget->InitCustomFormat(Width,Height,PF_FloatRGBA,true);
        C->TextureTarget->UpdateResourceImmediate(true);
        if (!bRaster)
        {
            View=FSceneViewExtensions::NewExtension<FOfflineView>(C->TextureTarget->GameThread_GetRenderTargetResource());
            View->Count=Samples;
        }
        UE_LOG(LogTemp,Display,TEXT("SQUIRREL_OFFLINE %d frames %dx%d spp=%d shutter=%d aperture=%.3f raster=%d"),
            Order.Num(),Width,Height,Samples,ShutterSteps,Diameter,bRaster);
        return true;
    }
    FString File(int32 I) const { return Folder/FString::Printf(TEXT("f%04d.rgba16f"),I); }
    SquirrelFilm::FSample Sample(float Frame) const
    {
        const int32 I=FMath::Clamp(FMath::RoundToInt(Frame),0,899);
        const float D=Frame-I;
        const auto& A=Center[I];
        const auto& B=D<0 ? Open[I]:Close[I];
        const float T=FMath::Min(FMath::Abs(D)*4.f,1.f);
        SquirrelFilm::FSample Value=A;
        Value.Eye=FMath::Lerp(A.Eye,B.Eye,T);
        Value.Look=FQuat::Slerp(A.Look,B.Look,T);
        Value.Focus=FMath::Lerp(A.Focus,B.Focus,T);
        Value.FStop=FMath::Lerp(A.FStop,B.FStop,T);
        return Value;
    }
    bool Write(USceneCaptureComponent2D* C)
    {
        TArray<FFloat16Color> Image;
        const auto Frame=Order[Index];
        FReadSurfaceDataFlags Flags(RCM_MinMax);
        Flags.SetLinearToGamma(false);
        if (!C->TextureTarget->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(Image,Flags) ||
            Image.Num()!=Width*Height) return false;
        uint32 Accumulated=0, Target=0;
#if RHI_RAYTRACING
        if (auto* State=C->GetViewState(0))
        {
            FlushRenderingCommands();
            Accumulated=State->GetPathTracingSampleIndex();
            Target=State->GetPathTracingSampleCount();
        }
#endif
        UE_LOG(LogTemp,Display,TEXT("SQUIRREL_FRAME %04d [%d/%d] path=%u/%u shutter=%d seconds=%.3f"),
            Frame,Index+1,Order.Num(),Accumulated,Target,ShutterSteps,FPlatformTime::Seconds()-Begin);
        if (!bRaster && (Accumulated!=uint32(Samples) || Target!=uint32(Samples))) return false;
        const FString Final = File(Frame), Temp = Final+TEXT(".part");
        const int64 Bytes=int64(Image.Num())*sizeof(FFloat16Color);
        if (!FFileHelper::SaveArrayToFile(MakeArrayView(reinterpret_cast<const uint8*>(Image.GetData()),int32(Bytes)),*Temp))
            return false;
        return IFileManager::Get().Move(*Final,*Temp,true,true);
    }
};


ASquirrelViewMode::ASquirrelViewMode()
{
    DefaultPawnClass=nullptr;
    HUDClass=ASquirrelHUD::StaticClass();
}

ASquirrelView::ASquirrelView()
{
    PrimaryActorTick.bCanEverTick=true;
    PrimaryActorTick.TickGroup=TG_PrePhysics;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Wood")));
    Eye=CreateDefaultSubobject<USquirrelEyeComponent>(TEXT("SquirrelEye"));
    Eye->SetupAttachment(RootComponent);
    Eye->bConstrainAspectRatio=true;
    Eye->AspectRatio=16.f/9.f;
    Eye->FieldOfView=SquirrelFilm::FOV;
    FilmBack=CreateDefaultSubobject<USceneCaptureComponent2D>(TEXT("PathTracer"));
    FilmBack->SetupAttachment(RootComponent);
    FilmBack->bCaptureEveryFrame=false;
    FilmBack->bCaptureOnMovement=false;
}

void ASquirrelView::BeginPlay()
{
    Super::BeginPlay();
    SequenceFrame=-1.f;
    Film=MakeShared<FSquirrelRender>();
    Animal=MakeShared<FSquirrelAnimal>();
    if (PathTracedCoat && FParse::Param(FCommandLine::Get(),TEXT("SquirrelCapture")) &&
        !FParse::Param(FCommandLine::Get(),TEXT("SquirrelRaster"))) Coat=PathTracedCoat;
    if (FParse::Param(FCommandLine::Get(),TEXT("SquirrelFurTrans")))
        Coat=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Experiments/SquirrelView/M_FurTrans.M_FurTrans"));
    if (FParse::Param(FCommandLine::Get(),TEXT("SquirrelFurHair")))
        Coat=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Experiments/SquirrelView/M_FurHair.M_FurHair"));
    if (!Film->Initialize(FilmBack,GetWorld()) || !Skin || !Coat || !Leaf ||
        !Animal->Initialize(*this,Skin,Coat,Leaf))
    {
        Finish(false);
        return;
    }
    const bool bManual=!Film->bOffline && !Film->bReview && !Film->bPlaybackAudit;
    bLive=bManual && bInteractive && !FParse::Param(FCommandLine::Get(),TEXT("SquirrelDemo"))
        && !FParse::Value(FCommandLine::Get(),TEXT("SquirrelStart="),StartFrame);
    if (!Film->bOffline) SetupIris();
    if (bManual)
    {
        Play=MakeShared<FSquirrelPlay>(*this);
        if (!Play->Initialize())
        {
            Finish(false);
            return;
        }
    }
    if (auto* P=GetWorld()->GetFirstPlayerController())
    {
        P->bAutoManageActiveCameraTarget=false;
        P->SetViewTarget(this);
    }
    if (Film->bOffline)
    {
        if (auto* G=GetWorld()->GetGameViewport()) G->bDisableWorldRendering=true;
        if (!Film->Order.Num()) { Finish(true); return; }
        Cursor=Film->Order[0];
        Warmup=12;
    }
    else
    {
        FParse::Value(FCommandLine::Get(),TEXT("SquirrelStart="),StartFrame);
        Cursor=Film->bReview ? Film->Order[0] : FMath::Clamp(StartFrame,0,899);
        Warmup=6;
    }
    if (bLive) Play->Enter();
    else SetPose(Cursor);
    UE_LOG(LogTemp,Display,TEXT("SQUIRREL_READY camera=900 motion=%d offline=%d"),Motion.Num(),Film->bOffline);
}

void USquirrelEyeComponent::GetCameraView(float DeltaTime,FMinimalViewInfo& DesiredView)
{
    Super::GetCameraView(DeltaTime,DesiredView);
    DesiredView.PerspectiveNearClipPlane=.2f;
}

void ASquirrelView::SetupIris()
{
    auto* Effect=(LiveOptics && !FParse::Param(FCommandLine::Get(),TEXT("SquirrelClassicEye"))) ? LiveOptics.Get() : EyeEffect.Get();
    if (!Effect) return;
    Iris=UMaterialInstanceDynamic::Create(Effect,this);
    Iris->SetFlags(RF_Transient|RF_DuplicateTransient);
    Eye->AddOrUpdateBlendable(Iris);
}

void ASquirrelView::CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult)
{
    Eye->GetCameraView(DeltaTime,OutResult);
    OutResult.PerspectiveNearClipPlane=.2f;
}

void ASquirrelView::SynchronizeSound()
{
    if (!Soundtrack || bLive || Film->bOffline || Film->bReview) return;
    if (!Audio) Audio=UGameplayStatics::CreateSound2D(this,Soundtrack,1.f,1.f,0.f,nullptr,false,false);
    if (Audio)
    {
        Audio->Stop();
        Audio->Play(Cursor/30.f);
        Audio->SetPaused(bPaused);
    }
}

void ASquirrelView::SeekFrame(float FrameNumber)
{
    if (!Film || bFinished || Film->bOffline) return;
    Cursor=FMath::Clamp(FrameNumber,0.f,899.f);
    SetPose(FMath::FloorToFloat(Cursor));
    SynchronizeSound();
    if (auto* P=GetWorld()->GetFirstPlayerController())
        if (P->PlayerCameraManager) P->PlayerCameraManager->SetGameCameraCutThisFrame();
}

void ASquirrelView::SetPose(float Frame)
{
    using namespace SquirrelFilm;
    const auto Pose=Film->Sample(Frame);
    const float T=Frame/30.f;
    if (Film->bOffline)
    {
        FilmBack->SetWorldLocationAndRotation(Pose.Eye,Pose.Look);
        Aperture(FilmBack->PostProcessSettings,Pose,Film->Diameter);
    }
    else
    {
        Eye->SetWorldLocationAndRotation(Pose.Eye,Pose.Look);
        auto& P=Eye->PostProcessSettings;
        Aperture(P,Pose,Film->Diameter);
        const float Lift=.30f*Ease(9.9f,10.9f,T)+.35f*Ease(14.2f,15.4f,T)
            -.25f*Ease(18.f,19.1f,T)-.4f*Ease(21.9f,22.5f,T);
        const float Outside=Ease(2.7f,3.5f,T)*(1.f-Ease(26.9f,27.55f,T));
        P.AutoExposureBias=Pose.Ev+PreviewExposure+Lift+.43f*Outside;
        P.bOverride_WhiteTemp=true;
        P.WhiteTemp=6950.f;
        P.bOverride_MotionBlurAmount=true;
        P.MotionBlurAmount=.42f;
        P.bOverride_MotionBlurTargetFPS=true;
        P.MotionBlurTargetFPS=30;
        P.bOverride_BloomIntensity=true;
        P.BloomIntensity=.33f;
        P.bOverride_VignetteIntensity=true;
        P.VignetteIntensity=.38f;
        if (Iris)
        {
            Iris->SetScalarParameterValue(TEXT("Lid"),Pose.Lid);
            Iris->SetScalarParameterValue(TEXT("Warm"),T>=29.f ? 0.f : (T<3.2f || T>27.f ? .3f : 1.f));
            Iris->SetScalarParameterValue(TEXT("Fade"),1.f-Ease(29.72f,29.86f,T));
            Iris->SetScalarParameterValue(TEXT("Wake"),15.f*(1.f-Ease(.55f,1.55f,T))+13.f*Ease(28.75f,29.6f,T));
        }
    }
    UpdateForest(Frame);
    Animal->SetFrame(Frame,Pose.Eye);
}

FVector ASquirrelView::BranchOffset(float Impact,FVector Point) const
{
    if (Impact<364 || Impact>384) return FVector::ZeroVector;
    for (const auto& Track:Motion)
    {
        if (!Track.bRigid || Track.Poses.Num()<900) continue;
        const int32 I=FMath::FloorToInt(Impact);
        FTransform3f T;
        T.Blend(Track.Poses[I],Track.Poses[I+1],Impact-I);
        return FTransform(T).TransformPosition(Point)-Point;
    }
    return FVector::ZeroVector;
}

void ASquirrelView::UpdateForest(float Frame,float ContactFrame,bool bBrush)
{
    const float At=FMath::Clamp(Frame,0.f,899.f);
    const int32 A=FMath::FloorToInt(At),B=FMath::Min(A+1,899);
    TArray<FTransform> Current;
    for (auto& Track:Motion)
    {
        auto* Component=Track.Target.Get();
        if (!Component) continue;
        const int32 N=Track.bRigid ? 1 : Component->GetInstanceCount();
        Current.Reset(N);
        for (int32 J=0;J<N;++J)
        {
            FTransform3f X;
            // The source's landing twig, moss and limb move as a single
            // rigid body. Trigger that response at the player's actual landing.
            const bool bBend=ContactFrame>=0.f &&
                (Track.bRigid || !Track.Poses[368*N+J].GetTranslation().Equals(
                    Track.Poses[345*N+J].GetTranslation(),.005f));
            if (bBend)
            {
                const int32 K=FMath::FloorToInt(ContactFrame);
                X.Blend(Track.Poses[K*N+J],Track.Poses[(K+1)*N+J],ContactFrame-K);
            }
            else if (ContactFrame>=0.f && !Track.Poses[558*N+J].GetTranslation().Equals(
                Track.Poses[532*N+J].GetTranslation(),1.f))
            {
                // One crumb is brushed away when reaching for the seed.
                X=Track.Poses[(bBrush?558:532)*N+J];
            }
            else
            {
                X.Blend(Track.Poses[A*N+J],Track.Poses[B*N+J],At-A);
                if (ContactFrame>=0.f && At>865.f)
                {
                    const FTransform3f End=X;
                    X.Blend(End,Track.Poses[J],SquirrelFilm::Ease(865.f,899.f,At));
                }
            }
            Current.Emplace(X);
        }
        if (Track.bRigid) Component->SetRelativeTransform(Current[0]);
        else Component->BatchUpdateInstancesTransforms(0,Current,false,true,true);
    }
}

// The level sequence drives this ordinary float property. The actor and sound
// are possessable, so unloading the sequence must put the level back at rest.
struct FSquirrelPreviewState
{
    FTransform Lens;
    FPostProcessSettings Post;
};

void ASquirrelView::SetSequenceFrame(float Value)
{
    if (Value<0.f) { ReleaseSequence(); return; }
    if (!GetWorld() || (Film && Film->bOffline) || bFinished) return;
#if WITH_EDITOR
    if (!Film && GetWorld()->WorldType==EWorldType::Editor)
    {
        Preview=MakeShared<FSquirrelPreviewState>();
        Preview->Lens=Eye->GetRelativeTransform();
        Preview->Post=Eye->PostProcessSettings;
        FActorSpawnParameters Params;
        Params.ObjectFlags=RF_Transient | RF_DuplicateTransient;
        Params.bHideFromSceneOutliner=true;
        Params.bTemporaryEditorActor=true;
        Params.bCreateActorPackage=false;
        Params.OverrideLevel=GetLevel();
        EditorCast=GetWorld()->SpawnActor<AActor>(AActor::StaticClass(),FTransform::Identity,Params);
        if (!EditorCast) { ReleaseSequence(); return; }
        auto* Root=NewObject<USceneComponent>(EditorCast,NAME_None,RF_Transient);
        EditorCast->SetRootComponent(Root);
        Root->RegisterComponent();
        Film=MakeShared<FSquirrelRender>();
        Animal=MakeShared<FSquirrelAnimal>();
        if (!Film->Initialize(FilmBack,GetWorld()) || !Animal->Initialize(*EditorCast,Skin,Coat,Leaf))
        {
            UE_LOG(LogTemp,Error,TEXT("Squirrel View could not load the Sequencer performance"));
            ReleaseSequence();
            return;
        }
        SetupIris();
        UE_LOG(LogTemp,Display,TEXT("SQUIRREL_SEQUENCE_BOUND"));
    }
#endif
    if (!Film || !Animal) return;
    if (Audio) Audio->Stop();
    SequenceFrame=FMath::Min(899.f,Value);
    SetPose(SequenceFrame);
#if WITH_EDITOR
    // Camera cuts and the interpolated time property are evaluated by separate
    // Sequencer systems. The cut may have sampled the previous pose, especially
    // in a non-realtime viewport. Refresh only views locked to this director.
    if (Preview && GEditor)
    {
        for (FLevelEditorViewportClient* Client : GEditor->GetLevelViewportClients())
        {
            if (Client && Client->IsLockedToActor(this))
            {
                Client->UpdateViewForLockedActor();
                Client->Invalidate(false,false);
            }
        }
    }
#endif
}

void ASquirrelView::ReleaseSequence()
{
    const bool bWasBound=SequenceFrame>=0.f;
    SequenceFrame=-1.f;
    if (Preview)
    {
        UpdateForest(0);
        Eye->SetRelativeTransform(Preview->Lens);
        Eye->PostProcessSettings=Preview->Post;
        Iris=nullptr;
        Animal.Reset();
        Film.Reset();
        Preview.Reset();
        if (IsValid(EditorCast)) EditorCast->Destroy(false,false);
        EditorCast=nullptr;
        UE_LOG(LogTemp,Display,TEXT("SQUIRREL_SEQUENCE_RELEASED"));
    }
    else if (bWasBound && Film && !Film->bOffline && !bFinished)
    {
        SeekFrame(Cursor);
    }
}

void ASquirrelView::Tick(float Seconds)
{
    Super::Tick(Seconds);
    if (bFinished || !Film || SequenceFrame>=0.f) return;
    if (Warmup>0)
    {
        --Warmup;
        if (Warmup==0)
        {
            SynchronizeSound();
            Film->Begin=FPlatformTime::Seconds();
        }
        return;
    }
    if (Play)
    {
        if (auto* P=GetWorld()->GetFirstPlayerController())
        {
            if (P->WasInputKeyJustPressed(EKeys::Tab))
            {
                bLive=!bLive;
                bPaused=false;
                if (bLive)
                {
                    if (Audio) Audio->Stop();
                    Play->Enter();
                }
                else
                {
                    Play->Leave();
                    SeekFrame(0);
                }
                if (P->PlayerCameraManager) P->PlayerCameraManager->SetGameCameraCutThisFrame();
                return;
            }
            if (bLive) { Play->Tick(Seconds,*P); return; }
        }
    }
    if (Film->bReview)
    {
        if (Film->Pass==0)
        {
            Film->Begin=FPlatformTime::Seconds();
            SeekFrame(Film->Order[Film->Index]);
        }
        if (++Film->Pass==18)
        {
            const FString Path=FPaths::ConvertRelativePathToFull(Film->Folder/
                FString::Printf(TEXT("p%04d.png"),Film->Order[Film->Index]));
            FScreenshotRequest::RequestScreenshot(Path,false,false);
            UE_LOG(LogTemp,Display,TEXT("SQUIRREL_REVIEW %.2f s, %s"),FPlatformTime::Seconds()-Film->Begin,*Path);
        }
        else if (Film->Pass>=21 && !FScreenshotRequest::IsScreenshotRequested())
        {
            Film->Pass=0;
            if (++Film->Index==Film->Order.Num()) Finish(true);
        }
        return;
    }
    if (Film->bOffline)
    {
        const int32 I=Film->Order[Film->Index];
        const int32 Repeat=Film->Samples/Film->ShutterSteps;
        if (Film->Pass==0) Film->StartFrame(I);
        if (Film->Pass%Repeat==0)
        {
            const int32 Step=Film->Pass/Repeat;
            const float D=Film->Offset+Film->Shutter*((Step+.5f)/Film->ShutterSteps-.5f);
            SetPose(I+D);
        }
        if (Film->View) Film->View->bNewFrame=Film->Pass==0;
        FilmBack->bCameraCutThisFrame=Film->Pass==0;
        FilmBack->CaptureScene();
        if (++Film->Pass==Film->Samples)
        {
            if (!Film->Write(FilmBack)) { Finish(false); return; }
            Film->Pass=0;
            if (++Film->Index==Film->Order.Num()) Finish(true);
        }
        return;
    }
    if (auto* P=GetWorld()->GetFirstPlayerController())
    {
        auto Press=[P](const FKey& K){return P->WasInputKeyJustPressed(K);};
        if (Press(EKeys::SpaceBar))
        {
            bPaused=!bPaused;
            if (Audio) Audio->SetPaused(bPaused);
        }
        if (Press(EKeys::Home)) SeekFrame(0.f);
        if (Press(EKeys::Left)) SeekFrame(Cursor-(bPaused?1.f:30.f));
        if (Press(EKeys::Right)) SeekFrame(Cursor+(bPaused?1.f:30.f));
        if (Press(EKeys::Escape) && GetWorld()->WorldType==EWorldType::Game) FPlatformMisc::RequestExit(false);
    }
    if (!bPaused)
    {
        ++Film->LiveTicks;
        const int32 Old=FMath::FloorToInt(Cursor);
        Cursor+=Seconds*30.f;
        if (Cursor>=900.f)
        {
            if (Film->bPlaybackAudit)
            {
                const double Duration=FPlatformTime::Seconds()-Film->Begin;
                UE_LOG(LogTemp,Display,TEXT("SQUIRREL_AUDIT %.3f seconds, %d displays, %d poses, %.2f fps"),
                       Duration,Film->LiveTicks,Film->PosesSeen+1,Film->LiveTicks/Duration);
                Finish(true);
                return;
            }
            if (!bLoop)
            {
                Cursor=899.f;
                bPaused=true;
                if (Audio) Audio->Stop();
            }
            else { SeekFrame(FMath::Fmod(Cursor,900.f)); return; }
        }
        const int32 I=FMath::FloorToInt(Cursor);
        if (I!=Old)
        {
            if ((Old<384 && I>=384) || (Old<780 && I>=780))
                if (auto* P=GetWorld()->GetFirstPlayerController())
                    if (P->PlayerCameraManager) P->PlayerCameraManager->SetGameCameraCutThisFrame();
            ++Film->PosesSeen;
            SetPose(float(I));
        }
    }
}

void ASquirrelView::Finish(bool Success)
{
    bFinished=true;
    if (Success) { UE_LOG(LogTemp,Display,TEXT("SQUIRREL_COMPLETE")); }
    else { UE_LOG(LogTemp,Error,TEXT("SQUIRREL_FAILED")); }
    if (GetWorld()->WorldType==EWorldType::Game &&
        (bLive || FParse::Param(FCommandLine::Get(),TEXT("SquirrelCapture")) ||
         FParse::Param(FCommandLine::Get(),TEXT("SquirrelReview")) ||
         FParse::Param(FCommandLine::Get(),TEXT("SquirrelPlaybackAudit"))))
        FPlatformMisc::RequestExit(false);
}

void ASquirrelView::EndPlay(const EEndPlayReason::Type Reason)
{
    if (Play) Play->Finish();
    Play.Reset();
    if (Audio) Audio->Stop();
    Film.Reset();
    Animal.Reset();
    Super::EndPlay(Reason);
}

void ASquirrelView::SetLiveEye(FVector Position,FQuat Rotation,float Focus,float ApertureF,float EV,float Lid,bool Inside)
{
    Eye->SetWorldLocationAndRotation(Position,Rotation);
    auto& P=Eye->PostProcessSettings;
    const SquirrelFilm::FSample Pose{ Position,Rotation,Focus,ApertureF,EV,Lid };
    SquirrelFilm::Aperture(P,Pose,Film->Diameter);
    P.AutoExposureBias=EV+PreviewExposure;
    P.bOverride_WhiteTemp=true;
    P.WhiteTemp=6850.f;
    P.bOverride_MotionBlurAmount=true;
    P.MotionBlurAmount=.135f;
    P.bOverride_MotionBlurTargetFPS=true;
    P.MotionBlurTargetFPS=60;
    P.bOverride_BloomIntensity=true;
    P.BloomIntensity=.39f;
    P.bOverride_VignetteIntensity=true;
    P.VignetteIntensity=.3f;
    if (Iris)
    {
        Iris->SetScalarParameterValue(TEXT("Lid"),Lid);
        Iris->SetScalarParameterValue(TEXT("Warm"),Inside?.3f:1.f);
        Iris->SetScalarParameterValue(TEXT("Fade"),1.f);
        Iris->SetScalarParameterValue(TEXT("Wake"),0.f);
    }
}

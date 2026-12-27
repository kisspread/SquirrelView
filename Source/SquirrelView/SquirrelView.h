#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "Camera/CameraComponent.h"
#include "SquirrelView.generated.h"

class FSquirrelAnimal;
class FSquirrelRender;
/** The lens must also work in a camera-locked editor viewport. */
UCLASS()
class USquirrelEyeComponent : public UCameraComponent
{
    GENERATED_BODY()
public:
    virtual void GetCameraView(float DeltaTime,FMinimalViewInfo& DesiredView) override;
};
class UInstancedStaticMeshComponent;
class USceneCaptureComponent2D;
class UMaterialInstanceDynamic;
class USoundWave;

UCLASS()
class ASquirrelViewMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    ASquirrelViewMode();
};

USTRUCT()
struct FWoodlandMotion
{
    GENERATED_BODY()
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Target;
    UPROPERTY() bool bRigid = false;
    // 900 frames, one transform per instance or a single rigid transform.
    UPROPERTY() TArray<FTransform3f> Poses;
};

/** One take in the oak wood. All times are measured in frames at 30 fps. */
UCLASS()
class ASquirrelView : public AActor
{
    GENERATED_BODY()

public:
    ASquirrelView();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void Tick(float Seconds) override;
    virtual void CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult) override;

    UPROPERTY(VisibleAnywhere, Category="Film") TObjectPtr<UCameraComponent> Eye;
    UPROPERTY(VisibleAnywhere, Category="Film") TObjectPtr<USceneCaptureComponent2D> FilmBack;
    UPROPERTY(EditAnywhere, Category="Film", meta=(ClampMin=0,ClampMax=899)) int32 StartFrame = 0;
    UPROPERTY(EditAnywhere, Category="Film") bool bLoop = true;
    UPROPERTY(EditAnywhere, Category="Film") float PreviewExposure = 0.f;
    UPROPERTY(EditAnywhere, Category="Play") bool bInteractive = true;
    UPROPERTY(EditAnywhere, Category="Play") TObjectPtr<UMaterialInterface> LiveOptics;
    UPROPERTY(EditAnywhere, Category="Play",meta=(ClampMin=0,ClampMax=6)) int32 SpawnPoint = 1;
    UPROPERTY(EditAnywhere, Category="Play",meta=(ClampMin=.05,ClampMax=5)) float MouseGain = 1.35f;
    UPROPERTY(EditAnywhere, Category="Film") TObjectPtr<USoundWave> Soundtrack;
    UPROPERTY(EditAnywhere, Category="Film") TObjectPtr<UMaterialInterface> EyeEffect;
    UPROPERTY(EditAnywhere, Category="Film") TObjectPtr<UMaterialInterface> Coat;
    UPROPERTY(EditAnywhere, Category="Film") TObjectPtr<UMaterialInterface> PathTracedCoat;
    UPROPERTY(EditAnywhere, Category="Film") TObjectPtr<UMaterialInterface> Skin;
    UPROPERTY(EditAnywhere, Category="Film") TObjectPtr<UMaterialInterface> Leaf;
    UFUNCTION(BlueprintCallable, Category="Film") void SeekFrame(float FrameNumber);

    /** Driven by LS_SquirrelView. Negative restores the live / editor view. */
    UPROPERTY(Interp, Transient, VisibleAnywhere, BlueprintReadOnly, Category="Film")
    float SequenceFrame = -1.f;
    UFUNCTION(BlueprintCallable, Category="Film") void SetSequenceFrame(float Value);
    UFUNCTION(BlueprintCallable, CallInEditor, Category="Film") void ReleaseSequence();

#if WITH_EDITOR
    UFUNCTION(BlueprintCallable, Category="Woodland") static bool MakeSkyPortable(class UTextureCube* Sky);
    UFUNCTION(BlueprintCallable, Category="Film") bool ImportWoodland(const FString& Folder);
#endif

private:
    friend class FSquirrelPlay;
    friend class ASquirrelHUD;
    TSharedPtr<FSquirrelPlay> Play;
    bool bLive=false;
    void SetLiveEye(FVector Position,FQuat Rotation,float Focus,float ApertureF,float EV,float Lid,bool Inside);
    UPROPERTY() TArray<FWoodlandMotion> Motion;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Iris;
    UPROPERTY(Transient) TObjectPtr<class UAudioComponent> Audio;
    UPROPERTY(Transient, DuplicateTransient) TObjectPtr<AActor> EditorCast;
    TSharedPtr<FSquirrelAnimal> Animal;
    TSharedPtr<struct FSquirrelPreviewState> Preview;
    TSharedPtr<FSquirrelRender> Film;
    void SetPose(float Frame);
    void UpdateForest(float Frame,float ContactFrame=-1.f,bool bBrush=false);
    FVector BranchOffset(float Impact,FVector Point) const;
    void SetupIris();
    void SynchronizeSound();
    void Finish(bool Success);
    float Cursor = 0;
    int32 Warmup = 0;
    bool bPaused = false, bFinished = false;
};

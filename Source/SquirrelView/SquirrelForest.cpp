#include "SquirrelView.h"

#if WITH_EDITOR
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureCube.h"
#include "EditorFramework/AssetImportData.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "Misc/PackageName.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshCompiler.h"
#include "UObject/SavePackage.h"

// The interchange factory caches its absolute input path as a node ID.
// Keep the relative source reference and hash without that machine-specific graph.
bool ASquirrelView::MakeSkyPortable(UTextureCube* Sky)
{
    if (!Sky || !Sky->AssetImportData) return false;
    if (Sky->AssetImportData->GetClass() == UAssetImportData::StaticClass()) return true;
    Sky->Modify();
    auto* Data = NewObject<UAssetImportData>(Sky, NAME_None, RF_Transactional);
    Data->SourceData = Sky->AssetImportData->GetSourceData();
    Sky->AssetImportData = Data;
    return true;
}

namespace WoodlandImport
{
    struct FPoint
    {
        FVector3f P, N;
        FVector2f UV;
        uint8 R,G,B,A;
    };
    struct FPose
    {
        FVector3f P;
        float X,Y,Z,W;
        FVector3f S;
        FTransform3f Value() const
        {
            return FTransform3f(FQuat4f(X,Y,Z,W).GetNormalized(),P,S);
        }
    };
    static_assert(sizeof(FPoint) == 36 && sizeof(FPose) == 40);

    // All instances of a prototype share its material and geometry. Keep the
    // complete fallback mesh for DXR, including single leaves in the canopy.
    UStaticMesh* MakeMesh(const FString& Name, UMaterialInterface* Material,
        const TArray<FPoint>& Points, TArrayView<const uint32> Indices, bool bNanite, bool bPreserve)
    {
        const FString Path = TEXT("/Game/Experiments/SquirrelView/Wood/") + Name;
        const bool bCached = FPackageName::DoesPackageExist(Path);
        if (bCached && !FParse::Param(FCommandLine::Get(), TEXT("WoodRebuild")))
        {
            // A previous pass may have been interrupted while saving a large set.
            // Reuse completed assets but upgrade any old simplified RT proxies.
            if (auto* Previous=LoadObject<UStaticMesh>(nullptr, *(Path + TEXT(".") + Name)))
            {
                const auto& Existing=Previous->GetRayTracingProxySettings();
                if (Existing.bEnabled && Existing.FallbackTarget==ENaniteFallbackTarget::PercentTriangles &&
                    Existing.FallbackPercentTriangles==1.f && Existing.FallbackRelativeError==0.f &&
                    Existing.FoliageOverOcclusionBias==0.f)
                {
                    return Previous;
                }
            }
        }
        UPackage* Package = CreatePackage(*Path);
        Package->FullyLoad();
        UStaticMesh* Mesh = FindObject<UStaticMesh>(Package,*Name);
        const bool bNew = !Mesh;
        if (!bNew)
        {
            Mesh->PreEditChange(nullptr);
            Mesh->SetNumSourceModels(0);
            Mesh->GetStaticMaterials().Reset();
        }
        else
        {
            Mesh = NewObject<UStaticMesh>(Package,*Name,RF_Public|RF_Standalone);
            Mesh->InitResources();
            Mesh->SetLightingGuid();
        }
        Mesh->GetStaticMaterials().Emplace(Material,FName("Forest"),FName("Forest"));
        Mesh->SetNumSourceModels(1);
        FMeshBuildSettings& Settings = Mesh->GetSourceModel(0).BuildSettings;
        Settings.bRecomputeNormals = false;
        Settings.bRecomputeTangents = true;
        Settings.bUseMikkTSpace = true;
        Settings.bGenerateLightmapUVs = false;
        Settings.bRemoveDegenerates = false;
        Settings.bUseFullPrecisionUVs = true;
        Settings.bUseHighPrecisionTangentBasis = true;
        Settings.DistanceFieldResolutionScale = 0.f;
        FMeshNaniteSettings& N = Mesh->GetNaniteSettings();
        N.bEnabled = bNanite;
        N.bExplicitTangents = true;
        N.PositionPrecision = 7;
        N.NormalPrecision = 12;
        N.ShapePreservation = bPreserve ? ENaniteShapePreservation::PreserveArea : ENaniteShapePreservation::None;
        N.GenerateFallback = ENaniteGenerateFallback::Enabled;
        N.FallbackTarget = ENaniteFallbackTarget::PercentTriangles;
        N.FallbackPercentTriangles = 1.f;
        N.FallbackRelativeError = 0.f;
        // Project defaults can force a second, much coarser proxy even when
        // the conventional Nanite fallback is full resolution. The path tracer
        // must see the same moss, litter and canopy as the rasterizer.
        auto& Proxy=Mesh->GetRayTracingProxySettings();
        Proxy.bEnabled=true;
        Proxy.FallbackTarget=ENaniteFallbackTarget::PercentTriangles;
        Proxy.FallbackPercentTriangles=1.f;
        Proxy.FallbackRelativeError=0.f;
        Proxy.FoliageOverOcclusionBias=0.f;
        FMeshDescription& D = *Mesh->CreateMeshDescription(0);
        FStaticMeshAttributes A(D);
        A.Register();
        auto Positions = A.GetVertexPositions();
        auto UVs = A.GetVertexInstanceUVs();
        auto Normals = A.GetVertexInstanceNormals();
        auto Colors = A.GetVertexInstanceColors();
        UVs.SetNumChannels(1);
        const int32 Count = Indices.Num();
        D.ReserveNewVertices(FMath::Min(Points.Num(),Count));
        D.ReserveNewVertexInstances(Count);
        D.ReserveNewTriangles(Count/3);
        D.ReserveNewPolygons(Count/3);
        D.ReserveNewEdges(Count);
        const FPolygonGroupID Group = D.CreatePolygonGroup();
        A.GetPolygonGroupMaterialSlotNames()[Group] = FName("Forest");
        TArray<int32> Used;
        Used.Init(INDEX_NONE,Points.Num());
        D.SuspendVertexInstanceIndexing();
        D.SuspendEdgeIndexing();
        D.SuspendPolygonIndexing();
        D.SuspendPolygonGroupIndexing();
        for (int32 K=0; K<Count; K+=3)
        {
            if (Indices[K]==Indices[K+1] || Indices[K]==Indices[K+2] || Indices[K+1]==Indices[K+2]) continue;
            FVertexInstanceID Corners[3];
            for (int32 C=0; C<3; ++C)
            {
                const uint32 Index = Indices[K+C];
                if (Index >= (uint32)Points.Num()) return nullptr;
                const FPoint& V = Points[Index];
                int32& Mapped = Used[Index];
                if (Mapped == INDEX_NONE)
                {
                    auto Id = D.CreateVertex();
                    Positions[Id] = V.P;
                    Mapped = Id.GetValue();
                }
                const FVertexInstanceID Id = D.CreateVertexInstance(FVertexID(Mapped));
                Corners[C] = Id;
                UVs.Set(Id,0,V.UV);
                Normals[Id] = V.N.GetSafeNormal(1.e-10f,FVector3f::UpVector);
                // StaticMeshBuilder serializes linear attribute RGB with ToFColor(true).
                // Undo that transfer here to keep material data bytes identical to PMC.
                const FLinearColor Linear = FLinearColor::FromSRGBColor(FColor(V.R,V.G,V.B,V.A));
                Colors[Id] = FVector4f(Linear.R,Linear.G,Linear.B,Linear.A);
            }
            D.CreateTriangle(Group,Corners);
        }
        D.ResumeVertexInstanceIndexing();
        D.ResumeEdgeIndexing();
        D.ResumePolygonIndexing();
        D.ResumePolygonGroupIndexing();
        UStaticMesh::FCommitMeshDescriptionParams Params;
        Params.bUseHashAsGuid = true;
        Mesh->CommitMeshDescription(0,Params);
        Mesh->Build(true);
        FStaticMeshCompilingManager::Get().FinishCompilation({Mesh});
        Mesh->ClearMeshDescription(0);
        if (!Mesh->GetRenderData() || Mesh->GetNumLODs()==0) return nullptr;
        if (bNew) FAssetRegistryModule::AssetCreated(Mesh);
        Mesh->MarkPackageDirty();
        FSavePackageArgs Save;
        Save.TopLevelFlags = RF_Public | RF_Standalone;
        Save.SaveFlags = SAVE_NoError;
        const FString File = FPackageName::LongPackageNameToFilename(Path,FPackageName::GetAssetPackageExtension());
        if (!UPackage::SavePackage(Package,Mesh,*File,Save)) return nullptr;
        return Mesh;
    }
}

bool ASquirrelView::ImportWoodland(const FString& Folder)
{
    using namespace WoodlandImport;
    FString Json;
    TSharedPtr<FJsonObject> Spec;
    if (!FFileHelper::LoadFileToString(Json,*(Folder/TEXT("forest.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Spec) ||
        Spec->GetIntegerField(TEXT("version"))!=1) return false;
    TUniquePtr<FArchive> Stream(IFileManager::Get().CreateFileReader(*(Folder/TEXT("forest.bin"))));
    if (!Stream) return false;
    Modify();
    Motion.Reset();
    TInlineComponentArray<UInstancedStaticMeshComponent*> Old(this);
    for (auto* C : Old)
    {
        if (C->ComponentHasTag(TEXT("SquirrelWood")))
        {
            RemoveInstanceComponent(C);
            C->DestroyComponent();
        }
    }
    TMap<FString,UStaticMesh*> Cache;
    int32 Num=0, Batches=0;
    int64 Total=0, Triangles=0, UniqueTriangles=0;
    TSet<FString> Prototypes;
    constexpr int32 Limit=360000*3;
    for (const auto& Entry : Spec->GetArrayField(TEXT("meshes")))
    {
        auto Meta = Entry->AsObject();
        const int64 Start = int64(Meta->GetNumberField(TEXT("offset")));
        const int32 V = Meta->GetIntegerField(TEXT("vertices"));
        const int32 I = Meta->GetIntegerField(TEXT("indices"));
        const int32 M = Meta->GetIntegerField(TEXT("instances"));
        const FString Name = Meta->GetStringField(TEXT("name"));
        const FString Key = Meta->GetStringField(TEXT("material"));
        const bool bAnimating = Meta->GetBoolField(TEXT("animated"));
        bool bRigid=false;
        Meta->TryGetBoolField(TEXT("rigid"),bRigid);
        const int32 Stride = bRigid ? 1 : M;
        const int64 Poses = bAnimating ? int64(Stride)*900 : 0;
        const int64 End = Start + int64(V)*36 + int64(I)*4 + (M+Poses)*40;
        if (Start<0 || V<=0 || I<=0 || (I%3) || M<=0 || Poses>MAX_int32 || End>Stream->TotalSize()) return false;
        UE_LOG(LogTemp, Display, TEXT("WOOD %d %s %s v=%d tri=%d instances=%d motion=%lld"),++Num,*Name,*Key,V,I/3,M,Poses);
        auto* Material = LoadObject<UMaterialInterface>(nullptr, *FString::Printf(
            TEXT("/Game/Experiments/SquirrelView/Forest/MI_%s.MI_%s"),*Key,*Key));
        if (!Material) return false;
        Stream->Seek(Start);
        TArray<FPoint> Points;
        TArray<uint32> Indices;
        TArray<FPose> Samples;
        Points.SetNumUninitialized(V);
        Indices.SetNumUninitialized(I);
        Samples.SetNumUninitialized(M+Poses);
        Stream->Serialize(Points.GetData(),int64(V)*sizeof(FPoint));
        Stream->Serialize(Indices.GetData(),int64(I)*sizeof(uint32));
        Stream->Serialize(Samples.GetData(),int64(M+Poses)*sizeof(FPose));
        if (Stream->IsError()) return false;
        TArray<FTransform> Instances;
        Instances.Reserve(M);
        for (int32 J=0;J<M;++J) Instances.Emplace(Samples[J].Value());
        const FString Prototype=Meta->GetStringField(TEXT("prototype"));
        if (!Prototypes.Contains(Prototype))
        {
            Prototypes.Add(Prototype);
            UniqueTriangles+=I/3;
        }
        Triangles += I/3;
        Total += int64(I/3)*M;
        for (int32 Offset=0; Offset<I; Offset+=Limit)
        {
            const FString Part = FString::Printf(TEXT("SM_%s_%02d"),*Prototype,Offset/Limit);
            FString Clean=Part;
            for (TCHAR& Ch : Clean) if (!FChar::IsAlnum(Ch)) Ch=TEXT('_');
            UStaticMesh*& Mesh = Cache.FindOrAdd(Clean);
            if (!Mesh) Mesh = MakeMesh(Clean,Material,Points,MakeArrayView(Indices).Slice(Offset,FMath::Min(Limit,I-Offset)),
                Meta->GetBoolField(TEXT("nanite")),Meta->GetBoolField(TEXT("preserve_area")));
            if (!Mesh)
            {
                UE_LOG(LogTemp,Error,TEXT("WOOD could not build %s"),*Clean);
                return false;
            }
            auto* Group = NewObject<UInstancedStaticMeshComponent>(this,MakeUniqueObjectName(this,
                UInstancedStaticMeshComponent::StaticClass(),FName(*Clean)),RF_Transactional);
            AddInstanceComponent(Group);
            Group->ComponentTags.Add(TEXT("SquirrelWood"));
            Group->SetupAttachment(RootComponent);
            Group->SetMobility(EComponentMobility::Movable);
            Group->SetCanEverAffectNavigation(false);
            Group->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Group->SetGenerateOverlapEvents(false);
            Group->SetStaticMesh(Mesh);
            Group->SetMaterial(0,Material);
            Group->AddInstances(Instances,false,false,false);
            Group->RegisterComponent();
            if (bAnimating)
            {
                FWoodlandMotion& Track = Motion.AddDefaulted_GetRef();
                Track.Target = Group;
                Track.bRigid = bRigid;
                Track.Poses.Reserve(Poses);
                for (int32 J=0;J<Poses;++J) Track.Poses.Add(Samples[J+M].Value());
            }
            ++Batches;
        }
    }
    MarkPackageDirty();
    UE_LOG(LogTemp,Display,TEXT("WOOD_READY prototypes=%d batches=%d components=%d unique=%lld triangles=%lld expanded=%lld tracks=%d"),
        Prototypes.Num(),Num,Batches,UniqueTriangles,Triangles,Total,Motion.Num());
    return Num>0 && Total>0;
}
#endif

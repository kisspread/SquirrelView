#include "SquirrelAnimal.h"

#include "Async/ParallelFor.h"
#include "Components/RectLightComponent.h"
#include "SquirrelCoatCompute.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"

namespace SquirrelCast
{
    // The source evaluates three poses per frame, before, at and after shutter centre.
    constexpr int32 Frames = 900;
    constexpr int32 Samples = 3 * Frames;
    constexpr int32 Bones = 18;
    constexpr int32 Influences = 5;
    constexpr int32 Objects = 83;
    constexpr float Epsilon = 1.e-20f;

    struct FSample
    {
        int32 A, B;
        float T;

        explicit FSample(float Frame)
        {
            const float Time = FMath::Clamp(Frame + .25f, 0.f, Frames - .5f);
            const int32 Index = FMath::FloorToInt(Time);
            const float Delta = Time - Index;
            // +0.25 to +0.75 spans a half-frame gap between shutter intervals.
            A = 3 * Index + (Delta < .25f ? 0 : Delta < .50f ? 1 : 2);
            B = FMath::Min(A+1, Samples-1);
            T = Delta < .25f ? Delta*4 : Delta < .50f ? Delta*4-1 : Delta*2-1;
        }
    };

    struct FReader
    {
        const uint8* Cursor;
        int64 Left;

        explicit FReader(const TArray<uint8>& Bytes) : Cursor(Bytes.GetData()), Left(Bytes.Num()) {}

        bool Read(void* Dest, int64 Count)
        {
            if (Count < 0 || Count > Left)
                return false;
            FMemory::Memcpy(Dest, Cursor, Count);
            Cursor += Count;
            Left -= Count;
            return true;
        }

        bool Magic()
        {
            char Token[8];
            return Read(Token, sizeof(Token)) && FMemory::Memcmp(Token, "SVPAW005", 8) == 0;
        }

        bool Integer(int32& Value, int32 MaxCount, int32 MinCount=1)
        {
            return Read(&Value, 4) && Value >= MinCount && Value <= MaxCount;
        }

        template<class T>
        bool Array(TArray<T>& Values, int32 Count)
        {
            const int64 Bytes = int64(Count) * sizeof(T);
            if (Bytes > Left || Count <= 0)
                return false;
            Values.SetNumUninitialized(Count);
            return Read(Values.GetData(), Bytes);
        }

        bool Colors(TArray<FColor>& Values, int32 Count)
        {
            // File is RGBA, FColor's layout is platform dependent.
            if (int64(Count)*4 > Left || Count <= 0)
                return false;
            Values.SetNumUninitialized(Count);
            for (FColor& Value : Values)
            {
                Value = FColor(Cursor[0], Cursor[1], Cursor[2], Cursor[3]);
                Cursor += 4;
            }
            Left -= int64(Count)*4;
            return true;
        }

        bool Triangles(TArray<int32>& Values, int32 Count, int32 VertexCount)
        {
            if (Count%3 || !Array(Values, Count))
                return false;
            for (int32 I : Values)
                if (I < 0 || I >= VertexCount)
                    return false;
            return true;
        }
    };

    struct FKey
    {
        FVector3f P;
        float X, Y, Z, W;

        FQuat Rotation() const { return FQuat(X,Y,Z,W).GetNormalized(); }
        bool IsVisible() const { return P.Z > -1000.f; } // The author parks inactive objects 20-60 m below ground.
    };

    struct FBone
    {
        FVector3f RowX;
        float X;
        FVector3f RowY;
        float Y;
        FVector3f RowZ;
        float Z;

        FVector Apply(const FVector& P) const
        {
            return FVector((FVector(RowX)|P)+X, (FVector(RowY)|P)+Y, (FVector(RowZ)|P)+Z);
        }
    };

    struct FLight
    {
        FVector3f P, Direction;
        float Flux;
    };

    static_assert(sizeof(FKey)==28 && sizeof(FBone)==48 && sizeof(FLight)==28);

    struct FTrack
    {
        TArray<FKey> Keys;

        bool At(const FSample& S, FTransform& Transform) const
        {
            const FKey& A = Keys[S.A];
            const FKey& B = Keys[S.B];
            // Do not streak across a hide/reveal cut at pickup, swallow or return.
            const float T = A.IsVisible() == B.IsVisible() ? S.T : (S.T < .5f ? 0.f : 1.f);
            if (!(T < .5f ? A : B).IsVisible())
                return false;
            Transform = FTransform(FQuat::Slerp(A.Rotation(), B.Rotation(), double(T)),
                                   FVector(FMath::Lerp(A.P, B.P, T)));
            return true;
        }
    };

    template<class T>
    T* NewPart(AActor& Owner, FName Name)
    {
        T* Part = NewObject<T>(&Owner, MakeUniqueObjectName(&Owner, T::StaticClass(), Name), RF_Transient);
        Part->SetupAttachment(Owner.GetRootComponent());
        Part->SetMobility(EComponentMobility::Movable);
        Part->SetAbsolute(true, true, true);
        return Part;
    }

    static UProceduralMeshComponent* NewMesh(AActor& Owner, FName Name, UMaterialInterface* Material, bool ShadowOnly=false)
    {
        UProceduralMeshComponent* Part = NewPart<UProceduralMeshComponent>(Owner, Name);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetGenerateOverlapEvents(false);
        Part->SetCanEverAffectNavigation(false);
        Part->SetMaterial(0, Material);
        Part->SetCastShadow(true);
        Part->SetVisibleInRayTracing(true);
        Part->bCastShadowAsTwoSided = true;
        if (ShadowOnly)
        {
            Part->SetHiddenInGame(true);
            Part->SetCastHiddenShadow(true);
        }
        return Part;
    }

    static FVector3f Perpendicular(const FVector3f& N)
    {
        const FVector3f Axis = FMath::Abs(N.Z) < .85f ? FVector3f(0,0,1) : FVector3f(0,1,0);
        return (Axis ^ N).GetSafeNormal(Epsilon, FVector3f(1,0,0));
    }

    struct FGeometry
    {
        TArray<FVector> P, N;
        TArray<FProcMeshTangent> Tangents;
        TArray<FVector2D> UV, UV1;
        TArray<int32> Indices;
        TArray<FColor> RGB;

        void Allocate(int32 Count)
        {
            P.SetNumUninitialized(Count);
            N.SetNumUninitialized(Count);
            Tangents.SetNum(Count);
        }

        void Upload(UProceduralMeshComponent* Mesh)
        {
            if (!Mesh->IsRegistered())
            {
                Mesh->CreateMeshSection(0, P, Indices, N, UV, UV1, {}, {}, RGB, Tangents, false);
                Mesh->RegisterComponent();
                RGB.Empty();
                UV.Empty();
                UV1.Empty();
            }
            else
            {
                Mesh->UpdateMeshSection(0, P, N, {}, {}, Tangents);
            }
        }
    };

    struct FRigid : FTrack
    {
        UProceduralMeshComponent* Mesh = nullptr;
        bool bActive = false, bShadowOnly = false;

        bool Load(FReader& File, AActor& Owner, UMaterialInterface* const* Materials)
        {
            char Label[32] = {};
            int32 Kind, Count, NumIndices;
            TArray<FVector3f> Positions, Normals;
            TArray<FVector2f> UVs;
            FGeometry Geo;
            if (!File.Read(Label, 32) || Label[31] || !File.Integer(Kind,4,0) ||
                !File.Integer(Count, 100000) || !File.Integer(NumIndices, 600000) ||
                !File.Array(Positions,Count) || !File.Array(Normals,Count) ||
                !File.Array(UVs,Count) || !File.Colors(Geo.RGB,Count) ||
                !File.Triangles(Geo.Indices,NumIndices,Count) || !File.Array(Keys,Samples))
                return false;

            Geo.Allocate(Count);
            Geo.UV.SetNumUninitialized(Count);
            TArray<FVector3f> T, B;
            T.SetNumZeroed(Count);
            B.SetNumZeroed(Count);
            // Match the local tangent frame of the leaves' vein normal map.
            for (int32 I=0; I<NumIndices; I+=3)
            {
                const int32 A=Geo.Indices[I], D=Geo.Indices[I+1], E=Geo.Indices[I+2];
                const FVector3f V1=Positions[D]-Positions[A], V2=Positions[E]-Positions[A];
                const FVector2f U1=UVs[D]-UVs[A], U2=UVs[E]-UVs[A];
                const float Det = U1.X*U2.Y-U1.Y*U2.X;
                if (FMath::Abs(Det) < 1.e-12f)
                    continue;
                const FVector3f U=(V1*U2.Y-V2*U1.Y)/Det, V=(V2*U1.X-V1*U2.X)/Det;
                for (int32 Id : {A,D,E})
                {
                    T[Id] += U;
                    B[Id] += V;
                }
            }
            for (int32 I=0; I<Count; ++I)
            {
                const FVector3f N=Normals[I].GetSafeNormal(Epsilon, FVector3f(0,0,1));
                const FVector3f X=(T[I]-(T[I]|N)*N).GetSafeNormal(Epsilon, Perpendicular(N));
                Geo.P[I]=FVector(Positions[I]);
                Geo.N[I]=FVector(N);
                Geo.UV[I]=FVector2D(UVs[I]);
                Geo.Tangents[I]=FProcMeshTangent(FVector(X), ((N ^ X)|B[I]) < 0.f);
            }
            bShadowOnly = Kind == 0;
            Mesh = NewMesh(Owner, FName(ANSI_TO_TCHAR(Label)), Materials[Kind], bShadowOnly);
            Mesh->SetVisibility(false);
            if (bShadowOnly)
                Mesh->SetCastHiddenShadow(false);
            Geo.Upload(Mesh);
            return true;
        }

        void Place(bool On, const FTransform& Placement)
        {
            if (On)
                Mesh->SetWorldTransform(Placement);
            if (bActive != On)
            {
                if (bShadowOnly)
                    Mesh->SetCastHiddenShadow(On);
                Mesh->SetVisibility(On);
                bActive=On;
            }
        }

        void Update(const FSample& Sample)
        {
            FTransform Placement;
            const bool On = At(Sample, Placement);
            Place(On, Placement);
        }

        void Flutter(const FSample& Sample)
        {
            // In free play there is no authored cut hiding the start and end
            // of a leaf's short flight. Ease its size at both ends of its track.
            FTransform Placement;
            bool On=At(Sample,Placement);
            if (On)
            {
                constexpr int32 Ramp=24;
                const float Index=Sample.A+Sample.T;
                float Edge=FMath::Min(Index-1.f,Samples-2.f-Index);
                for (int32 J=1; J<=Ramp; ++J)
                {
                    const int32 L=Sample.A-J, R=Sample.B+J;
                    if (L>=0 && !Keys[L].IsVisible()) Edge=FMath::Min(Edge,Index-L-1.f);
                    if (R<Samples && !Keys[R].IsVisible()) Edge=FMath::Min(Edge,R-Index-1.f);
                }
                const float U=FMath::Clamp(Edge/Ramp,0.f,1.f);
                On=U>.025f;
                Placement.SetScale3D(FVector(FMath::Max(.005f,U*U*(3.f-2.f*U))));
            }
            Place(On,Placement);
        }
    };

    // A shared curve builder for forelimbs, sleeping tail and the shadow silhouette.
    // The two sides have different normals so the highlight wraps about the strand.
    struct FRibbons
    {
        UProceduralMeshComponent* Mesh = nullptr;
        FGeometry Geo;
        int32 Count=0, Points=0, Stride=1;
        float Scale=1.f;
        bool bHairModel=false;

        void Build(AActor& Owner, FName Label, UMaterialInterface* Material, bool ShadowOnly,
                   int32 NumCurves, int32 PointsPerCurve, const TArray<FColor>& Colors, int32 Step, float Width)
        {
            Mesh = NewMesh(Owner, Label, Material, ShadowOnly);
            bHairModel = Material->GetShadingModels().HasShadingModel(MSM_Hair) ||
                         Material->GetFName() == FName(TEXT("M_FurHair"));
            Points = PointsPerCurve;
            Stride = Step;
            Count = FMath::DivideAndRoundUp(NumCurves, Step);
            Scale = Width * FMath::Sqrt(float(Step));
            Geo.Allocate(2*Count*Points);
            Geo.UV.SetNumUninitialized(Geo.P.Num());
            Geo.RGB.SetNumUninitialized(Geo.P.Num());
            Geo.Indices.Reserve(6*Count*(Points-1));
            for (int32 I=0; I<Count; ++I)
            {
                for (int32 K=0; K<Points; ++K)
                {
                    const int32 J = 2*(I*Points+K);
                    const float U = float(K)/(Points-1);
                    Geo.UV[J]=FVector2D(U,0.);
                    Geo.UV[J+1]=FVector2D(U,1.);
                    Geo.RGB[J]=Geo.RGB[J+1]=Colors[I*Step*Points+K];
                    if (K+1<Points)
                        Geo.Indices.Append({J,J+1,J+2,J+2,J+1,J+3});
                }
            }
        }

        void Draw(int32 Curve, const FVector3f* Centers, const float* Radii, const FVector3f& Eye)
        {
            FVector3f Previous(0,0,0);
            for (int32 K=0; K<Points; ++K)
            {
                const FVector3f& P=Centers[K];
                const FVector3f T=(Centers[FMath::Min(K+1,Points-1)]-Centers[FMath::Max(K-1,0)])
                    .GetSafeNormal(Epsilon,FVector3f(1,0,0));
                FVector3f W=(Eye-P) ^ T;
                if (!W.Normalize(Epsilon))
                    W=Perpendicular(T);
                if ((Previous|W)<0.f)
                    W=-W;
                Previous=W;
                const int32 J=2*(Curve*Points+K);
                const FVector3f Half = W*(Scale*Radii[K]);
                Geo.P[J]=FVector(P-Half);
                Geo.P[J+1]=FVector(P+Half);
                if (bHairModel)
                {
                    // UE 5.8 PathTracingHair.ush reads the strand tangent from
                    // WorldSmoothNormal. For a LocalVertexFactory this is mesh Z,
                    // independent of a material normal override. Put width on X.
                    Geo.N[J]=Geo.N[J+1]=FVector(T);
                    Geo.Tangents[J]=Geo.Tangents[J+1]=FProcMeshTangent(FVector(W),false);
                }
                else
                {
                    const FVector3f N=(T ^ W)*.8f;
                    Geo.N[J]=FVector(N-W*.6f);
                    Geo.N[J+1]=FVector(N+W*.6f);
                    Geo.Tangents[J]=Geo.Tangents[J+1]=FProcMeshTangent(FVector(T),false);
                }
            }
        }

        void Upload()
        {
            Geo.Upload(Mesh);
            Geo.Indices.Empty();
        }
    };

    struct FFreeHair : FTrack
    {
        TArray<FVector3f> Points;
        TArray<float> Radii;
        FRibbons Ribbons;
        bool bShadowOnly=false, bActive=false, bGPU=false;

        bool Load(FReader& File, AActor& Owner, UMaterialInterface* Material, bool Shadow, int32 Step, float Width)
        {
            int32 Count,K;
            TArray<FColor> Colors;
            if (!File.Integer(Count,15000) || !File.Integer(K,6,4) ||
                !File.Array(Points,Count*K) || !File.Array(Radii,Count*K) ||
                !File.Colors(Colors,Count*K) || !File.Array(Keys,Samples))
                return false;
            bShadowOnly = Shadow;
            Ribbons.Build(Owner, Shadow ? TEXT("ShadowHair") : TEXT("SleepingTail"),
                          Material, Shadow, Count, K, Colors, Step, Width);
            return true;
        }

        void Place(bool On, const FTransform& Placement, const FVector& Eye)
        {
            UProceduralMeshComponent* Mesh=Ribbons.Mesh;
            if (On) Mesh->SetWorldTransform(Placement);
            if (On && !bGPU)
            {
                // Silhouette hair faces the sun. The visible tail faces the eye.
                const FVector3f Target(bShadowOnly
                    ? Placement.InverseTransformVector(FVector(.72987,-.51106,.45399)*100000.)
                    : Placement.InverseTransformPosition(Eye));
                for (int32 I=0; I<Ribbons.Count; ++I)
                {
                    const int32 J=I*Ribbons.Stride*Ribbons.Points;
                    Ribbons.Draw(I, Points.GetData()+J, Radii.GetData()+J, Target);
                }
                Ribbons.Upload();
            }
            if (bActive != On)
            {
                if (bShadowOnly)
                    Mesh->SetCastHiddenShadow(On);
                Mesh->SetVisibility(On);
                bActive=On;
            }
        }

        void Update(const FSample& Sample, const FVector& Eye)
        {
            FTransform Placement;
            const bool On=At(Sample, Placement);
            Place(On,Placement,Eye);
        }
    };

    struct FArm
    {
        TArray<FVector3f> Rest, Origin, Barycentric, Offset;
        TArray<FBone> Animation;
        TArray<uint8> Joint;
        TArray<float> Weight, Radius;
        TArray<int32> Face;
        FGeometry Skin;
        FRibbons Hair;
        UProceduralMeshComponent* Mesh=nullptr;

        bool Load(FReader& File, AActor& Owner, UMaterialInterface* SkinMaterial,
                  UMaterialInterface* FurMaterial, bool Left, int32 Step, float Width)
        {
            int32 Count, NumIndices, Curves;
            TArray<FColor> Coat;
            if (!File.Integer(Count,32000) || !File.Integer(NumIndices,200000) ||
                !File.Integer(Curves,98000) || !File.Array(Rest,Count) || !File.Colors(Skin.RGB,Count) ||
                !File.Array(Joint,Count*Influences) || !File.Array(Weight,Count*Influences) ||
                !File.Triangles(Skin.Indices,NumIndices,Count) || !File.Array(Face,Curves) ||
                !File.Array(Barycentric,Curves) || !File.Array(Offset,Curves*3) ||
                !File.Array(Radius,Curves) || !File.Colors(Coat,Curves*4) ||
                !File.Array(Origin,Samples) || !File.Array(Animation,Samples*Bones))
                return false;
            for (uint8 Bone : Joint)
                if (Bone >= Bones)
                    return false;
            for (int32 Id : Face)
                if (Id < 0 || Id >= NumIndices/3)
                    return false;
            Mesh=NewMesh(Owner, Left ? TEXT("PawL") : TEXT("PawR"), SkinMaterial);
            Skin.Allocate(Count);
            // Preserve the undeformed skin position in centimetres. The cell
            // pattern then flexes with each toe instead of swimming through it.
            Skin.UV.Reserve(Count);
            Skin.UV1.Reserve(Count);
            for (const FVector3f& P:Rest)
            {
                Skin.UV.Emplace(P.X,P.Y);
                Skin.UV1.Emplace(P.Z,0.);
            }
            Hair.Build(Owner, Left ? TEXT("FurL") : TEXT("FurR"), FurMaterial, false, Curves, 4, Coat, Step, Width);
            return true;
        }

        void Deform(const FSample& Sample, const FVector& Anchor)
        {
            const FBone* A=Animation.GetData()+Bones*Sample.A;
            const FBone* B=Animation.GetData()+Bones*Sample.B;
            for (int32 I=0; I<Rest.Num(); ++I)
            {
                const FVector RestPoint(Rest[I]);
                FVector P=FVector::ZeroVector;
                double Sum=0;
                for (int32 J=I*Influences; J<(I+1)*Influences && Weight[J]>0.f; ++J)
                {
                    const uint8 Id = Joint[J];
                    P += FMath::Lerp(A[Id].Apply(RestPoint), B[Id].Apply(RestPoint), double(Sample.T)) * double(Weight[J]);
                    Sum += Weight[J];
                }
                // The source blends in absolute space. Although weights sum to one
                // within float precision, dropping the residual rotates very short
                // root edges enough to move guard-hair tips by a visible pixel.
                Skin.P[I]=P+Anchor*(Sum-1.);
            }
            Normals();
        }

        void Normals()
        {
            FMemory::Memzero(Skin.N.GetData(),Skin.N.Num()*sizeof(FVector));
            // Recompute normals after stretching the forearm and flexing the fingers.
            for (int32 I=0; I<Skin.Indices.Num(); I+=3)
            {
                const int32 A0=Skin.Indices[I], A1=Skin.Indices[I+1], A2=Skin.Indices[I+2];
                const FVector Normal=(Skin.P[A2]-Skin.P[A0]) ^ (Skin.P[A1]-Skin.P[A0]);
                Skin.N[A0]+=Normal;
                Skin.N[A1]+=Normal;
                Skin.N[A2]+=Normal;
            }
            for (int32 I=0; I<Skin.N.Num(); ++I)
            {
                Skin.N[I]=Skin.N[I].GetSafeNormal(Epsilon, FVector::UpVector);
                Skin.Tangents[I]=FProcMeshTangent(FVector(Perpendicular(FVector3f(Skin.N[I]))),false);
            }
        }

        void Update(const FSample& Sample, const FVector& Eye, const FTransform& Relocate=FTransform::Identity)
        {
            // Keep all geometry wrist-local for precision at the 3-micron strand tips.
            const FVector Anchor(FMath::Lerp(Origin[Sample.A], Origin[Sample.B], Sample.T));
            const FTransform Wrist(Relocate.GetRotation(), Relocate.TransformPosition(Anchor));
            const FVector3f LocalEye(Wrist.InverseTransformPosition(Eye));
            Mesh->SetWorldTransform(Wrist);
            Hair.Mesh->SetWorldTransform(Wrist);
            Deform(Sample,Anchor);
            Skin.Upload(Mesh);
            constexpr int32 Grain = 512;
            ParallelFor(FMath::DivideAndRoundUp(Hair.Count,Grain), [this,LocalEye,Anchor](int32 Job)
            {
                for (int32 I=Job*Grain; I<FMath::Min((Job+1)*Grain,Hair.Count); ++I)
                {
                    const int32 J=I*Hair.Stride;
                    const int32 Base=Face[J]*3;
                    const FVector& A=Skin.P[Skin.Indices[Base]];
                    const FVector& B=Skin.P[Skin.Indices[Base+1]];
                    const FVector& C=Skin.P[Skin.Indices[Base+2]];
                    // Match unit() in pawpose.py, including its epsilon in metres.
                    const FVector Edge=B-A;
                    const FVector Area=(C-A)^Edge;
                    const FVector X=Edge/(Edge.Size()+1.e-10);
                    const FVector Z=Area/(Area.Size()+1.e-8);
                    const FVector Y=Z ^ X;
                    const FVector W(Barycentric[J]);
                    FVector3f P[4];
                    const FVector Root=W.X*A+W.Y*B+W.Z*C+Anchor*(W.X+W.Y+W.Z-1.);
                    P[0]=FVector3f(Root);
                    for (int32 K=1; K<4; ++K)
                    {
                        const FVector D(Offset[3*J+K-1]);
                        P[K]=FVector3f(Root+D.X*X+D.Y*Y+D.Z*Z);
                    }
                    const float R=Radius[J];
                    const float Radii[4]={R,.95f*R,.62f*R,.1f*R};
                    Hair.Draw(I,P,Radii,LocalEye);
                }
            });
            Hair.Upload();
        }
    };


    // A pair of GPU kernels deforms skin and grows the bound ribbons. The
    // procedural components only supply immutable topology, pigment, rest-space
    // coordinates and an atlas address. No per-frame mesh uploads or readbacks.
    struct FCoatGPU
    {
        FSquirrelCoatCompute Solver;
        UTextureRenderTarget2D* Atlas=nullptr;
        bool bHistory=false;

        static FBox PoseBounds(const FArm& Arm)
        {
            // Skinning is a convex combination, so transformed support boxes
            // per joint enclose all authored poses and all linear in-betweens.
            FBox Support[Bones];
            for (FBox& B : Support)
                B.Init();
            for (int32 I=0; I<Arm.Rest.Num(); ++I)
                for (int32 J=I*Influences; J<(I+1)*Influences && Arm.Weight[J]>0.f; ++J)
                    Support[Arm.Joint[J]] += FVector(Arm.Rest[I]);
            FBox Bounds(ForceInit);
            for (int32 B=0; B<Bones; ++B)
            {
                const FBox& Box=Support[B];
                if (!Box.IsValid)
                    continue;
                for (int32 C=0; C<8; ++C)
                {
                    const FVector Corner(C&1 ? Box.Min.X : Box.Max.X,C&2 ? Box.Min.Y : Box.Max.Y,C&4 ? Box.Min.Z : Box.Max.Z);
                    for (int32 K=B; K<Arm.Animation.Num(); K+=Bones)
                        Bounds+=Arm.Animation[K].Apply(Corner);
                }
            }
            return Bounds.ExpandBy(.02);
        }

        static void Register(FGeometry& Geo,UProceduralMeshComponent* Mesh,UMaterialInterface* Mat,
                             int32 First,const FBox& Bounds)
        {
            FProcMeshSection Section;
            Section.SectionLocalBox=Bounds;
            Section.ProcIndexBuffer.Reserve(Geo.Indices.Num());
            for (int32 I : Geo.Indices)
                Section.ProcIndexBuffer.Add(uint32(I));
            Section.ProcVertexBuffer.SetNum(Geo.P.Num());
            for (int32 I=0; I<Geo.P.Num(); ++I)
            {
                auto& V=Section.ProcVertexBuffer[I];
                V.Position=Geo.P[I];
                V.Normal=Geo.N[I];
                V.Tangent=Geo.Tangents[I];
                V.Color=Geo.RGB[I];
                V.UV0=Geo.UV[I];
                if (Geo.UV1.Num())
                    V.UV1=Geo.UV1[I];
                V.UV2=FVector2D((I+First)&1023,(I+First)>>10);
            }
            Mesh->SetMaterial(0,Mat);
            // The DXR proxy of a procedural mesh only contains its rest pose.
            // Raster shadow maps evaluate displacement with the base pass.
            Mesh->SetVisibleInRayTracing(false);
            Mesh->SetAffectDynamicIndirectLighting(false);
            Mesh->SetProcMeshSection(0,Section);
            Mesh->RegisterComponent();
            Geo.UV.Empty();
            Geo.UV1.Empty();
            Geo.RGB.Empty();
            Geo.P.Empty();
            Geo.N.Empty();
            Geo.Tangents.Empty();
            Geo.Indices.Empty();
        }

        static void StaticPoint(FGeometry& Geo,int32 I,const FVector& P)
        {
            Geo.P[I]=P-FVector(0.,.001,0.);
            Geo.P[I+1]=P+FVector(0.,.001,0.);
            Geo.N[I]=Geo.N[I+1]=FVector::UpVector;
        }

        bool Build(AActor& Owner,FArm* Arms,FFreeHair& Tail,FFreeHair& Body,FString& Error)
        {
            const int32 V=Arms[0].Rest.Num(), Count=Arms[0].Hair.Count;
            if (Arms[1].Rest.Num()!=V || Arms[1].Hair.Count!=Count || V>31784 ||
                Tail.Ribbons.Points!=6 || Body.Ribbons.Points!=4 ||
                Tail.Ribbons.Count>15000 || Body.Ribbons.Count>11320)
            {
                Error=TEXT("Unsupported coat topology");
                return false;
            }
            auto* Digits=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Experiments/SquirrelView/M_DigitsLive.M_DigitsLive"));
            auto* Fuzz=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Experiments/SquirrelView/M_FurLive.M_FurLive"));
            if (!Digits || !Fuzz)
            {
                Error=TEXT("Run Animal/build_live.py before enabling the GPU rig");
                return false;
            }
            TArray<FVector4f> Vertices,Hair,Free;
            Vertices.Reserve(8*V);
            Hair.Reserve(10*Count);
            for (int32 Side=0; Side<2; ++Side)
            {
                FArm& A=Arms[Side];
                for (int32 I=0; I<V; ++I)
                    A.Skin.P[I]=FVector(A.Rest[I]);
                A.Normals();
                for (int32 I=0; I<V; ++I)
                {
                    const uint8* J=A.Joint.GetData()+I*Influences;
                    const float* W=A.Weight.GetData()+I*Influences;
                    const float Residual=float(double(W[0])+W[1]+W[2]+W[3]+W[4]-1.);
                    Vertices.Emplace(A.Rest[I],W[4]);
                    Vertices.Emplace(FVector3f(A.Skin.N[I]),Residual);
                    Vertices.Emplace(J[0],J[1],J[2],J[3]+32*J[4]);
                    Vertices.Emplace(W[0],W[1],W[2],W[3]);
                }
                for (int32 I=0; I<Count; ++I)
                {
                    const int32 J=I*A.Hair.Stride;
                    const int32* Tri=A.Skin.Indices.GetData()+A.Face[J]*3;
                    const FVector3f Ba=A.Barycentric[J];
                    Hair.Emplace(Tri[0]+V*Side,Tri[1]+V*Side,Tri[2]+V*Side,A.Radius[J]*A.Hair.Scale);
                    Hair.Emplace(Ba,float(double(Ba.X)+Ba.Y+Ba.Z-1.));
                    for (int32 K=0; K<3; ++K)
                        Hair.Emplace(A.Offset[J*3+K],0.f);
                    for (int32 K=0; K<4; ++K)
                        StaticPoint(A.Hair.Geo,8*I+2*K,A.Skin.P[Tri[0]]+FVector(.014*K,0.,0.));
                }
            }
            for (FFreeHair* Layer:{&Tail,&Body})
            {
                FRibbons& R=Layer->Ribbons;
                for (int32 I=0; I<R.Count; ++I)
                    for (int32 K=0; K<R.Points; ++K)
                    {
                        const int32 J=I*R.Stride*R.Points+K;
                        Free.Emplace(Layer->Points[J],Layer->Radii[J]*R.Scale);
                        StaticPoint(R.Geo,2*(I*R.Points+K),FVector(Layer->Points[J]));
                    }
            }
            const int32 Total=V*2+Count*16+Free.Num()*2;
            Atlas=NewObject<UTextureRenderTarget2D>(&Owner,NAME_None,RF_Transient);
            Atlas->AddressX=Atlas->AddressY=TA_Clamp;
            Atlas->Filter=TF_Nearest;
            Atlas->bSupportsUAV=true;
            Atlas->ClearColor=FLinearColor::Black;
            Atlas->InitCustomFormat(1024,FMath::DivideAndRoundUp(Total,1024)*3,PF_A32B32G32R32F,true);
            Atlas->UpdateResourceImmediate(true);

            if (!Solver.Initialize(MoveTemp(Vertices),MoveTemp(Hair),MoveTemp(Free),Error))
                return false;

            auto* Pads=UMaterialInstanceDynamic::Create(Digits,&Owner);
            auto* Coat=UMaterialInstanceDynamic::Create(Fuzz,&Owner);
            Pads->SetTextureParameterValue(TEXT("PoseAtlas"),Atlas);
            Coat->SetTextureParameterValue(TEXT("PoseAtlas"),Atlas);
            for (int32 Side=0; Side<2; ++Side)
            {
                FArm& A=Arms[Side];
                const FBox Bounds=PoseBounds(A);
                float Reach2=0, Radius=0;
                for (const FVector3f& D : A.Offset)
                    Reach2=FMath::Max(Reach2,D.SizeSquared());
                for (float R : A.Radius)
                    Radius=FMath::Max(Radius,R*A.Hair.Scale);
                const FBox FurBounds=Bounds.ExpandBy(FMath::Sqrt(Reach2)+Radius);
                Register(A.Skin,A.Mesh,Pads,V*Side,Bounds);
                Register(A.Hair.Geo,A.Hair.Mesh,Coat,V*2+8*Count*Side,FurBounds);
                UE_LOG(LogTemp,Display,TEXT("SQUIRREL_GPU_BOUNDS arm=%d size_cm=%s"),Side,*FurBounds.GetSize().ToString());
            }
            int32 Offset=V*2+Count*16;
            for (FFreeHair* Layer:{&Tail,&Body})
            {
                auto* Mesh=Layer->Ribbons.Mesh;
                Mesh->SetVisibility(false);
                Mesh->SetCastHiddenShadow(false);
                float Padding=.005f;
                for (float R : Layer->Radii)
                    Padding=FMath::Max(Padding,Layer->Ribbons.Scale*R+.005f);
                const FBox Bounds=FBox(Layer->Ribbons.Geo.P).ExpandBy(Padding);
                Register(Layer->Ribbons.Geo,Mesh,Coat,Offset,Bounds);
                Layer->bGPU=true;
                Offset+=Layer->Ribbons.Count*Layer->Ribbons.Points*2;
            }
            UE_LOG(LogTemp,Display,TEXT("SQUIRREL_GPU_READY vertices=%d atlas=%dx%d poseBytes=%d"),
                   Total,Atlas->SizeX,Atlas->SizeY,126*int32(sizeof(FVector4f)));
            return true;
        }

        bool Animate(FArm* Arms, const FSample& S, const FVector& Eye, const FTransform& Relocate,
                     const FFreeHair& Tail, const FFreeHair& Body, FString& Error)
        {
            FVector4f Motion[126];
            auto Basis=[&](int32 Index,const FTransform& Transform,const FVector& Pivot,bool Shadow)
            {
                const FQuat Rotation=Transform.GetRotation().Inverse();
                Motion[Index]=FVector4f(FVector3f(Rotation.GetAxisX()),float(Pivot.X));
                Motion[Index+1]=FVector4f(FVector3f(Rotation.GetAxisY()),float(Pivot.Y));
                Motion[Index+2]=FVector4f(FVector3f(Rotation.GetAxisZ()),float(Pivot.Z));
                Motion[Index+3]=FVector4f(FVector3f(Shadow ?
                    Transform.InverseTransformVector(FVector(.72987,-.51106,.45399)*100000.) :
                    Transform.InverseTransformPosition(Eye)),0.f);
            };
            for (int32 Side=0; Side<2; ++Side)
            {
                FArm& A=Arms[Side];
                const FVector Anchor(FMath::Lerp(A.Origin[S.A],A.Origin[S.B],S.T));
                const FTransform Wrist(Relocate.GetRotation(),Relocate.TransformPosition(Anchor));
                A.Mesh->SetWorldTransform(Wrist);
                A.Hair.Mesh->SetWorldTransform(Wrist);
                for (int32 I=0; I<Bones; ++I)
                {
                    const FBone& X=A.Animation[S.A*Bones+I];
                    const FBone& Y=A.Animation[S.B*Bones+I];
                    const int32 B=Side*58+3*I;
                    Motion[B]=FMath::Lerp(FVector4f(X.RowX,X.X),FVector4f(Y.RowX,Y.X),S.T);
                    Motion[B+1]=FMath::Lerp(FVector4f(X.RowY,X.Y),FVector4f(Y.RowY,Y.Y),S.T);
                    Motion[B+2]=FMath::Lerp(FVector4f(X.RowZ,X.Z),FVector4f(Y.RowZ,Y.Z),S.T);
                }
                Basis(Side*58+54,Wrist,Anchor,false);
            }
            Motion[116]=FVector4f(Arms[0].Rest.Num(),Arms[0].Hair.Count,Tail.Ribbons.Count,Body.Ribbons.Count);
            Basis(117,Tail.Ribbons.Mesh->GetComponentTransform(),FVector::ZeroVector,false);
            Basis(121,Body.Ribbons.Mesh->GetComponentTransform(),FVector::ZeroVector,true);
            Motion[125]=FVector4f(bHistory?1.f:0.f,Tail.bActive?1.f:0.f,Body.bActive?1.f:0.f,0.f);
            if (!Solver.Animate(Atlas,MakeArrayView(Motion),Error))
                return false;
            bHistory=true;
            return true;
        }
    };

    static URectLightComponent* Fill(AActor& Owner, FName Name, float Width, float Height,
                                    const FLinearColor& Color, const FLight& Key, float Scale)
    {
        URectLightComponent* Light = NewPart<URectLightComponent>(Owner, Name);
        Light->SetIntensityUnits(ELightUnits::Lumens);
        Light->SetLightColor(Color);
        // Equal-area approximation of the two elliptical bounce lights in extras.py.
        Light->SetSourceWidth(Width*.886226925f);
        Light->SetSourceHeight(Height*.886226925f);
        Light->SetAttenuationRadius(150.f);
        Light->SetIntensity(Scale*Key.Flux);
        Light->SetWorldLocationAndRotation(FVector(Key.P), FVector(Key.Direction).Rotation());
        Light->SetVolumetricScatteringIntensity(0.f);
        Light->SetSpecularScale(0.f);
        Light->RegisterComponent();
        return Light;
    }
}

struct FSquirrelAnimal::FData
{
    TWeakObjectPtr<AActor> Host;
    SquirrelCast::FArm Arms[2];
    TUniquePtr<SquirrelCast::FCoatGPU> GPU;
    SquirrelCast::FFreeHair Tail, Body;
    TArray<SquirrelCast::FRigid> Rigid;
    SquirrelCast::FTrack SourceBody;
    TArray<SquirrelCast::FLight> BibTrack;
    URectLightComponent* Bib=nullptr;
    float BibScale=1.f;

    void PoseLimbs(const SquirrelCast::FSample& Pose,const FVector& Eye,const FTransform& Relocate)
    {
        if (GPU)
        {
            FString Error;
            if (!GPU->Animate(Arms,Pose,Eye,Relocate,Tail,Body,Error))
                UE_LOG(LogTemp,Error,TEXT("SQUIRREL_GPU_FAILED %s"),*Error);
            return;
        }
        for (SquirrelCast::FArm& Arm : Arms)
            Arm.Update(Pose,Eye,Relocate);
    }

    bool ReadBody()
    {
        // extras.body() keeps the authored body rotation even when its shadow
        // is parked underground. Replace only its origin with the tracked eye.
        SourceBody.Keys=Rigid[3].Keys;
        const TCHAR* Names[]={TEXT("camera_open.csv"),TEXT("camera.csv"),TEXT("camera_close.csv")};
        const FString Folder=FPaths::ProjectDir()/TEXT("Experiments/SquirrelView/Optics");
        for (int32 J=0; J<3; ++J)
        {
            TArray<FString> Lines;
            if (!FFileHelper::LoadFileToStringArray(Lines,*(Folder/Names[J])) || Lines.Num()!=SquirrelCast::Frames+1)
                return false;
            for (int32 I=0; I<SquirrelCast::Frames; ++I)
            {
                TArray<FString> Row;
                Lines[I+1].ParseIntoArray(Row,TEXT(","),false);
                if (Row.Num()!=15 || FCString::Atoi(*Row[0])!=I)
                    return false;
                SourceBody.Keys[I*3+J].P = FVector3f(FCString::Atof(*Row[1]),FCString::Atof(*Row[2]),FCString::Atof(*Row[3]));
            }
        }
        return true;
    }

    void UpdateBib(float Frame, const FTransform& Relocate, bool bEnabled)
    {
        const auto& Light=BibTrack[FMath::Clamp(FMath::RoundToInt(Frame),0,SquirrelCast::Frames-1)];
        const float Flux=bEnabled ? BibScale*Light.Flux : 0.f;
        if (Flux>0.f)
            Bib->SetWorldLocationAndRotation(Relocate.TransformPosition(FVector(Light.P)),
                Relocate.TransformVectorNoScale(FVector(Light.Direction)).Rotation());
        Bib->SetIntensity(Flux);
    }

    bool Load(SquirrelCast::FReader& Reader, AActor& Owner, UMaterialInterface* Skin, UMaterialInterface* Fur,
              UMaterialInterface* Leaf)
    {
        using namespace SquirrelCast;
        int32 SampleCount, ObjectCount;
        if (!Reader.Magic() || !Reader.Integer(SampleCount,Samples,Samples) ||
            !Reader.Integer(ObjectCount,Objects,Objects))
            return false;

        const bool bLive=!FParse::Param(FCommandLine::Get(),TEXT("SquirrelCapture"));
        // Real-time playback draws a fixed, deterministic subset. Use the
        // same roots for the whole sequence to prevent sparkling on movement.
        const bool bWantGPU=bLive && !FParse::Param(FCommandLine::Get(),TEXT("SquirrelCPU")) &&
            !FParse::Param(FCommandLine::Get(),TEXT("SquirrelPlainPaws")) &&
            !FParse::Param(FCommandLine::Get(),TEXT("SquirrelFurHair"));
        int32 Step=bLive ? (bWantGPU ? 3 : 10) : 1;
        float Width=bLive ? (bWantGPU ? .96f : 2.2f) : 1.f, MouthScale=1.f;
        FParse::Value(FCommandLine::Get(), TEXT("SquirrelFurStep="), Step);
        FParse::Value(FCommandLine::Get(), TEXT("SquirrelFurWidth="), Width);
        FParse::Value(FCommandLine::Get(), TEXT("SquirrelMouth="), MouthScale);
        FParse::Value(FCommandLine::Get(), TEXT("SquirrelBib="), BibScale);
        Step=FMath::Clamp(Step,1,64);
        Width=FMath::Clamp(Width,.1f,5.f);

        UMaterialInterface* Nut=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Experiments/SquirrelView/Forest/MI_Nut.MI_Nut"));
        UMaterialInterface* Cup=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Experiments/SquirrelView/Forest/MI_Cup.MI_Cup"));
        if (!Nut || !Cup || !Skin || !Fur || !Leaf)
        {
            UE_LOG(LogTemp, Error, TEXT("SquirrelView: Missing actor materials. Check skin, coat, leaf, nut and cup assets."));
            return false;
        }
        UMaterialInterface* Materials[]={Skin,Skin,Nut,Cup,Leaf};
        Host = &Owner;
        UMaterialInterface* Paw=Skin;
        if (!FParse::Param(FCommandLine::Get(),TEXT("SquirrelPlainPaws")))
            Paw=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Experiments/SquirrelView/M_Digits.M_Digits"));
        if (!Paw || !Arms[0].Load(Reader,Owner,Paw,Fur,true,Step,Width) ||
            !Arms[1].Load(Reader,Owner,Paw,Fur,false,Step,Width) ||
            !Tail.Load(Reader,Owner,Fur,false,Step,Width) || !Body.Load(Reader,Owner,Skin,true,Step,Width))
            return false;
        Rigid.SetNum(ObjectCount);
        for (FRigid& Object : Rigid)
            if (!Object.Load(Reader,Owner,Materials))
                return false;
        if (!ReadBody())
            return false;
        FLight Mouth;
        if (!Reader.Read(&Mouth,sizeof(FLight)) || !Reader.Array(BibTrack,Frames) ||
            !Reader.Magic() || Reader.Left != 0)
            return false;
        if (bWantGPU)
        {
            FString Error;
            GPU=MakeUnique<FCoatGPU>();
            if (!GPU->Build(Owner,Arms,Tail,Body,Error))
            {
                UE_LOG(LogTemp,Warning,TEXT("SQUIRREL_GPU_FALLBACK %s"),*Error);
                GPU.Reset();
            }
        }
        Fill(Owner, TEXT("HollowFill"), 10.5f,8.5f,FLinearColor(.93f,.97f,1.f),Mouth,MouthScale);
        Bib = Fill(Owner, TEXT("WhiteBib"),7.f,9.2f,FLinearColor(1.f,.85f,.66f),BibTrack[0],BibScale);
        UE_LOG(LogTemp, Display, TEXT("SquirrelView: %s, strand axis %s."), *Fur->GetName(),
               Arms[0].Hair.bHairModel ? TEXT("Z") : TEXT("X"));
        UE_LOG(LogTemp, Display, TEXT("SquirrelView: %d forelimb, %d tail and %d silhouette curves. %d rigid tracks, %d samples. Fur stride %d, width %.2f."),
               Arms[0].Hair.Count+Arms[1].Hair.Count,Tail.Ribbons.Count,Body.Ribbons.Count,
               ObjectCount,SampleCount,Step,Width);
        return true;
    }
};

bool FSquirrelAnimal::Initialize(AActor& Owner, UMaterialInterface* TwoSidedVertexColor,
                                 UMaterialInterface* Fur, UMaterialInterface* Leaf)
{
    if (Data)
        return Data->Host.Get() == &Owner;
    const FString Path=FPaths::ProjectDir()/TEXT("Experiments/SquirrelView/Animal/Animal.bin");
    TArray<uint8> Bytes;
    if (!FFileHelper::LoadFileToArray(Bytes,*Path))
    {
        UE_LOG(LogTemp,Error,TEXT("SquirrelView: failed to open %s."),*Path);
        return false;
    }
    SquirrelCast::FReader Reader(Bytes);
    TSharedPtr<FData> Loaded=MakeShared<FData>();
    if (!Loaded->Load(Reader,Owner,TwoSidedVertexColor,Fur,Leaf))
    {
        UE_LOG(LogTemp,Error,TEXT("SquirrelView: failed to initialize %s at byte %lld. Restore Animal.bin from the repository or run export_animal.py."),
               *Path,int64(Bytes.Num())-Reader.Left);
        return false;
    }
    Data=MoveTemp(Loaded);
    return true;
}

void FSquirrelAnimal::SetFrame(float Frame, FVector Eye)
{
    if (!Data || !Data->Host.IsValid())
        return;
    const SquirrelCast::FSample Sample(Frame);
    for (SquirrelCast::FRigid& Object : Data->Rigid)
        Object.Update(Sample);
    Data->Tail.Update(Sample,Eye);
    Data->Body.Update(Sample,Eye);
    Data->PoseLimbs(Sample,Eye,FTransform::Identity);

    Data->UpdateBib(Frame,FTransform::Identity,true);
}

FTransform FSquirrelAnimal::GetSourceBody(float Frame) const
{
    FTransform Pose=FTransform::Identity;
    if (Data)
        Data->SourceBody.At(SquirrelCast::FSample(Frame),Pose);
    return Pose;
}

FTransform FSquirrelAnimal::GetAcorn(float Frame) const
{
    FTransform Pose=FTransform::Identity;
    if (Data && !Data->Rigid[0].At(SquirrelCast::FSample(Frame),Pose))
        Data->Rigid[0].At(SquirrelCast::FSample(0.f),Pose);
    return Pose;
}

void FSquirrelAnimal::SetGamePose(float PoseFrame, FVector Eye, const FTransform& Relocate,
    ESquirrelAcornState Acorn, const FTransform& AcornWorld, float WorldFrame)
{
    if (!Data || !Data->Host.IsValid())
        return;
    const SquirrelCast::FSample Pose(PoseFrame), World(WorldFrame);
    // The source uses three surfaces on a single rigid nut. In gameplay its
    // visibility and world position must survive changes to locomotion clips.
    const bool bHeld=Acorn==ESquirrelAcornState::Held;
    const FTransform Nut=bHeld ? GetAcorn(PoseFrame)*Relocate : AcornWorld;
    for (int32 I=0; I<3; ++I)
        Data->Rigid[I].Place(Acorn!=ESquirrelAcornState::Hidden,Nut);

    const FTransform Body=GetSourceBody(PoseFrame)*Relocate;
    Data->Rigid[3].Place(true,Body);
    Data->Body.Place(true,Body,Eye);
    for (int32 I=4; I<9; ++I)
        Data->Rigid[I].Update(World);
    for (int32 I=9; I<Data->Rigid.Num(); ++I)
        Data->Rigid[I].Flutter(World);

    FTransform Tail;
    const bool bTail=Data->Tail.At(Pose,Tail);
    Data->Tail.Place(bTail,bTail ? Tail*Relocate : FTransform::Identity,Eye);
    Data->PoseLimbs(Pose,Eye,Relocate);
    Data->UpdateBib(PoseFrame,Relocate,bHeld);
}

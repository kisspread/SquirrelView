#pragma once

// A read-only squirrel-scale collision scene. The data comes from build_contact.py.
// Keeping the numerical core independent of UObject also lets the standalone
// tests exercise the same code as a running UE game, at several tick rates.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace SquirrelContact
{
using UInt = std::uint32_t;
constexpr float Pi = 3.141592654f;
constexpr float Deg = Pi / 180.f;
constexpr int Home = -1, None = -2;

inline float Clamp(float A, float Lo, float Hi) { return std::max(Lo, std::min(A,Hi)); }
inline float Mix(float A, float B, float K) { return A+(B-A)*K; }
inline float Smooth(float A, float B, float X)
{
    const float T = Clamp((X-A)/(B-A),0.f,1.f);
    return T*T*(3.f-2.f*T);
}
inline float Sq(float X) { return X*X; }

struct V
{
    float X=0, Y=0, Z=0;
    V operator+(V B) const { return {X+B.X,Y+B.Y,Z+B.Z}; }
    V operator-(V B) const { return {X-B.X,Y-B.Y,Z-B.Z}; }
    V operator*(float K) const { return {X*K,Y*K,Z*K}; }
    float Dot(V B) const { return X*B.X+Y*B.Y+Z*B.Z; }
    V Cross(V B) const { return {Y*B.Z-Z*B.Y,Z*B.X-X*B.Z,X*B.Y-Y*B.X}; }
    V XY() const { return {X,Y,0}; }
    float Length() const { return std::sqrt(Dot(*this)); }
    V Unit() const { return *this*(1.f/std::max(1.e-8f,Length())); }
};
constexpr V ZAxis{0,0,1};
inline V Dir(float Angle) { return {std::cos(Angle),std::sin(Angle),0}; }
inline V Mix(V A,V B,float T) { return A+(B-A)*T; }
inline V Approach(V From,V To,float MaxStep)
{
    const V D = To-From;
    return From+D*std::min(1.f,MaxStep/std::max(1.e-8f,D.Length()));
}

struct Bytes
{
    const unsigned char* Data;
    std::size_t Left;
    bool Copy(void* Target,std::size_t Count)
    {
        if (Count>Left) return false;
        std::memcpy(Target,Data,Count);
        Data+=Count;
        Left-=Count;
        return true;
    }
    template<class T> bool Array(std::vector<T>& Dest,UInt Limit=1000000)
    {
        UInt Count=0;
        if (!Copy(&Count,4) || Count<2 || Count>Limit || Left<sizeof(T)*Count) return false;
        Dest.resize(Count);
        return Copy(Dest.data(),sizeof(T)*Count);
    }
};

inline std::size_t Bracket(const std::vector<float>& Knots,float X)
{
    const auto It = std::upper_bound(Knots.begin()+1,Knots.end()-1,X);
    return std::size_t(It-Knots.begin()-1);
}
inline float Fraction(const std::vector<float>& Knots,std::size_t A,float X)
{
    return Clamp((X-Knots[A])/(Knots[A+1]-Knots[A]),0,1);
}

struct GroundGrid
{
    std::vector<float> X,Y,Z;
    bool Load(Bytes& Source)
    {
        return Source.Array(X,2048)&&Source.Array(Y,2048)&&Source.Array(Z)&&
               X.size()*Y.size()==Z.size()&&std::is_sorted(X.begin(),X.end())&&std::is_sorted(Y.begin(),Y.end());
    }
    bool Contains(V P) const
    {
        return P.X>=X.front()&&P.X<=X.back()&&P.Y>=Y.front()&&P.Y<=Y.back();
    }
    float Height(V P) const
    {
        const auto I=Bracket(X,P.X), J=Bracket(Y,P.Y);
        const auto A=I*Y.size()+J, B=A+Y.size();
        const float T=Fraction(Y,J,P.Y);
        return Mix(Mix(Z[A],Z[A+1],T),Mix(Z[B],Z[B+1],T),Fraction(X,I,P.X));
    }
};

struct Profile
{
    V Center;
    float Radius, Top, Bottom;
    float Height(float Side) const
    {
        const float U=Clamp(Side/Radius,-.97f,.97f);
        return Center.Z+(Top-Center.Z)*std::sqrt(1-U*U);
    }
};
inline Profile Between(const Profile& A,const Profile& B,float T)
{
    return {Mix(A.Center,B.Center,T), Mix(A.Radius,B.Radius,T),Mix(A.Top,B.Top,T),Mix(A.Bottom,B.Bottom,T)};
}

struct Ring { V Center; float Radius; };
struct Bounds
{
    V Lo,Hi;
    bool Intersects(V Start,V Inv,float Limit) const
    {
        const float Ax=(Lo.X-Start.X)*Inv.X,Bx=(Hi.X-Start.X)*Inv.X;
        const float Ay=(Lo.Y-Start.Y)*Inv.Y,By=(Hi.Y-Start.Y)*Inv.Y;
        const float Az=(Lo.Z-Start.Z)*Inv.Z,Bz=(Hi.Z-Start.Z)*Inv.Z;
        const float Near=std::max({0.f,std::min(Ax,Bx),std::min(Ay,By),std::min(Az,Bz)});
        const float Far=std::min({Limit,std::max(Ax,Bx),std::max(Ay,By),std::max(Az,Bz)});
        return Near<=Far;
    }
};
struct Node { Bounds Box; UInt First,Count,Escape; };
struct Triangle { UInt A,B,C; };
static_assert(sizeof(Node)==36 && sizeof(Profile)==24 && sizeof(Ring)==16 && sizeof(Triangle)==12);

struct Stem
{
    std::vector<Ring> Rings;
    Bounds Box;
    bool Load(Bytes& Source)
    {
        if (!Source.Array(Rings,128)) return false;
        Box.Lo=Box.Hi=Rings[0].Center;
        float Previous=-1.e9f;
        for (const Ring& R : Rings)
        {
            if (R.Center.Z<=Previous || R.Radius<=0) return false;
            Box.Lo.X=std::min(Box.Lo.X,R.Center.X-R.Radius);
            Box.Lo.Y=std::min(Box.Lo.Y,R.Center.Y-R.Radius);
            Box.Hi.X=std::max(Box.Hi.X,R.Center.X+R.Radius);
            Box.Hi.Y=std::max(Box.Hi.Y,R.Center.Y+R.Radius);
            Previous=Box.Hi.Z=R.Center.Z;
        }
        return true;
    }
    Ring At(float H) const
    {
        auto B=std::upper_bound(Rings.begin()+1,Rings.end()-1,H,[](float X,const Ring& R){return X<R.Center.Z;});
        const auto A=B-1;
        const float T=Clamp((H-A->Center.Z)/(B->Center.Z-A->Center.Z),0,1);
        return {Mix(A->Center,B->Center,T),Mix(A->Radius,B->Radius,T)};
    }
    // Ray vs a chain of tapered sections. Each section has two horizontal rings.
    bool Trace(V Start,V Direction,float& Limit) const
    {
        bool Hit=false;
        for (std::size_t I=1; I<Rings.size(); ++I)
        {
            const Ring& A=Rings[I-1];
            const Ring& B=Rings[I];
            const float Dh=B.Center.Z-A.Center.Z;
            const V Slope=(B.Center-A.Center)*(1/Dh);
            const float Taper=(B.Radius-A.Radius)/Dh;
            const float Dz=Start.Z-A.Center.Z;
            const V D=Direction-Slope*Direction.Z;
            const V P=Start-A.Center-Slope*Dz;
            const float R=A.Radius+Taper*Dz, K=Taper*Direction.Z;
            const float Q=D.Dot(D)-K*K, W=P.Dot(D)-R*K, C=P.Dot(P)-R*R;
            const float Det=W*W-Q*C;
            if (Det<0 || std::abs(Q)<1.e-12f) continue;
            const float Root=std::sqrt(Det);
            for (float T : {(-W-Root)/Q,(-W+Root)/Q})
            {
                const float H=Dz+Direction.Z*T;
                if (T>.001f && T<Limit && H>=0 && H<=Dh) { Hit=true; Limit=T; }
            }
        }
        return Hit;
    }
};

struct Scene
{
    GroundGrid Far,Near,Fine,LeafBed;
    std::vector<float> Heights,Radii;
    std::vector<Profile> Lines[3];
    std::vector<Stem> Trees;
    std::vector<Triangle> Faces;
    std::vector<V> Vertices;
    std::vector<Node> Nodes;
    std::vector<std::vector<int>> Bins;
    V Acorn,Nest;
    static constexpr int Width=108;
    static int Bin(float Coord)
    {
        return int(Clamp(std::floor(Coord/400.f)+Width/2,0,Width-1));
    }
    const std::vector<int>& Nearby(V P) const { return Bins[Bin(P.X)+Width*Bin(P.Y)]; }

    bool Load(const unsigned char* Data,std::size_t Size)
    {
        char Id[8];
        Bytes Source{Data,Size};
        if (!Source.Copy(Id,8)||std::memcmp(Id,"SQCOL004",8) ||
            !Source.Copy(&Acorn,sizeof(V)) || !Source.Copy(&Nest,sizeof(V)) ||
            !Far.Load(Source)||!Near.Load(Source)||!Fine.Load(Source)||
            !Source.Array(Heights)||!Source.Array(Radii)||Radii.size()!=Heights.size()*160) return false;
        for (auto& Line : Lines)
            if (!Source.Array(Line,4096)) return false;
        UInt Count=0;
        if (!Source.Copy(&Count,4) || Count==0 || Count>10000) return false;
        Trees.resize(Count);
        Bins.clear();
        Bins.resize(Width*Width);
        for (UInt I=0; I<Count; ++I)
        {
            if (!Trees[I].Load(Source)) return false;
            const auto& B=Trees[I].Box;
            for (int X=Bin(B.Lo.X-40); X<=Bin(B.Hi.X+40); ++X)
                for (int Y=Bin(B.Lo.Y-40); Y<=Bin(B.Hi.Y+40); ++Y)
                    Bins[X+Y*Width].push_back(int(I));
        }
        if (!Source.Array(Vertices)||!Source.Array(Faces)||!Source.Array(Nodes)||!LeafBed.Load(Source)||Source.Left) return false;
        for (const Triangle& F:Faces)
            if (std::max({F.A,F.B,F.C})>=Vertices.size()) return false;
        for (std::size_t I=0; I<Nodes.size(); ++I)
        {
            const Node& N=Nodes[I];
            if (N.Escape<=I || N.Escape>Nodes.size() || std::size_t(N.First)+N.Count>Faces.size()) return false;
        }
        return true;
    }
    float Soil(V P) const
    {
        const float Base=Fine.Contains(P)? Fine.Height(P) : Near.Contains(P)? Near.Height(P) : Far.Height(P);
        const float D=std::sqrt(Sq(P.X-400)+Sq(P.Y+100));
        const float Outside=2.8f*Smooth(440,610,D)*(1.f-Smooth(4300,4500,D));
        return Base+std::max(Outside,LeafBed.Contains(P)?LeafBed.Height(P):0.f);
    }
    float HomeRadius(float Angle,float H) const
    {
        const float Index=Angle*(80.f/Pi);
        const float T=Index-std::floor(Index);
        const int I=(int(std::floor(Index))%160+160)%160;
        const std::size_t A=Bracket(Heights,H);
        const auto Value=[&](std::size_t J) {return Mix(Radii[J*160+I],Radii[J*160+(I+1)%160],T);};
        return Mix(Value(A),Value(A+1),Fraction(Heights,A,H));
    }
    Ring TreeAt(int Index,float Angle,float H) const
    {
        if (Index==Home) return {{0,0,H},HomeRadius(Angle,H)};
        return Trees[Index].At(H);
    }
    Profile Branch(int Index,float X) const
    {
        const auto& P=Lines[Index];
        const auto B=std::upper_bound(P.begin()+1,P.end()-1,X,[](float A,const Profile& S){return A<S.Center.X;});
        const auto A=B-1;
        return Between(*A,*B,Clamp((X-A->Center.X)/(B->Center.X-A->Center.X),0,1));
    }
    bool Log(V P,Profile& Shape,float& Distance) const
    {
        if (P.X<125||P.X>260||P.Y< -194||P.Y>80) return false;
        const auto& Line=Lines[2];
        float Best=Sq(18.f);
        for (std::size_t I=1; I<Line.size(); ++I)
        {
            const V D=(Line[I].Center-Line[I-1].Center).XY();
            const V R=(P-Line[I-1].Center).XY();
            const float T=Clamp(D.Dot(R)/std::max(D.Dot(D),1.e-8f),0,1);
            const V Sep=R-D*T;
            const float Score=Sep.Dot(Sep);
            if (Score<Best)
            {
                Best=Score;
                Shape=Between(Line[I-1],Line[I],T);
            }
        }
        Distance=std::sqrt(Best);
        return Best<Sq(18.f);
    }
    bool NearTrace(V Start,V D,V Inv,float& Limit) const
    {
        bool Hit=false;
        for (std::size_t Index=0; Index<Nodes.size();)
        {
            const Node& N=Nodes[Index];
            if (!N.Box.Intersects(Start,Inv,Limit)) { Index=N.Escape; continue; }
            ++Index;
            for (UInt J=0; J<N.Count; ++J)
            {
                const Triangle& T=Faces[N.First+J];
                const V A=Vertices[T.A];
                const V E=Vertices[T.B]-A, F=Vertices[T.C]-A;
                const V H=D.Cross(F);
                const float Det=E.Dot(H);
                if (std::abs(Det)<1.e-11f) continue;
                const V R=Start-A;
                const float U=R.Dot(H)/Det;
                if (U< -1.e-5f || U>1.00001f) continue;
                const V Q=R.Cross(E);
                const float B=Q.Dot(D)/Det;
                if (B< -1.e-5f || U+B>1.00001f) continue;
                const float Dist=F.Dot(Q)/Det;
                if (Dist>.001f && Dist<Limit) { Limit=Dist; Hit=true; }
            }
        }
        return Hit;
    }
    static V Inverse(V D)
    {
        auto F=[](float X){return std::copysign(1.f/std::max(std::abs(X),1.e-20f),X);};
        return {F(D.X),F(D.Y),F(D.Z)};
    }
    bool Trace(V Start,V D,float& Limit) const
    {
        if (!(Limit>0) || D.Dot(D)<.0001f) return false;
        D=D.Unit();
        const V Inv=Inverse(D);
        bool Hit=NearTrace(Start,D,Inv,Limit);
        if (Limit<30)
        {
            for (int I:Nearby(Start))
                if (Trees[I].Box.Intersects(Start,Inv,Limit) && Trees[I].Trace(Start,D,Limit)) Hit=true;
        }
        else
        {
            for (const Stem& Tree:Trees)
                if (Tree.Box.Intersects(Start,Inv,Limit) && Tree.Trace(Start,D,Limit)) Hit=true;
        }
        // Adaptive marching of the measured height fields with sub-millimetre refinement.
        float T=0,Gap=Start.Z-Soil(Start);
        while (T<Limit && Gap>0)
        {
            const float Prev=T;
            const bool NearbyGround=T<450 && Near.Contains(Start+D*T);
            const float Step=Clamp(.38f*Gap,NearbyGround?.16f:1.4f,NearbyGround?4.f:60.f);
            T=std::min(T+Step,Limit);
            if (T<=Prev) break;
            V P=Start+D*T;
            if (std::abs(P.X)>21000 || std::abs(P.Y)>21000 || P.Z>2200) break;
            Gap=P.Z-Soil(P);
            if (Gap<=0)
            {
                float Left=Prev;
                for (int I=0; I<12; ++I)
                {
                    const float M=.5f*(Left+T);
                    P=Start+D*M;
                    if (P.Z>Soil(P)) Left=M; else T=M;
                }
                Limit=T;
                return true;
            }
        }
        return Hit;
    }
};
}

#pragma once

#include "ContactCore.h"

namespace SquirrelContact
{
enum class Surface { Hollow, Limb, Landing, Floor, Air, Climb, Mantle };

struct Input
{
    float Forward,Right,Yaw;
    bool Sprint,Jump,Grip;
};

struct Player
{
    const Scene& World;
    V Eye,Feet,Up=ZAxis,Forward,Velocity;
    float Yaw=0,Pitch=0;
    bool Landed=false,Jumped=false,OnLog=false;
    Surface Mode=Surface::Hollow;
    V Horizontal;
    float Vertical=0,Regrab=0,Coyote=0,Buffered=0;
    int Tree=None;
    float Azimuth=0,ClimbHeight=0,ClimbDirection=1;
    V CatchEye,CatchUp;
    float CatchTime=0;
    int Crossing=0;
    float MantleTime=0;
    V StartEye,StartUp;
    bool Nested=false;

    explicit Player(const Scene& InWorld): World(InWorld) { Reset(0); }

    bool Branch() const { return Mode==Surface::Limb || Mode==Surface::Landing; }
    bool InHollow() const { return Mode==Surface::Hollow && Feet.X<29.f; }
    bool Climbing() const { return Mode==Surface::Climb || Mode==Surface::Mantle; }
    bool Grounded() const { return Mode!=Surface::Air; }
    bool AtJump() const
    {
        return (Mode==Surface::Limb && Feet.X>=394.f) || (Mode==Surface::Landing && Feet.X<=715.f);
    }

    // Height under the paws, including the dry litter layer and the sloping
    // fallen log. A low crossing can be bounded over, a taller section blocks.
    float FloorAt(V P,bool& Log,bool& Blocked) const
    {
        const float Base=World.Soil(P)+.94f;
        Log=false;
        Blocked=false;
        Profile Shape{};
        float Radius=0;
        if (!World.Log(P,Shape,Radius)) return Base;
        if (Shape.Bottom>P.Z+9 || Shape.Top<Base) return Base;
        const float Edge=Radius-Shape.Radius;
        const float Height=Shape.Top-Base;
        if (Height>9 && P.Z<Shape.Top-6.5f)
        {
            Blocked=Edge<2.65f;
            return Base;
        }
        if (Edge>13) return Base;
        const float Top=Shape.Top+.18f-.64f*std::max(0.f,Edge);
        Log=Edge<=1.0f && Top>Base;
        return std::max(Base,Top);
    }
    float Floor(V P) const
    {
        bool Log,Blocked;
        return FloorAt(P,Log,Blocked);
    }
    void PlaceFloor(V P)
    {
        Mode=Surface::Floor;
        bool Blocked;
        P.Z=FloorAt(P,OnLog,Blocked);
        const V DX{2.6f,0,0}, DY{0,2.6f,0};
        const float Sx=Clamp((Floor(P+DX)-Floor(P-DX))/5.2f,-.6f,.6f);
        const float Sy=Clamp((Floor(P+DY)-Floor(P-DY))/5.2f,-.6f,.6f);
        Up=V{-Sx,-Sy,1}.Unit();
        Feet=P;
        Eye=P+ZAxis*7.55f;
    }
    void PlaceBranch(int Index,float X,float Y)
    {
        Mode=Index==0 ? Surface::Limb : Surface::Landing;
        const Profile Shape=World.Branch(Index,X);
        const float Lat=Clamp(Y-Shape.Center.Y,-.95f*Shape.Radius,.95f*Shape.Radius);
        const float Slope=Clamp((World.Branch(Index,X+2).Top-World.Branch(Index,X-2).Top)*.25f,-.37f,.37f);
        Up=V{-Slope,.38f*Lat/Shape.Radius,1}.Unit();
        Feet={X,Shape.Center.Y+Lat,Shape.Height(Lat)+.12f};
        // Test the displaced bark directly near the centre of the paw pad.
        const V Down{0,0,-1};
        const V Origin{X,Feet.Y,Shape.Top+2.f};
        float Dist=3+Shape.Radius;
        if (World.NearTrace(Origin,Down,Scene::Inverse(Down),Dist))
        {
            const float Contact=Origin.Z-Dist;
            if (std::abs(Feet.Z-Contact)<1.5f)
                Feet.Z=Mix(Feet.Z,Contact+.14f,.52f);
        }
        Eye=Feet+ZAxis*6.17f;
        OnLog=false;
    }
    // A small body can squeeze through the saddle under the gnawed rim.
    // Bound the shoulders on either side and follow the changing floor height.
    void PlaceHollow(float X,float Y)
    {
        Mode=Surface::Hollow;
        X=Clamp(X,1.2f,34.f);
        const float Half=Mix(6.4f,1.95f,Smooth(9.f,23.f,X));
        Y=Clamp(Y,-Half,std::min(3.45f,Half));
        const float Z=653.85f+.62f*Smooth(3,10,X)+2.19f*Smooth(15,23.5f,X)+1.48f*Smooth(25,34,X);
        Eye={X,Y,Z};
        const V Down{0,0,-1};
        float Distance=12.f;
        if (!World.NearTrace(Eye,Down,Scene::Inverse(Down),Distance)) Distance=7.1f;
        Feet=Eye-ZAxis*(Distance-.12f);
        Up=ZAxis;
        OnLog=false;
    }
    void Aim(float Angle)
    {
        if (Climbing()) return;
        const V Drive=Dir(Angle*Deg);
        Forward=(Drive-Up*Drive.Dot(Up)).Unit();
    }
    void Reset(int Checkpoint)
    {
        Landed=Jumped=Nested=OnLog=false;
        Tree=None;
        Crossing=0;
        Vertical=Regrab=Coyote=Buffered=CatchTime=MantleTime=0;
        ClimbDirection=1;
        Horizontal=Velocity=V{};
        const V Hunt=V{216,-152,0}.Unit();
        switch (Checkpoint)
        {
        case 1:
            PlaceBranch(0,40,World.Branch(0,40).Center.Y);
            Yaw=0; Pitch=-14; break;
        case 2:
            PlaceBranch(0,441,World.Branch(0,441).Center.Y);
            Yaw=-2; Pitch=-11; break;
        case 3:
            PlaceBranch(1,697,World.Branch(1,697).Center.Y);
            Yaw=-2; Pitch=-14; break;
        case 4:
            PlaceFloor(V{62,-40,0}+Hunt*18);
            Yaw=std::atan2(Hunt.Y,Hunt.X)/Deg; Pitch=-12; break;
        case 5:
            PlaceFloor(World.Acorn-Hunt*12.4f);
            Yaw=std::atan2(Hunt.Y,Hunt.X)/Deg;
            Pitch=std::atan2(World.Acorn.Z-Eye.Z,12.4f)/Deg; break;
        case 6:
            PlaceFloor(V{77,-54,0});
            Yaw=std::atan2(-Feet.Y,-Feet.X)/Deg; Pitch=12; break;
        default:
            PlaceHollow(10.1f,-1.3f);
            Yaw=0; Pitch=0; break;
        }
        Aim(Yaw);
    }
    float Clearance(int Index,V P,V& Radial) const
    {
        Ring S;
        if (Index==Home)
        {
            if (P.Z>1501) return 1.e9f;
            S=World.TreeAt(Home,std::atan2(P.Y,P.X),P.Z);
        }
        else
        {
            const Stem& StemData=World.Trees[Index];
            if (P.Z>StemData.Box.Hi.Z+1 || P.Z<StemData.Box.Lo.Z-6) return 1.e9f;
            S=StemData.At(P.Z);
        }
        const V Rel=(P-S.Center).XY();
        const float Radius=Rel.Length();
        Radial=Radius>.001f ? Rel*(1.f/Radius) : V{1,0,0};
        return Radius-S.Radius;
    }
    int GripTarget() const
    {
        if (Regrab>0 || Mode==Surface::Hollow || Climbing()) return None;
        const V Point=Feet+ZAxis*4.25f;
        V Radial;
        float Range=Mode==Surface::Landing ? 23.f : 8.6f;
        int Nearest=None;
        if (Sq(Point.X)+Sq(Point.Y)<Sq(140.f))
        {
            // At a flared buttress the feet can reach the oak before the torso.
            float D=Clearance(Home,Point,Radial);
            if (Mode==Surface::Floor && Feet.Z<80)
                D=std::min(D,Clearance(Home,Feet,Radial)+3.1f);
            if (D<Range) { Range=D; Nearest=Home; }
        }
        for (int Index:World.Nearby(Point))
        {
            const float D=Clearance(Index,Point,Radial);
            if (D<Range) { Range=D; Nearest=Index; }
        }
        return Nearest;
    }
    void BlockTrees(V& P)
    {
        auto Push=[&](int Index)
        {
            V Outward;
            const bool Root=Index==Home && P.Z<80.f;
            const float Base=Root && Mode==Surface::Floor ? World.Soil(P)+.94f : P.Z;
            float PushBy=3.4f-Clearance(Index,{P.X,P.Y,Base+4.25f},Outward);
            if (Root)
            {
                // Probe the toe as well as the chest. At ground level a root
                // can project several centimetres beyond the upper bark.
                const V Toe{P.X,P.Y,Base+.1f};
                const float Gap=Clearance(Index,Toe,Outward);
                PushBy=std::max(PushBy,.82f-Gap);
                if (Gap<6.f)
                {
                    const V Inward=Outward*(-1.f);
                    float Span=26;
                    if (World.NearTrace(Toe+Outward*21.f,Inward,Scene::Inverse(Inward),Span))
                        PushBy=std::max(PushBy,21.85f-Span);
                }
            }
            if (PushBy>0)
            {
                P=P+Outward*PushBy;
                Horizontal=Horizontal-Outward*std::min(0.f,Horizontal.Dot(Outward));
            }
        };
        if (Sq(P.X)+Sq(P.Y)<Sq(110.f)) Push(Home);
        for (int I:World.Nearby(P)) Push(I);
        P.X=Clamp(P.X,-20950,20950);
        P.Y=Clamp(P.Y,-20950,20950);
    }
    void Attach(int Index)
    {
        Tree=Index;
        V Radial;
        Clearance(Index,Feet+ZAxis*4.25f,Radial);
        Azimuth=std::atan2(Radial.Y,Radial.X);
        ClimbHeight=Feet.Z+2.8f;
        CatchEye=Eye;
        CatchUp=Up;
        CatchTime=.135f;
        ClimbDirection=1.f;
        Mode=Surface::Climb;
        Vertical=Buffered=Coyote=0;
        Horizontal={};
        OnLog=false;
    }
    void Airborne(float Lift,V Carry)
    {
        if (Climbing())
        {
            Feet=Eye-ZAxis*6.35f;
            Regrab=.28f;
        }
        Mode=Surface::Air;
        Up=ZAxis;
        Horizontal=Carry.XY();
        Vertical=Lift;
        Crossing=0;
        OnLog=false;
        Tree=None;
    }
    void Jump(V Wish,bool Sprint)
    {
        const int To=Mode==Surface::Limb ? 1 : 0;
        if (AtJump() && (Wish.Length()<.01f ? Forward.X : Wish.X)*(To?1.f:-1.f)>.76f)
        {
            // The source leap takes 0.655 seconds before its slow-motion retiming.
            // Solve its launch velocity once. The player can still steer in flight.
            const Profile Goal=World.Branch(To,To?697.f:439.f);
            const V Target{Goal.Center.X,Goal.Center.Y,Goal.Top+.12f};
            const float Time=To?.655f:.685f;
            Airborne((Target.Z-Feet.Z)/Time+490.5f*Time,(Target-Feet)*(1.f/Time));
            Crossing=To?1:-1;
        }
        else if (Mode==Surface::Climb)
        {
            Airborne(184.f,Dir(Azimuth)*183.f+Wish*70.f);
        }
        else
        {
            const float ForwardSpeed=std::max(Horizontal.Length(),Sprint?260.f:118.f);
            Airborne(Sprint?222.f:184.f,Wish.Length()>.01f? Wish*ForwardSpeed:Horizontal);
        }
        Buffered=Coyote=0;
        Jumped=true;
    }
    void EnterNest(float Dt)
    {
        MantleTime+=Dt;
        const float Side=StartEye.Y>0?1.f:-1.f;
        const float T=MantleTime/.57f;
        const V Shoulder{34,Side*12,658.5f}, Lip{33.7f,-1.3f,658.4f};
        const V Mouth{24,0,656.75f}, Rest{15,0,654.47f};
        Eye=Mix(StartEye,Shoulder,Smooth(0,.27f,T));
        Eye=Mix(Eye,Lip,Smooth(.27f,.49f,T));
        Eye=Mix(Eye,Mouth,Smooth(.49f,.76f,T));
        Eye=Mix(Eye,Rest,Smooth(.76f,1,T));
        Up=Mix(StartUp,ZAxis,Smooth(0,.46f,T)).Unit();
        Forward=Mix(ZAxis,V{-1,0,0},Smooth(0,.46f,T));
        Forward=(Forward-Up*Forward.Dot(Up)).Unit();
        Feet=Eye-Up*6.55f;
        if (T>=1)
        {
            PlaceHollow(Rest.X,Rest.Y);
            Tree=None;
            Nested=Landed=true;
            Regrab=.25f;
            Horizontal={};
        }
    }
    void Climb(float Dt,const Input& I)
    {
        if (!I.Grip) { Airborne(0,Dir(Azimuth)*34.f); return; }
        const float HeightLimit=Tree==Home ? 1492.f : World.Trees[Tree].Box.Hi.Z-2.f;
        const float Radius=World.TreeAt(Tree,Azimuth,ClimbHeight).Radius;
        const float VerticalInput=Clamp(I.Forward,-1,1);
        const float LateralInput=Clamp(I.Right,-1,1);
        const float Travel=(I.Sprint?284.f:163.f)*Dt;
        if (std::abs(VerticalInput)>.04f) ClimbDirection=VerticalInput<0?-1.f:1.f;
        ClimbHeight=std::min(HeightLimit,ClimbHeight+VerticalInput*Travel);
        Azimuth-=LateralInput*Dt*std::min(3.2f,102.f/std::max(Radius,3.f));
        Azimuth=std::remainder(Azimuth,2*Pi);
        // Round the side of the limb before crossing its top. Deliberate strafe
        // overrides the guide so the whole circumference is still traversable.
        if (Tree==Home && VerticalInput>.01f && std::abs(LateralInput)<.15f && ClimbHeight>345.f && ClimbHeight<667.f)
        {
            const float Target=Azimuth>.02f?.63f:-.63f;
            const float Turn=Travel*VerticalInput*.014f;
            Azimuth+=Clamp(Target-Azimuth,-Turn,Turn);
        }
        if (Tree==Home && ClimbHeight>612 && ClimbHeight<651 && std::abs(Azimuth)<.58f)
            Azimuth=Azimuth<0?-.58f:.58f;
        const Ring R=World.TreeAt(Tree,Azimuth,ClimbHeight);
        const V Radial=Dir(Azimuth);
        Feet=R.Center+Radial*R.Radius;
        const Ring Lo=World.TreeAt(Tree,Azimuth,ClimbHeight-2.f);
        const Ring Hi=World.TreeAt(Tree,Azimuth,ClimbHeight+2.f);
        const float Dr=Clamp((Hi.Radius-Lo.Radius+Radial.Dot(Hi.Center-Lo.Center))*.25f,-.50f,.50f);
        const V Normal=(Radial-ZAxis*Dr).Unit();
        CatchTime=std::max(0.f,CatchTime-Dt);
        const float Blend=1.f-Smooth(0,.135f,CatchTime);
        Up=Mix(CatchUp,Normal,Blend).Unit();
        Forward=Mix(Radial*(-1.f),ZAxis+Radial*Dr,Blend)*ClimbDirection;
        Forward=(Forward-Up*Forward.Dot(Up)).Unit();
        Eye=Mix(CatchEye,Feet+Normal*6.55f,Blend);
        // On the way down, arc from the trunk onto the ground over the final
        // body lengths. Finish at the same height as the first walking pose.
        if (ClimbDirection<0 && CatchTime<=0)
        {
            const float Remain=ClimbHeight-World.Soil(Feet);
            const float Around=1.f-Smooth(4.f,63.f,Remain);
            Up=Mix(Normal,ZAxis,Around).Unit();
            Forward=(Radial*Up.Z-ZAxis*Up.Dot(Radial)).Unit();
            Eye=Mix(Eye,Feet+Radial*5.f+ZAxis*4.49f,Around);
        }
        if (Tree==Home && ClimbHeight>=649 && ClimbHeight<=668 && std::abs(Azimuth)<.95f && VerticalInput>0)
        {
            Mode=Surface::Mantle;
            StartEye=Eye;
            StartUp=Normal;
            MantleTime=0;
        }
        else if (VerticalInput<0 && ClimbHeight<=World.Soil(Feet)+4.f)
        {
            V Point=Feet+Radial*5.f;
            BlockTrees(Point);
            PlaceFloor(Point);
            Regrab=.35f;
            Tree=None;
            Landed=true;
        }
    }
    void Flight(float Dt,V Wish,bool Sprint)
    {
        const V Old=Feet;
        if (Crossing)
        {
            // Keep momentum when W is released. Strong sideways input relinquishes the catch.
            if (std::abs(Wish.Y)>.38f || Wish.X*Crossing<-.25f) Crossing=0;
        }
        if (!Crossing) Horizontal=Approach(Horizontal,Wish*(Sprint?324.f:140.f),Dt*(Wish.Length()>.05f?360.f:98.f));
        V P=Feet+Horizontal*Dt;
        P.Z+=(Vertical-490.5f*Dt)*Dt;
        Vertical=std::max(-1150.f,Vertical-981.f*Dt);
        BlockTrees(P);
        if (Vertical<=0)
        {
            for (int K=0; Coyote<=0 && K<2; ++K)
            {
                const auto& Curve=World.Lines[K];
                if (P.X<(K?Curve.front().Center.X:32.5f) || P.X>Curve.back().Center.X) continue;
                const Profile S=World.Branch(K,P.X);
                const float Side=P.Y-S.Center.Y;
                if (std::abs(Side)>S.Radius+1.25f) continue;
                const float Height=S.Height(Side)+.12f;
                if (P.Z<=Height+.2f && Old.Z>=Height-1.4f)
                {
                    PlaceBranch(K,P.X,P.Y);
                    Vertical=0;
                    Horizontal=Horizontal*.34f;
                    Landed=true;
                    Crossing=0;
                    return;
                }
            }
            if (P.Z<=Floor(P))
            {
                PlaceFloor(P);
                Vertical=0;
                Landed=true;
                Horizontal=Horizontal*.72f;
                Crossing=0;
                return;
            }
        }
        Feet=P;
        Eye=P+ZAxis*6.35f;
    }
    void WalkLimb(float Dt,V Wish,bool Sprint,bool Strafe)
    {
        const int K=Mode==Surface::Landing?1:0;
        const bool Balance=!Strafe && std::abs(Wish.X)>.2f && std::abs(Wish.Y)<.57f;
        float Speed=Sprint?310.f:134.f;
        if (Balance) Wish={Wish.X>0?Wish.Length():-Wish.Length(),0,0};
        else Speed*=.52f;
        Horizontal=Approach(Horizontal,Wish*Speed,Dt*(Wish.Length()>.01f?980.f:1720.f));
        V P=Feet+Horizontal*Dt;
        const float End=K?994.f:465.f;
        const float Start=K?663.f:32.f;
        if (P.X>=End || (K && P.X<=Start))
        {
            P.X=Clamp(P.X,Start,End);
            Horizontal.X=0; // Claws hold the tip until a jump or a lateral step.
        }
        const Profile S=World.Branch(K,P.X);
        if (Balance)
        {
            const float Prev=World.Branch(K,Feet.X).Center.Y;
            P.Y=S.Center.Y+(Feet.Y-Prev)*std::exp(-12.f*Dt);
        }
        if (K==0 && P.X<=32.f)
        {
            PlaceHollow(P.X,P.Y);
            Horizontal=Horizontal*.26f;
            return;
        }
        if (!Balance && std::abs(P.Y-S.Center.Y)>.97f*S.Radius)
        {
            Feet=P;
            Airborne(0,Horizontal);
            Coyote=.075f;
            return;
        }
        PlaceBranch(K,P.X,P.Y);
    }
    void WalkFloor(float Dt,V Wish,bool Sprint)
    {
        Horizontal=Approach(Horizontal,Wish*(Sprint?324.f:134.f),
                            Dt*(Wish.Length()>.01f?1070.f:1780.f));
        V P=Feet+Horizontal*Dt;
        BlockTrees(P);
        bool Log,Blocked;
        const float H=FloorAt(P,Log,Blocked);
        if (Blocked || H>Feet.Z+6.8f)
        {
            Horizontal={};
            return;
        }
        if (H<Feet.Z-6.8f)
        {
            Feet=P;
            Airborne(0,Horizontal);
            Coyote=.075f;
            return;
        }
        PlaceFloor(P);
    }
    void Integrate(float Dt,const Input& I,V Wish)
    {
        Regrab=std::max(0.f,Regrab-Dt);
        Coyote=std::max(0.f,Coyote-Dt);
        if (Buffered>0 && Mode!=Surface::Hollow && Mode!=Surface::Mantle && (Grounded()||Coyote>0))
            Jump(Wish,I.Sprint);
        Buffered=std::max(0.f,Buffered-Dt);
        if (I.Grip && !Climbing())
        {
            const int Index=GripTarget();
            if (Index!=None) Attach(Index);
        }
        switch (Mode)
        {
        case Surface::Climb: Climb(Dt,I); break;
        case Surface::Mantle: EnterNest(Dt); break;
        case Surface::Air: Flight(Dt,Wish,I.Sprint); break;
        case Surface::Hollow:
        {
            if (Nested && I.Grip) break;
            Nested=false;
            Horizontal=Approach(Horizontal,Wish*(I.Sprint?68.f:34.f),420.f*Dt);
            V P=Feet+Horizontal*Dt;
            if (Wish.X>0 && std::abs(I.Right)<.15f && std::abs(Wish.Y)<.47f)
                P.Y=Feet.Y*std::exp(-6.f*Dt);
            if (P.X>=34.f) PlaceBranch(0,P.X,P.Y);
            else PlaceHollow(P.X,P.Y);
            break;
        }
        case Surface::Limb:
        case Surface::Landing: WalkLimb(Dt,Wish,I.Sprint,std::abs(I.Right)>.17f); break;
        case Surface::Floor: WalkFloor(Dt,Wish,I.Sprint); break;
        }
    }
    void Step(float Dt,const Input& I)
    {
        Jumped=Landed=false;
        Yaw=I.Yaw;
        if (I.Jump) Buffered=.105f;
        if (!(Dt>0)) { Aim(I.Yaw); return; }
        const V Facing=Dir(I.Yaw*Deg);
        V Wish=Facing*I.Forward+ZAxis.Cross(Facing)*I.Right;
        Wish=Wish*(1.f/std::max(1.f,Wish.Length()));
        const V Before=Eye;
        const float Time=std::min(.25f,Dt);
        const int N=std::max(1,int(std::ceil(Time*180.f-.0001f)));
        for (int K=0; K<N; ++K) Integrate(Time/N,I,Wish);
        Aim(I.Yaw);
        Velocity=(Eye-Before)*(1.f/Time);
    }
};
}

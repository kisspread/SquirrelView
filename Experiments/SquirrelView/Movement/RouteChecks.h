#pragma once

#include "Locomotion.h"

namespace SquirrelContact
{
// All routes use the same Step inputs exposed to the game. No teleport occurs
// between the start of a route and its assertions.
inline const char* CheckRoutes(const Scene& World, int Hertz)
{
    const float Dt=1.f/float(Hertz);
    const auto Ticks=[Hertz](float T){return int(T*Hertz+.5f);};
    Player P(World);
    auto Walk=[&](float Seconds,float F,float R,bool Fast=false,bool Cling=false)
    {
        for (int K=0; K<Ticks(Seconds); ++K)
            P.Step(Dt,{F,R,P.Yaw,Fast,false,Cling});
    };
    const V Start=P.Eye;
    float Dist=50;
    if (!World.Trace(Start,{0,0,-1},Dist)||Dist<3 || Dist>13) return "nest floor";
    Dist=16;
    if (World.Trace(Start,{1,0,0},Dist)) return "blocked hollow exit";
    Walk(1.f,1,0);
    if (P.Mode!=Surface::Limb || P.Eye.X<45) return "hollow to limb";
    P.Reset(1);
    Walk(3.32f,1,0);
    if (!P.AtJump() || P.Feet.X<450) return "limb balance";
    P.Step(Dt,{1,0,P.Yaw,false,true,false});
    if (!P.Jumped || P.Grounded()) return "launch";
    float Apex=P.Eye.Z;
    for (int I=0; I<Ticks(.78f); ++I)
    {
        P.Step(Dt,{1,0,P.Yaw,false,false,false});
        Apex=std::max(Apex,P.Eye.Z);
    }
    if (P.Mode!=Surface::Landing || P.Feet.X<690 || P.Feet.X>738 || Apex<699) return "gap crossing";
    P.Reset(2);
    P.Step(Dt,{1,0,P.Yaw,false,true,false});
    Walk(.84f,0,0);
    if (P.Mode!=Surface::Landing) return "inertial landing";
    P.Reset(3);
    Walk(1.7f,0,1);
    if (P.Mode!=Surface::Floor || P.Eye.Z>40) return "branch drop";
    P.Reset(4);
    bool Crossed=false;
    for (int I=0; I<Ticks(1.77f); ++I)
    {
        P.Step(Dt,{1,0,P.Yaw,false,false,false});
        Crossed|=P.OnLog;
    }
    Walk(.24f,0,0);
    if (!Crossed || (P.Eye-World.Acorn).Length()>17 || P.Mode!=Surface::Floor) return "floor and log";
    P.Reset(5);
    const V Look=Dir(P.Yaw*Deg)*std::cos(P.Pitch*Deg)+ZAxis*std::sin(P.Pitch*Deg);
    const float Range=(P.Eye-World.Acorn).Length();
    if (Range<13 || Range>15 || Look.Dot((World.Acorn-P.Eye).Unit())<.999f) return "pickup aim";
    Dist=60;
    if (!World.Trace(P.Eye,Look,Dist) || Dist<Range-1.f || Dist>26) return "soil focus";
    P.Step(Dt,{0,0,P.Yaw,false,true,false});
    Walk(.15f,0,0);
    if (P.Grounded() || P.Eye.Z<20) return "floor jump";
    Walk(.5f,0,0);
    if (P.Mode!=Surface::Floor) return "floor landing";
    P.Reset(6);
    Walk(.9f,1,0);
    if (P.Feet.X<34 || P.Climbing()) return "solid trunk";
    Walk(.9f,1,0,false,true);
    if (P.Mode!=Surface::Climb || P.Eye.Z<100 || P.Forward.Z<.7f) return "bark ascent";
    Walk(4.1f,1,0,false,true);
    if (!P.InHollow() || (P.Eye-World.Nest).Length()>15) return "return to cache";
    P.Reset(6);
    Walk(3.15f,1,0,true,true);
    if (!P.InHollow()) return "sprint home";
    P.Reset(5);
    Walk(.45f,0,-1);
    if (P.Eye.Y> -210.f) return "lateral control";
    return nullptr;
}
}

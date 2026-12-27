#pragma once
#include "WoodlandRoute.h"
#include "RouteChecks.h"
#include <iostream>
#include <iomanip>
#include <cmath>

struct PlaybackInput
{
    float Forward=0, Right=0, Yaw=0, Pitch=0;
    bool Sprint=false, Jump=false, Climb=false, Use=false, Drop=false, Inspect=false;
    int Checkpoint=-1;
};

struct ReplayState
{
    SquirrelContact::V Eye,AcornCenter,NestCenter;
    bool bAtJump,bGrounded,bOnBranch,bCanClimb,bClimbing,bInHollow;
};

// Isolate the route's use of the public movement and interaction feedback.
bool PlayRoute(const SquirrelContact::Scene& World,int Hz,bool Verbose=false)
{
    using namespace SquirrelContact;
    Player P(World);
    FWoodlandRoute Route;
    PlaybackInput I;
    float Yaw=P.Yaw,Pitch=P.Pitch,Time=0,Age=0;
    int Uses=0,Stage=-1;
    bool Grabbed=false,Stored=false,CanTake=false,CanStore=false;
    bool WasAloft=false,Neighbor=false,Down=false,Climbed=false,Crossed=false;
    unsigned Random=87;
    while (Time<43.f && !Route.Done())
    {
        Random=1664525u*Random+1013904223u;
        const float Dt=Hz>0?1.f/float(Hz):.007f+.055f*(Random>>16)/65536.f;
        const ReplayState S{P.Eye,World.Acorn,World.Nest,P.AtJump(),P.Grounded(),P.Branch(),
                            P.GripTarget()!=None,P.Climbing(),P.InHollow()};
        if (Stage!=Route.Stage && Verbose)
            std::cout<<"t="<<Time<<" stage="<<Route.Stage<<" XYZ "<<P.Eye.X<<","<<P.Eye.Y<<","<<P.Eye.Z<<" aim "<<Yaw<<","<<Pitch
                     <<" d="<<(P.Eye-World.Acorn).Length()<<" grip="<<P.GripTarget()<<" uses="<<Uses<<"\n";
        Stage=Route.Stage;
        Route.Tick(Dt,S,Yaw,Pitch,CanTake,CanStore,Grabbed,Stored,I);
        if (I.Checkpoint!=-1 || std::abs(I.Yaw)>156.1f*Dt || std::abs(I.Pitch)>105.1f*Dt) return false;
        const bool Busy=(Uses==1 && Age<1.2f) || (Uses==3 && Age<.51f);
        if (!Busy)
        {
            Yaw=std::remainder(Yaw+I.Yaw,360.f);
            Pitch=Clamp(Pitch+I.Pitch,-82,83);
        }
        P.Step(Dt,{Busy?0.f:I.Forward,Busy?0.f:I.Right,Yaw,I.Sprint,!Busy&&I.Jump,I.Climb});
        if (S.bClimbing && !P.Climbing()) { Yaw=P.Yaw; Pitch=P.InHollow()?-12.f:-22.f; }
        if (P.Jumped) WasAloft=true;
        if (P.Mode==Surface::Landing) Neighbor=true;
        if (P.Climbing() && P.Tree==0) Down=true;
        if (P.OnLog) Crossed=true;
        if (P.Climbing() && P.Tree==Home) Climbed=true;
        const V Delta=World.Acorn-P.Eye;
        const V Look=Dir(Yaw*Deg)*std::cos(Pitch*Deg)+ZAxis*std::sin(Pitch*Deg);
        CanTake=Uses==0 && P.Grounded() && !P.Climbing() && Delta.Unit().Dot(Look)>.42f && Delta.Length()<24;
        CanStore=Uses==2 && P.InHollow() && (P.Eye-World.Nest).Length()<39;
        if (I.Use)
        {
            if ((Uses==0 && CanTake)||(Uses==1 && Age>1.2f)||(Uses==2 && CanStore))
            {
                ++Uses;
                Age=0;
            }
            else return false;
        }
        Age+=Dt;
        if (Uses==1 && Age>.435f) Grabbed=true;
        if (Uses==3 && Age>.51f) Stored=true;
        if (!std::isfinite(P.Eye.Length()) || std::abs(P.Up.Dot(P.Forward))>.01f) return false;
        Time+=Dt;
    }
    const bool Ok=Route.Done()&&P.InHollow()&&Uses==3&&Stored&&WasAloft&&Neighbor&&Down&&Climbed&&Crossed;
    std::cout<<Hz<<" Hz continuous "<<(Ok?"PASS":"FAIL")<<" t="<<Time<<" stage="<<Route.Stage
             <<" uses="<<Uses<<" traversed="<<WasAloft<<Neighbor<<Down<<Climbed<<Crossed<<"\n";
    return Ok;
}

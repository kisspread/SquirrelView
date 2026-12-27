#include "test_replay.h"

#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>

int main(int argc,char** argv)
{
    using namespace SquirrelContact;
    if (argc!=2) return 2;
    std::ifstream Source(argv[1],std::ios::binary);
    std::vector<unsigned char> BytesRead((std::istreambuf_iterator<char>(Source)),{});
    Scene World;
    if (!World.Load(BytesRead.data(),BytesRead.size())) return 3;
    bool Good=true;
    for (int Hz : {15,24,30,48,60,72,90,120,144,240})
    {
        const char* Error=CheckRoutes(World,Hz);
        std::cout<<Hz<<" Hz: "<<(Error?Error:"PASS")<<'\n';
        Good &= !Error;
    }
    for (int Hz : {15,24,30,48,60,72,90,120,144,240,0}) Good &= PlayRoute(World,Hz,Hz==60);
    float ToeMin=1.e6f,EyeMin=1.e6f;
    for (int Angle=0; Angle<360; ++Angle)
    {
        Player Root(World);
        const V Out=Dir(Angle*Deg);
        Root.PlaceFloor(Out*128.f);
        const Input Into{1.f,0.f,Angle+180.f,false,false,false};
        const Input Ascend{1.f,0.f,Angle+180.f,false,false,true};
        for (int I=0; I<90; ++I) Root.Step(1.f/60.f,Into);
        const V In=Out*(-1.f);
        float Eye=25.f,Toe=12.f;
        const bool ChestHit=World.NearTrace(Root.Eye,In,Scene::Inverse(In),Eye);
        const bool FootHit=World.NearTrace(Root.Feet+ZAxis*.1f,In,Scene::Inverse(In),Toe);
        EyeMin=std::min(EyeMin,Eye);
        ToeMin=std::min(ToeMin,Toe);
        for (int I=0; I<66; ++I) Root.Step(1.f/60.f,Ascend);
        if (!ChestHit || !FootHit || Eye<1.f || Toe<.1f || !Root.Climbing())
        {
            std::cerr<<"Root contact failed at "<<Angle<<" degrees, eye "<<Eye<<" toe "<<Toe<<'\n';
            Good=false;
        }
    }
    std::cout<<"360 root approaches, min toe "<<ToeMin<<" cm, min eye "<<EyeMin<<" cm\n";
    const auto Start=std::chrono::steady_clock::now();
    int Hits=0;
    Player P(World);
    for (int Frame=0; Frame<12000; ++Frame)
    {
        if (Frame%375==0) P.Reset((Frame/375)%7);
        P.Step(1.f/60,{1,0,P.Yaw,false,P.AtJump(),P.Mode==Surface::Floor});
        float Distance=6000;
        Hits+=World.Trace(P.Eye,(P.Forward-ZAxis*.25f).Unit(),Distance)?1:0;
    }
    const auto End=std::chrono::steady_clock::now();
    std::cout<<"12000 movement ticks and traces: "<<Hits<<" hits, "
             <<std::chrono::duration<double,std::micro>(End-Start).count()/12000<<" us per iteration\n";
    return Good?0:1;
}

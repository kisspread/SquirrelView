#pragma once

#include <algorithm>
#include <cmath>

/** Deterministic input exercise, starting in the nest at spawn point 0.
 * Only emits the actions a player can take. Uses live contact, aim and pickup
 * feedback, never writes transforms or playback frames. */
struct FWoodlandRoute
{
    int Stage=0;
    float Age=0;
    float YawSpeed=0, PitchSpeed=0;
    bool TowardSun=false;
    bool Done() const { return Stage>=15; }

    template<class Motion,class Controls>
    void Tick(float Dt,const Motion& Move,float Yaw,float Pitch,
              bool CanTake,bool CanStore,bool Grabbed,bool Stored,Controls& Input)
    {
        Input={};
        const float X=float(Move.Eye.X), Y=float(Move.Eye.Y), Z=float(Move.Eye.Z);
        const float NX=float(Move.AcornCenter.X)-X, NY=float(Move.AcornCenter.Y)-Y;
        const float ToNut=std::sqrt(NX*NX+NY*NY);
        const float OnNut=Degrees(std::atan2(NY,NX));
        const float Down=Degrees(std::atan2(float(Move.AcornCenter.Z)-Z,ToNut));
        const float CX=float(Move.NestCenter.X)-X, CY=float(Move.NestCenter.Y)-Y;
        const float OnCache=Degrees(std::atan2(CY,CX));
        const float CachePitch=Degrees(std::atan2(float(Move.NestCenter.Z)-Z,std::sqrt(CX*CX+CY*CY)));
        const float TowardHome=Degrees(std::atan2(-52.f-Y,76.f-X));
        const float HomeRange=std::sqrt(X*X+Y*Y);
        const int Previous=Stage;
        float Pan=Yaw, Tilt=Pitch;
        bool Turn=true;

        switch (Stage)
        {
        case 0: // Establish the mouth of the hollow.
            Pan=-4.f+8.f*Ease(Age/.8f);
            Tilt=-3.f+6.f*Ease(Age/.8f);
            if (Age>=.87f) ++Stage;
            break;
        case 1: // Walk onto the oak, balance, then brake close to its tip.
            Input.Forward=1;
            Pan=7.f*std::sin((X-152.f)*.013f);
            Tilt=2.f-15.f*Ease((X-15.f)/45.f)+4.f*Ease((X-345.f)/78.f);
            if (Move.bAtJump && X>424.f) ++Stage;
            break;
        case 2: // Judge the drop and look across.
            Pan=-2.5f;
            Tilt=-9.f-16.f*Ease(Age/.34f)+20.f*Ease((Age-.34f)/.46f);
            if (Age>=.85f && Move.bAtJump)
            {
                Input.Jump=true;
                Input.Forward=1;
                ++Stage;
            }
            break;
        case 3: // Preserve momentum over the gap. Land and approach the second trunk.
            Pan=-2.f+9.f*Ease((X-769.f)/140.f);
            Tilt=-5.f-20.f*Ease(Age/.58f)+10.f*Ease((Age-.68f)/.45f);
            Input.Forward=1;
            if (Move.bGrounded && Move.bOnBranch && Move.bCanClimb && X>975.f) ++Stage;
            break;
        case 4: // Turn away from the trunk before gripping it head first.
            Pan=-165.f;
            Tilt=-15.f-33.f*Ease(Age/1.35f);
            if (Age>1.3f && std::abs(Delta(Pan,Yaw))<2.f) ++Stage;
            break;
        case 5:
            Input.Climb=true;
            Input.Forward=-1;
            Pan=OnNut;
            Tilt=34.f;
            if (!Move.bClimbing && Move.bGrounded && Z<55.f)
            {
                Input.Climb=false;
                Input.Forward=0;
                ++Stage;
            }
            break;
        case 6: // Sprint the open ground and slow down before the leaf litter.
            if (X<=239.f) TowardSun=true;
            if (!TowardSun)
            {
                // Look ahead along a clearing between fern beds. Only the desired
                // heading is guided. Movement still depends on traction and input.
                const float Ahead=X>450.f?85.f:46.f;
                Pan=Degrees(std::atan2(Clearing(X-Ahead)-Y,-Ahead));
                Tilt=-8.f;
                if (Age>.36f && std::abs(Delta(Pan,Yaw))<35.f) Input.Forward=1;
                Input.Sprint=Age>.59f && X>335.f;
            }
            else
            {
                Pan=OnNut;
                Tilt=-8.f-5.f*Ease((60.f-ToNut)/40.f);
                const float Brake=17.35f+std::max(.25f,Dt*68.f);
                if (ToNut>Brake && std::abs(Delta(Pan,Yaw))<5.f) Input.Forward=1;
                if (ToNut<=Brake) ++Stage;
            }
            break;
        case 7: // Let the player camera settle on the seed, then reach.
            Pan=OnNut;
            Tilt=Down;
            Input.Inspect=true;
            if (Age>.35f && ToNut>19.f && std::abs(Delta(Pan,Yaw))<12.f) Input.Forward=1;
            if (Age>.35f && ToNut<8.f) Input.Forward=-1;
            if (Age>.92f && CanTake)
            {
                Input.Use=true;
                ++Stage;
            }
            break;
        case 8: // Reach animation owns the first part of this look.
            Input.Inspect=true;
            if (Age<1.25f) Turn=false;
            else
            {
                Pan=OnNut+6.f*std::sin(2.1f*(Age-1.25f));
                Tilt=-17.f+5.f*std::sin(1.8f*(Age-1.25f));
            }
            if (Age>3.15f && Grabbed)
            {
                Input.Use=true; // Stow in the mouth before running.
                ++Stage;
            }
            break;
        case 9:
            Pan=TowardHome;
            Tilt=-12.f+26.f*Ease(Age/.44f)-26.f*Ease((Age-.44f)/.58f);
            if (Age>=1.05f && std::abs(Delta(Pan,Yaw))<3.f) ++Stage;
            break;
        case 10: // Run back over the log and look up the home oak.
            Input.Forward=1;
            Pan=TowardHome;
            Tilt=-13.f+25.f*Ease((155.f-HomeRange)/56.f);
            if (HomeRange<112.f) ++Stage;
            break;
        case 11: // The contact solver rounds the shoulder and climbs over the lip.
            Input.Forward=1;
            Input.Climb=true;
            Pan=145.f+35.f*Ease((Z-524.f)/128.f);
            Tilt=17.f;
            if (Move.bInHollow)
            {
                Input.Climb=false;
                Input.Forward=0;
                ++Stage;
            }
            break;
        case 12: // Face the existing cache before releasing the carried acorn.
            Pan=OnCache;
            Tilt=CachePitch;
            Input.Inspect=true;
            if (Age>.94f && CanStore)
            {
                Input.Use=true;
                ++Stage;
            }
            break;
        case 13:
            Turn=false;
            Input.Inspect=true;
            if (Stored && Age>1.03f) ++Stage;
            break;
        case 14:
            Pan=0;
            Tilt=4.f;
            if (Age>1.82f) ++Stage;
            break;
        default:
            Pan=1.8f*std::sin(Age*1.3f);
            Tilt=4.f+1.3f*std::sin(Age*.95f);
            break;
        }
        if (Turn)
        {
            Input.Yaw=Steer(Delta(Pan,Yaw),YawSpeed,Dt,156.f);
            Input.Pitch=Steer(Tilt-Pitch,PitchSpeed,Dt,105.f);
        }
        else YawSpeed=PitchSpeed=0;
        Age=Previous==Stage ? Age+Dt : 0.f;
    }

private:
    static float Clearing(float X)
    {
        constexpr float Way[][2]={{978.f,0.f},{809.f,-134.f},{697.f,-186.f},{609.f,-190.f},
                                   {494.f,-173.f},{364.f,-153.f},{300.f,-178.f},{233.f,-155.f}};
        for (int I=1; I<8; ++I)
        {
            if (X>=Way[I][0])
            {
                const float U=(X-Way[I-1][0])/(Way[I][0]-Way[I-1][0]);
                return Way[I-1][1]+U*(Way[I][1]-Way[I-1][1]);
            }
        }
        return Way[7][1];
    }
    static float Degrees(float Radians) { return Radians*57.295779513f; }
    static float Delta(float A,float B) { return std::remainder(A-B,360.f); }
    static float Ease(float X)
    {
        const float T=std::max(0.f,std::min(1.f,X));
        return T*T*(3.f-2.f*T);
    }
    static float Steer(float Error,float& Rate,float Dt,float Limit)
    {
        // Ease in, brake to the target and stay independent of the capture FPS.
        const float Wanted=std::max(-Limit,std::min(Limit,Error*8.f));
        Rate+=(Wanted-Rate)*(1-std::exp(-Dt*13.f));
        const float Step=Rate*Dt;
        if (Step*Error>=0 && std::abs(Step)>std::abs(Error))
        {
            Rate=0;
            return Error;
        }
        return Step;
    }
};

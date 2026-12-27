#include "SquirrelRecording.h"

#include "Async/Async.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "Containers/Queue.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformProcess.h"
#include "ISubmixBufferListener.h"
#include "Rendering/SlateRenderer.h"
#include "RHIGPUReadback.h"
#include "RHICommandList.h"
#include "Slate/SlateViewportProvider.h"
#include "Widgets/SWindow.h"

namespace WoodRecording
{
    // Only the main submix of this game's own audio device is tapped.
    class FMix final : public ISubmixBufferListener
    {
    public:
        FCriticalSection Mutex;
        TArray<float> Samples;
        int32 Frequency=0;
        double First=0;
        bool Active=true;
        virtual bool IsRenderingAudio() const override { return true; }
        virtual void OnNewSubmixBuffer(const USoundSubmix*,float* Data,int32 Count,int32 Channels,int32 Rate,double) override
        {
            FScopeLock Lock(&Mutex);
            if (!Active || Channels<1 || Samples.Num()>48000*2*240) return;
            if (!Frequency) { Frequency=Rate; First=FPlatformTime::Seconds(); }
            for (int32 I=0;I<Count;I+=Channels)
            {
                Samples.Add(Data[I]);
                Samples.Add(Data[I+FMath::Min(Channels-1,1)]);
            }
        }
    };

    struct FVideoFrame
    {
        TArray<uint32> Pixels;
        EPixelFormat Format=PF_Unknown;
        int32 Number=-1;
    };
}

struct FSquirrelRecording::FState
{
    static constexpr int32 Depth=5;
    SWindow* Target=nullptr;
    FDelegateHandle Handle;
    TSharedPtr<WoodRecording::FMix,ESPMode::ThreadSafe> Audio;
    TUniquePtr<FRHIGPUTextureReadback> Pending[Depth];
    int32 Tags[Depth]={};
    int32 Head=0,Next=0,Count=0,LastNumber=-1,Written=0,Repeated=0,Skipped=0;
    EPixelFormat Format=PF_Unknown;
    int32 Width=0,Height=0,FPS=30;
    double FirstVideo=0;
    FString Base;
    TQueue<WoodRecording::FVideoFrame,EQueueMode::Spsc> Queue;
    TAtomic<int32> Waiting{0};
    TAtomic<bool> Stop{false};
    FEvent* Signal=FPlatformProcess::GetSynchEventFromPool(false);
    TFuture<bool> Writer;

    ~FState()
    {
        FPlatformProcess::ReturnSynchEventToPool(Signal);
    }

    bool Encode()
    {
        void* Read=nullptr;
        void* Write=nullptr;
        if (!FPlatformProcess::CreatePipe(Read,Write,true)) return false;
        const FString Args=FString::Printf(TEXT("-nostdin -hide_banner -loglevel error -y -f rawvideo -pix_fmt bgra -s %dx%d -r %d -i pipe:0 -an -c:v h264_nvenc -preset p4 -rc vbr -cq 16 -b:v 0 -pix_fmt yuv420p -movflags +faststart \"%s.video.mp4\""),Width,Height,FPS,*Base);
        FProcHandle Process=FPlatformProcess::CreateProc(TEXT("ffmpeg.exe"),*Args,false,true,true,nullptr,0,nullptr,nullptr,Read);
        FPlatformProcess::ClosePipe(Read,nullptr);
        bool Success=Process.IsValid();
        while (Success)
        {
            if (Queue.IsEmpty())
            {
                if (Stop.Load()) break;
                Signal->Wait(100);
                continue;
            }
            WoodRecording::FVideoFrame Frame;
            if (!Queue.Dequeue(Frame)) continue;
            --Waiting;
            if (Frame.Format==PF_A2B10G10R10)
            {
                for (uint32& C : Frame.Pixels)
                {
                    C=0xff000000u | ((C>>22)&255) | (((C>>12)&255)<<8) | (((C>>2)&255)<<16);
                }
            }
            else if (Frame.Format==PF_R8G8B8A8)
            {
                for (uint32& C : Frame.Pixels)
                    C=(C&0xff00ff00u)|((C&255u)<<16)|((C>>16)&255u);
            }
            // Backpressure never slows simulation. Preserve wall-clock duration
            // if a display tick was slower than the recording interval.
            while (Written<=Frame.Number && Success)
            {
                int32 Sent=0;
                const int32 Bytes=Frame.Pixels.Num()*4;
                Success=FPlatformProcess::WritePipe(Write,reinterpret_cast<const uint8*>(Frame.Pixels.GetData()),Bytes,&Sent) && Sent==Bytes;
                if (Written<Frame.Number) ++Repeated;
                ++Written;
            }
        }
        FPlatformProcess::ClosePipe(nullptr,Write);
        int32 Code=-1;
        if (Process.IsValid())
        {
            FPlatformProcess::WaitForProc(Process);
            FPlatformProcess::GetProcReturnCode(Process,&Code);
            FPlatformProcess::CloseProc(Process);
        }
        return Success && Code==0 && Written>0;
    }

    void Drain()
    {
        while (Count>0 && Pending[Head]->IsReady())
        {
            auto& Item=Pending[Head];
            int32 Pitch=0;
            const uint8* Data=static_cast<const uint8*>(Item->Lock(Pitch));
            if (Data && Pitch>=Width && Waiting.Load()<8)
            {
                WoodRecording::FVideoFrame Frame;
                Frame.Number=Tags[Head];
                Frame.Format=Format;
                Frame.Pixels.SetNumUninitialized(Width*Height);
                if (Width==Pitch)
                    FMemory::Memcpy(Frame.Pixels.GetData(),Data,Width*Height*4);
                else for (int32 Y=0;Y<Height;++Y)
                    FMemory::Memcpy(Frame.Pixels.GetData()+Y*Width,Data+Y*Pitch*4,Width*4);
                ++Waiting;
                Queue.Enqueue(MoveTemp(Frame));
                Signal->Trigger();
            }
            else ++Skipped;
            Item->Unlock();
            Head=(Head+1)%Depth;
            --Count;
        }
    }
    void Present(SWindow& Window,ISlateViewportProvider& Provider)
    {
        if (Target && &Window!=Target) return;
        FRHITexture* Frame=Provider.GetBackBufferResource();
        if (!Frame || Frame->GetSizeX()!=Width || Frame->GetSizeY()!=Height) return;
        if (Format==PF_Unknown)
        {
            Format=Frame->GetFormat();
            UE_LOG(LogTemp,Display,TEXT("WOOD_RECORDER %dx%d format=%d"),Width,Height,int32(Format));
        }
        if (Format!=PF_B8G8R8A8 && Format!=PF_A2B10G10R10 && Format!=PF_R8G8B8A8) return;
        Drain();
        const double Now=FPlatformTime::Seconds();
        if (FirstVideo==0) FirstVideo=Now;
        const double Time=(Now-FirstVideo)*FPS;
        const int32 Expected=LastNumber+1;
        // At matching display and capture rates a few microseconds of jitter
        // must not alternate a skipped frame with a duplicate at a tick boundary.
        const int32 Number=(FPS==60 && FMath::Abs(Time-Expected)<.83)
            ? Expected : FMath::RoundToInt32(Time);
        if (Number<=LastNumber || Count==Depth) return;
        FRHICommandListImmediate& Cmd=FRHICommandListExecutor::GetImmediateCommandList();
        if (!Pending[Next]) Pending[Next]=MakeUnique<FRHIGPUTextureReadback>(TEXT("SquirrelViewport"));
        Cmd.Transition(FRHITransitionInfo(Frame,ERHIAccess::Unknown,ERHIAccess::CopySrc));
        Pending[Next]->EnqueueCopy(Cmd,Frame);
        Cmd.Transition(FRHITransitionInfo(Frame,ERHIAccess::CopySrc,ERHIAccess::Present));
        Tags[Next]=Number;
        LastNumber=Number;
        Next=(Next+1)%Depth;
        ++Count;
    }
};

bool FSquirrelRecording::Start(UWorld* World,const FString& Name,int32 FrameRate)
{
    auto* Game=World->GetGameViewport();
    if (State || !Game || !Game->Viewport || !FSlateApplication::IsInitialized() || Name.IsEmpty()
        || Name!=FPaths::MakeValidFileName(Name) || Name.Contains(TEXT(".."))) return false;
    const FIntPoint Size=Game->Viewport->GetSizeXY();
    if (Size.X<=0 || Size.Y<=0) return false;
    State=MakeShared<FState,ESPMode::ThreadSafe>();
    State->Target=Game->GetWindow().Get();
    State->FPS=FrameRate;
    State->Width=Size.X;
    State->Height=Size.Y;
    const FString Dir=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Experiments/SquirrelView/Gameplay"));
    IFileManager::Get().MakeDirectory(*Dir,true);
    State->Base=Dir/Name;
    if (auto* Device=World->GetAudioDeviceRaw())
    {
        State->Audio=MakeShared<WoodRecording::FMix,ESPMode::ThreadSafe>();
        Device->RegisterSubmixBufferListener(State->Audio.ToSharedRef(),Device->GetMainSubmixObject());
    }
    State->Writer=Async(EAsyncExecution::Thread,[Worker=State.Get()](){return Worker->Encode();});
    State->Handle=FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().AddRaw(State.Get(),&FState::Present);
    return true;
}

bool FSquirrelRecording::Finish(UWorld* World)
{
    if (!State) return true;
    if (FSlateApplication::IsInitialized())
        FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().Remove(State->Handle);
    if (auto* Device=World->GetAudioDeviceRaw(); Device && State->Audio)
        Device->UnregisterSubmixBufferListener(State->Audio.ToSharedRef(),Device->GetMainSubmixObject());
    ENQUEUE_RENDER_COMMAND(WoodRecorderStop)([Worker=State.Get()](FRHICommandListImmediate& Cmd)
    {
        Cmd.SubmitAndBlockUntilGPUIdle();
        Worker->Drain();
        for (auto& R : Worker->Pending) R.Reset();
    });
    FlushRenderingCommands();
    State->Stop.Store(true);
    State->Signal->Trigger();
    bool Ok=State->Writer.Get();
    const FString Base=State->Base;
    if (Ok && State->Audio)
    {
        auto KeepAudio=State->Audio;
        auto& Mixer=*KeepAudio;
        {
            FScopeLock Lock(&Mixer.Mutex);
            Mixer.Active=false;
        }
        if (Mixer.Frequency && Mixer.Samples.Num()>0)
        {
            const int32 Offset=2*FMath::RoundToInt32((State->FirstVideo-Mixer.First)*Mixer.Frequency);
            if (Offset>0) Mixer.Samples.RemoveAt(0,FMath::Min(Offset,Mixer.Samples.Num()));
            if (Offset<0) Mixer.Samples.InsertZeroed(0,-Offset);
            const FString Pcm=Base+TEXT(".f32le");
            Ok=FFileHelper::SaveArrayToFile(MakeArrayView(reinterpret_cast<const uint8*>(Mixer.Samples.GetData()),Mixer.Samples.Num()*4),*Pcm);
            const FString Args=FString::Printf(TEXT("-nostdin -v error -y -i \"%s.video.mp4\" -f f32le -ar %d -ac 2 -i \"%s\" -c:v copy -af apad=whole_dur=%.6f -t %.6f -c:a aac -b:a 224k -movflags +faststart \"%s.mp4\""),
                *Base,Mixer.Frequency,*Pcm,double(State->Written)/State->FPS,double(State->Written)/State->FPS,*Base);
            int32 Code=-1;
            if (Ok) FPlatformProcess::ExecProcess(TEXT("ffmpeg.exe"),*Args,&Code,nullptr,nullptr);
            Ok=Ok && Code==0;
            if (Ok)
            {
                IFileManager::Get().Delete(*Pcm);
                IFileManager::Get().Delete(*(Base+TEXT(".video.mp4")));
            }
        }
        else State->Audio.Reset();
    }
    if (Ok && !State->Audio)
        Ok=IFileManager::Get().Move(*(Base+TEXT(".mp4")),*(Base+TEXT(".video.mp4")),true,true);
    UE_LOG(LogTemp,Display,TEXT("WOOD_RECORDED %s frames=%d repeated=%d skipped=%d audio=%d success=%d"),
        *Base,State->Written,State->Repeated,State->Skipped,State->Audio.IsValid(),Ok);
    State.Reset();
    return Ok;
}

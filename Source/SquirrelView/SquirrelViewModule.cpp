#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"

class FSquirrelViewModule final : public FDefaultGameModuleImpl
{
public:
    virtual void StartupModule() override
    {
        AddShaderSourceDirectoryMapping(TEXT("/SquirrelView"), FPaths::ProjectDir() / TEXT("Shaders"));
    }
};

IMPLEMENT_PRIMARY_GAME_MODULE(FSquirrelViewModule, SquirrelView, "SquirrelView");

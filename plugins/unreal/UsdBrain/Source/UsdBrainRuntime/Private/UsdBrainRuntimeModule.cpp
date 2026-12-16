#include "UsdBrainRuntimeModule.h"

#include "BrainDebug.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

#include "brain_rig_c.h"

DEFINE_LOG_CATEGORY(LogUsdBrain);

namespace
{
bool GNativeLoaded = false;
FString GNativeError = TEXT("the usdBrain runtime module has not started");
} // namespace

void FUsdBrainRuntimeModule::StartupModule()
{
    GNativeLoaded = false;
    GNativeError.Reset();

#if PLATFORM_WINDOWS
    const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("UsdBrain"));
    if (!Plugin.IsValid())
    {
        GNativeError = TEXT("the UsdBrain plugin was not found by the plugin manager");
        UE_LOG(LogUsdBrain, Error, TEXT("usdBrain: %s"), *GNativeError);
        return;
    }
    const FString DllDir = FPaths::Combine(Plugin->GetBaseDir(), USDBRAIN_NATIVE_DLL_DIR);
    // rigExecOpCore, then rigExecBuiltins (which imports it), then the
    // library (which imports both): each finds the ones before it already
    // loaded, whatever the DLL search path is.
    const TCHAR* const Names[] = {TEXT("rigExecOpCore.dll"), TEXT("rigExecBuiltins.dll"), TEXT("brain_rig_c.dll")};
    FPlatformProcess::PushDllDirectory(*DllDir);
    for (const TCHAR* Name : Names)
    {
        const FString Path = FPaths::Combine(DllDir, Name);
        void* Handle = FPlatformProcess::GetDllHandle(*Path);
        if (!Handle)
        {
            GNativeError = FString::Printf(TEXT("cannot load %s; build and stage plugins/unreal/Native (README)"), *Path);
            break;
        }
        DllHandles.Add(Handle);
    }
    FPlatformProcess::PopDllDirectory(*DllDir);
    if (!GNativeError.IsEmpty())
    {
        UE_LOG(LogUsdBrain, Error, TEXT("usdBrain: %s"), *GNativeError);
        return;
    }
#endif

    // The headers only grow: a library at least as new as them serves.
    if (brain_api_version() < BRAIN_C_API_VERSION || brain_rig_api_version() < BRAIN_RIG_C_API_VERSION)
    {
        GNativeError = FString::Printf(
            TEXT("brain_rig_c is C API %u / rig bridge %u, older than the %u / %u the plugin was compiled for: restage the native library"),
            brain_api_version(), brain_rig_api_version(), static_cast<uint32>(BRAIN_C_API_VERSION),
            static_cast<uint32>(BRAIN_RIG_C_API_VERSION));
        UE_LOG(LogUsdBrain, Error, TEXT("usdBrain: %s"), *GNativeError);
        return;
    }
    GNativeLoaded = true;
    UE_LOG(LogUsdBrain, Log, TEXT("usdBrain: native library loaded (.brainexec format %u, .rigexec format %u, op registry ABI %u)"),
        brain_format_version(), brain_rig_rigexec_format(), brain_rig_registry_abi());

    UsdBrain::RegisterDebugDisplay();
}

void FUsdBrainRuntimeModule::ShutdownModule()
{
    UsdBrain::UnregisterDebugDisplay();
    GNativeLoaded = false;
    // Unloaded in reverse order. Components free their native handles in
    // EndPlay / BeginDestroy, before modules shut down.
    for (int32 Index = DllHandles.Num() - 1; Index >= 0; --Index)
    {
        FPlatformProcess::FreeDllHandle(DllHandles[Index]);
    }
    DllHandles.Reset();
}

bool FUsdBrainRuntimeModule::IsNativeLibraryLoaded()
{
    return GNativeLoaded;
}

FString FUsdBrainRuntimeModule::GetNativeLibraryError()
{
    return GNativeLoaded ? FString() : GNativeError;
}

IMPLEMENT_MODULE(FUsdBrainRuntimeModule, UsdBrainRuntime)

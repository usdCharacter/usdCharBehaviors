#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

USDBRAINRUNTIME_API DECLARE_LOG_CATEGORY_EXTERN(LogUsdBrain, Log, All);

/**
 * Loads the native library (usdbrain_unreal) and checks that it is the one
 * the plugin was compiled against. On Windows the DLL is delay-loaded and
 * loaded here by full path, after the two rigExec DLLs it imports; on Linux
 * and Mac the dynamic linker loads it with the module. Every other part of
 * the plugin asks IsNativeLibraryLoaded before its first native call.
 */
class USDBRAINRUNTIME_API FUsdBrainRuntimeModule : public IModuleInterface
{
public:
    virtual void StartupModule() override;
    virtual void ShutdownModule() override;

    /** True once the native library is loaded and its API versions match
     *  the headers the plugin was compiled with. */
    static bool IsNativeLibraryLoaded();
    /** Why the native library is not usable; empty when it is. */
    static FString GetNativeLibraryError();

private:
    TArray<void*> DllHandles;
};

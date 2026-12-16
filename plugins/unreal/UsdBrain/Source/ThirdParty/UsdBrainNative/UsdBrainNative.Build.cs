using System.IO;
using UnrealBuildTool;

/// The prebuilt usdbrain_unreal library (brain_c and the brain_rig shim over
/// rigExecRuntime) and its two rigExec shared libraries. Nothing here is
/// compiled by Unreal Build Tool: build plugins/unreal/Native with CMake and
/// install it into this plugin (see plugins/unreal/README.md), which stages
///
///   Source/ThirdParty/UsdBrainNative/include/{brain_c.h, brain_rig.h}
///   Source/ThirdParty/UsdBrainNative/lib/Win64/usdbrain_unreal.lib
///   Binaries/ThirdParty/UsdBrainNative/<Platform>/<the shared libraries>
public class UsdBrainNative : ModuleRules
{
    public UsdBrainNative(ReadOnlyTargetRules Target) : base(Target)
    {
        Type = ModuleType.External;

        string IncludeDir = Path.Combine(ModuleDirectory, "include");
        string BinariesRoot = Path.Combine(PluginDirectory, "Binaries", "ThirdParty", "UsdBrainNative");
        PublicSystemIncludePaths.Add(IncludeDir);

        // The libraries the library needs, loaded before it (see
        // FUsdBrainRuntimeModule::StartupModule): rigExecOpCore first, since
        // rigExecBuiltins links it.
        string[] DependencyNames = { "rigExecOpCore", "rigExecBuiltins" };

        if (Target.Platform == UnrealTargetPlatform.Win64)
        {
            string BinDir = Path.Combine(BinariesRoot, "Win64");
            string ImportLib = Path.Combine(ModuleDirectory, "lib", "Win64", "usdbrain_unreal.lib");
            RequireStaged(ImportLib);
            PublicAdditionalLibraries.Add(ImportLib);
            // Loaded by full path at module start-up, so a missing or
            // mismatched DLL is reported instead of failing the process.
            PublicDelayLoadDLLs.Add("usdbrain_unreal.dll");
            foreach (string Name in DependencyNames)
            {
                RuntimeDependencies.Add(Path.Combine(BinDir, Name + ".dll"));
            }
            RuntimeDependencies.Add(Path.Combine(BinDir, "usdbrain_unreal.dll"));
            PublicDefinitions.Add("USDBRAIN_NATIVE_DLL_DIR=TEXT(\"Binaries/ThirdParty/UsdBrainNative/Win64\")");
        }
        else if (Target.Platform == UnrealTargetPlatform.Linux || Target.Platform == UnrealTargetPlatform.LinuxArm64)
        {
            string PlatformName = Target.Platform == UnrealTargetPlatform.Linux ? "Linux" : "LinuxArm64";
            string BinDir = Path.Combine(BinariesRoot, PlatformName);
            string Library = Path.Combine(BinDir, "libusdbrain_unreal.so");
            RequireStaged(Library);
            PublicAdditionalLibraries.Add(Library);
            // The library's own RUNPATH is $ORIGIN, so it finds the two
            // rigExec libraries beside it; this adds the directory to the
            // module's runtime search path for the library itself.
            PublicRuntimeLibraryPaths.Add(BinDir);
            RuntimeDependencies.Add(Library);
            foreach (string Name in DependencyNames)
            {
                RuntimeDependencies.Add(Path.Combine(BinDir, "lib" + Name + ".so"));
            }
        }
        else if (Target.Platform == UnrealTargetPlatform.Mac)
        {
            string BinDir = Path.Combine(BinariesRoot, "Mac");
            string Library = Path.Combine(BinDir, "libusdbrain_unreal.dylib");
            RequireStaged(Library);
            PublicAdditionalLibraries.Add(Library);
            PublicRuntimeLibraryPaths.Add(BinDir);
            RuntimeDependencies.Add(Library);
            foreach (string Name in DependencyNames)
            {
                RuntimeDependencies.Add(Path.Combine(BinDir, "lib" + Name + ".dylib"));
            }
        }
        else
        {
            throw new BuildException("usdBrain: no native library for platform " + Target.Platform.ToString());
        }
    }

    private static void RequireStaged(string LibraryPath)
    {
        if (!File.Exists(LibraryPath))
        {
            throw new BuildException(
                "usdBrain: " + LibraryPath + " is missing. Build plugins/unreal/Native with CMake and run " +
                "'cmake --install <build> --prefix <this plugin's directory>' first (plugins/unreal/README.md).");
        }
    }
}

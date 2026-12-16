# Type-checks the Unity glue behaviour (translators/unity/templates/
# UsdBrainAnimatorGlue.cs) against a stub of the UnityEngine API with the
# C# compiler of a .NET SDK, offline (no NuGet): the SDK's Roslyn csc.dll
# and its reference assemblies. Prints "SKIPPED" when there is no SDK.
#   cmake -DDOTNET=<dotnet> -DSOURCE_DIR=<translators> -DWORK=<dir> -P compileUnityGlue.cmake
if (NOT DOTNET)
    message("compileUnityGlue SKIPPED: no dotnet")
    return()
endif()
get_filename_component(_root "${DOTNET}" REALPATH)
get_filename_component(_root "${_root}" DIRECTORY)
file(GLOB _csc "${_root}/sdk/*/Roslyn/bincore/csc.dll")
file(GLOB _refdirs "${_root}/packs/Microsoft.NETCore.App.Ref/*/ref/net*")
if (NOT _csc OR NOT _refdirs)
    message("compileUnityGlue SKIPPED: no Roslyn csc.dll or reference assemblies beside ${DOTNET}")
    return()
endif()
list(SORT _csc)
list(GET _csc -1 _csc)
list(SORT _refdirs)
list(GET _refdirs -1 _refdir)
file(GLOB _refs "${_refdir}/*.dll")
set(_args "")
foreach (_ref IN LISTS _refs)
    list(APPEND _args "-r:${_ref}")
endforeach()
file(MAKE_DIRECTORY "${WORK}")
execute_process(
    COMMAND "${DOTNET}" "${_csc}" -nologo -target:library -nullable:disable
            -warnaserror+ "-out:${WORK}/UsdBrainAnimatorGlue.dll" ${_args}
            "${SOURCE_DIR}/unity/templates/UsdBrainAnimatorGlue.cs"
            "${SOURCE_DIR}/unity/tests/UnityEngineStub.cs"
    RESULT_VARIABLE _result
    OUTPUT_VARIABLE _out
    ERROR_VARIABLE _out)
if (NOT _result EQUAL 0)
    message(FATAL_ERROR "the Unity glue does not compile against the stub:\n${_out}")
endif()
message("compileUnityGlue: ok")

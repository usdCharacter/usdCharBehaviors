# One brainbake case, run with cmake -P:
#   -DCASE=<case> -DBRAINBAKE=<tool> -DFIXTURES=<dir> -DWORK_DIR=<dir>
#
#   bake     a stage with two published taps: the .rigexec, the .brainexec
#            and brains.json are written and the pair checks
#   rebuild  two bakes of one stage are byte-identical
#   churn    a .brainexec checked against another rig's bake, or another
#            bake of its rig, is refused with the message to recompile
#   publish  a tap the rig does not publish fails with a warning naming it;
#            --publish publishes it; a --publish entry naming no op output
#            fails the bake
cmake_minimum_required(VERSION 3.20)

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

function(bake expected out)
    execute_process(COMMAND "${BRAINBAKE}" ${ARGN}
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if (NOT status STREQUAL "${expected}")
        message(FATAL_ERROR "brainbake ${ARGN}: exit ${status}, expected "
                            "${expected}\nstdout:\n${stdout}\nstderr:\n${stderr}")
    endif()
    set(${out} "${stdout}${stderr}" PARENT_SCOPE)
endfunction()

function(expect_in text pattern)
    string(FIND "${text}" "${pattern}" at)
    if (at EQUAL -1)
        message(FATAL_ERROR "expected '${pattern}' in:\n${text}")
    endif()
endfunction()

if (CASE STREQUAL "bake")
    bake(0 out "${FIXTURES}/ik_tap_brain.usda" -o "${WORK_DIR}/out")
    foreach (file Rig.rigexec IkAsset_Brain.brainexec brains.json)
        if (NOT EXISTS "${WORK_DIR}/out/${file}")
            message(FATAL_ERROR "${file} was not written:\n${out}")
        endif()
    endforeach()
    file(READ "${WORK_DIR}/out/brains.json" manifest)
    expect_in("${manifest}" "\"file\": \"Rig.rigexec\"")
    expect_in("${manifest}" "/IkAsset/Rig/Movers/Signals/HandReach.out")
    expect_in("${manifest}" "\"file\": \"IkAsset_Brain.brainexec\"")
    bake(0 out --check "${WORK_DIR}/out/Rig.rigexec"
         "${WORK_DIR}/out/IkAsset_Brain.brainexec")
    expect_in("${out}" "runs against")
elseif (CASE STREQUAL "rebuild")
    bake(0 out "${FIXTURES}/ik_control_brain.usda" -o "${WORK_DIR}/a" --quiet)
    bake(0 out "${FIXTURES}/ik_control_brain.usda" -o "${WORK_DIR}/b" --quiet)
    foreach (file Rig.rigexec IkAsset_Brain.brainexec brains.json)
        file(SHA256 "${WORK_DIR}/a/${file}" first)
        file(SHA256 "${WORK_DIR}/b/${file}" second)
        if (NOT first STREQUAL second)
            message(FATAL_ERROR "${file} differs between two bakes")
        endif()
    endforeach()
elseif (CASE STREQUAL "churn")
    bake(0 out "${FIXTURES}/ik_tap_brain.usda" -o "${WORK_DIR}/ik" --quiet)
    bake(0 out "${FIXTURES}/layer_brain.usda" -o "${WORK_DIR}/layer" --quiet)
    bake(1 out --check "${WORK_DIR}/layer/Rig.rigexec"
         "${WORK_DIR}/ik/IkAsset_Brain.brainexec")
    expect_in("${out}" "recompile")
    # Each pair runs; the same rig baked with another set of published op
    # outputs is another table, and refused the same way.
    bake(1 out --check "${WORK_DIR}/layer/Rig.rigexec"
         "${WORK_DIR}/layer/LayerAsset_Brain.brainexec"
         "${WORK_DIR}/ik/IkAsset_Brain.brainexec")
    expect_in("${out}" "runs against")
    bake(0 out "${FIXTURES}/ik_unpublished_brain.usda" -o "${WORK_DIR}/arm"
         --publish /IkAsset/Rig/Solvers/ArmIK.out --quiet)
    bake(1 out --check "${WORK_DIR}/arm/Rig.rigexec"
         "${WORK_DIR}/ik/IkAsset_Brain.brainexec")
    expect_in("${out}" "recompile")
elseif (CASE STREQUAL "publish")
    bake(1 out "${FIXTURES}/ik_unpublished_brain.usda" -o "${WORK_DIR}/no")
    expect_in("${out}" "warning: </IkAsset/Brain> taps </IkAsset/Rig/Solvers/ArmIK.out>")
    expect_in("${out}" "publishes no op outputs at all")
    bake(0 out "${FIXTURES}/ik_unpublished_brain.usda" -o "${WORK_DIR}/yes"
         --publish /IkAsset/Rig/Solvers/ArmIK.out)
    expect_in("${out}" "1 op outputs")
    bake(1 out "${FIXTURES}/ik_unpublished_brain.usda" -o "${WORK_DIR}/bad"
         --publish /IkAsset/Rig/Controls/HandIK.nothing)
    expect_in("${out}" "bake-publish")
else()
    message(FATAL_ERROR "unknown case '${CASE}'")
endif()

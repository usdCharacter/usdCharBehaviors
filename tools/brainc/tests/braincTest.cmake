# The brainc command line tests. One script, one case per run:
#   cmake -DCASE=<name> -DBRAINC=<brainc> -DSOURCE_DIR=<checkout>
#         -DWORK_DIR=<scratch> [-DCASES_DIR=<negative layers>]
#         -P braincTest.cmake
# brainc is run without PXR_PLUGINPATH_NAME: it must find the schema
# plugin by itself.
cmake_minimum_required(VERSION 3.26)

foreach (_required CASE BRAINC SOURCE_DIR WORK_DIR)
    if (NOT DEFINED ${_required})
        message(FATAL_ERROR "braincTest.cmake needs -D${_required}=")
    endif()
endforeach()

set(EXAMPLES "${SOURCE_DIR}/examples")
set(GOLDEN "${CMAKE_CURRENT_LIST_DIR}/golden")
set(BALL_RIGEXEC
    "${SOURCE_DIR}/libs/brainRig/tests/fixtures/tutorial_rolling_ball.rigexec")
set(OUT "${WORK_DIR}/${CASE}")
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")

# Runs brainc with ARGN from OUT. Sets RESULT, STDOUT and STDERR.
function(brainc)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env --unset=PXR_PLUGINPATH_NAME
                "${BRAINC}" ${ARGN}
        WORKING_DIRECTORY "${OUT}"
        RESULT_VARIABLE _result
        OUTPUT_VARIABLE _stdout
        ERROR_VARIABLE _stderr)
    set(RESULT "${_result}" PARENT_SCOPE)
    set(STDOUT "${_stdout}" PARENT_SCOPE)
    set(STDERR "${_stderr}" PARENT_SCOPE)
endfunction()

function(expect_status want)
    if (NOT RESULT STREQUAL "${want}")
        message(FATAL_ERROR
            "${CASE}: exit status ${RESULT}, expected ${want}\n"
            "stdout:\n${STDOUT}\nstderr:\n${STDERR}")
    endif()
endfunction()

function(expect_stderr text)
    string(FIND "${STDERR}" "${text}" _at)
    if (_at EQUAL -1)
        message(FATAL_ERROR
            "${CASE}: stderr does not hold \"${text}\":\n${STDERR}")
    endif()
endfunction()

function(expect_no_stderr text)
    string(FIND "${STDERR}" "${text}" _at)
    if (NOT _at EQUAL -1)
        message(FATAL_ERROR "${CASE}: stderr holds \"${text}\":\n${STDERR}")
    endif()
endfunction()

function(expect_file path)
    if (NOT EXISTS "${path}")
        message(FATAL_ERROR "${CASE}: ${path} was not written\n${STDERR}")
    endif()
endfunction()

function(expect_no_files directory)
    file(GLOB _files "${directory}/*")
    if (_files)
        message(FATAL_ERROR "${CASE}: files were written: ${_files}")
    endif()
endfunction()

function(expect_same a b)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E compare_files "${a}" "${b}"
        RESULT_VARIABLE _differ)
    if (_differ)
        message(FATAL_ERROR "${CASE}: ${a} and ${b} differ")
    endif()
endfunction()

# Compares TEXT with the golden file; -DUPDATE_GOLDEN=ON rewrites it.
function(expect_golden name text)
    # The .brainexec format version is the compiler's, not the stage's:
    # keep it out of the comparison.
    string(REGEX REPLACE "\"formatVersion\": [0-9]+" "\"formatVersion\": N"
        text "${text}")
    if (UPDATE_GOLDEN)
        file(WRITE "${GOLDEN}/${name}" "${text}")
        return()
    endif()
    file(READ "${GOLDEN}/${name}" _want)
    if (NOT text STREQUAL _want)
        file(WRITE "${OUT}/${name}.actual" "${text}")
        message(FATAL_ERROR
            "${CASE}: output differs from ${GOLDEN}/${name}; the actual "
            "text is in ${OUT}/${name}.actual. After a deliberate change, "
            "rerun with -DUPDATE_GOLDEN=ON.")
    endif()
endfunction()

set(HERO "${EXAMPLES}/hero/hero_brain.usda")
set(HERO_TABLE "${EXAMPLES}/hero/hero_rig_table.json")
set(GUARD "${EXAMPLES}/guard/guard.usda")
set(GUARD_TABLE "${EXAMPLES}/guard/guard_rig_table.json")
set(BLEND "${EXAMPLES}/hero/hero_blend.usda")
set(BLEND_TABLE "${EXAMPLES}/hero/hero_blend_rig_table.json")
set(ROBOT "${EXAMPLES}/robot/g1_safety.usda")
set(ROBOT_TABLE "${EXAMPLES}/robot/g1_rig_table.json")

if (CASE STREQUAL "usage")
    brainc()
    expect_status(2)
    expect_stderr("usage: brainc")
    brainc("${HERO}")
    expect_status(2)
    expect_stderr("exactly one of --rigexec, --rig-table and --no-rig")
    brainc("${HERO}" --no-rig --rig-table "${HERO_TABLE}")
    expect_status(2)
    brainc("${HERO}" --no-rig --frobnicate)
    expect_status(2)
    expect_stderr("unknown option --frobnicate")
    brainc("${HERO}" --no-rig -o a.brainexec --out-dir b)
    expect_status(2)
    brainc("${HERO}" --no-rig --brain "not a path")
    expect_status(2)
    # A relative prefix matched no target and was once taken silently.
    brainc("${HERO}" --rig-table "${HERO_TABLE}" --rig-prefix Hero=/Other)
    expect_status(2)
    expect_stderr("does not hold two absolute prim paths")
    brainc("${HERO}" --no-rig --plugin-path "${OUT}")
    expect_status(2)
    expect_stderr("holds no plugInfo.json")
    # Two brains cannot share one -o.
    brainc("${GUARD}" --rig-table "${GUARD_TABLE}" -o one.brainexec)
    expect_status(2)
    expect_stderr("2 brains")
    brainc(--help)
    expect_status(0)
    expect_no_files("${OUT}")

elseif (CASE STREQUAL "hero")
    # One brain, the default output name, and the same bytes twice.
    brainc("${HERO}" --rig-table "${HERO_TABLE}" --out-dir first)
    expect_status(0)
    expect_file("${OUT}/first/Hero_Brain.brainexec")
    expect_file("${OUT}/first/brains.json")
    expect_stderr("/Hero/Brain:brain:id: warning [id-not-compiled]")
    expect_golden(hero_brains.json "${STDOUT}")
    brainc("${HERO}" --rig-table "${HERO_TABLE}" --out-dir second --quiet)
    expect_status(0)
    expect_same("${OUT}/first/Hero_Brain.brainexec"
                "${OUT}/second/Hero_Brain.brainexec")
    expect_same("${OUT}/first/brains.json" "${OUT}/second/brains.json")
    # -o and --brain name the same program.
    brainc("${HERO}" --rig-table "${HERO_TABLE}" --brain /Hero/Brain
           -o "${OUT}/named.brainexec")
    expect_status(0)
    expect_same("${OUT}/first/Hero_Brain.brainexec" "${OUT}/named.brainexec")
    # The input profile layered over the brain compiles to the same file.
    brainc("${EXAMPLES}/hero/hero_dcc.usda" --rig-table "${HERO_TABLE}"
           -o "${OUT}/dcc.brainexec")
    expect_status(0)
    expect_stderr("info [input-profile]")
    expect_same("${OUT}/first/Hero_Brain.brainexec" "${OUT}/dcc.brainexec")

elseif (CASE STREQUAL "check")
    brainc("${HERO}" --rig-table "${HERO_TABLE}" --check)
    expect_status(0)
    expect_no_files("${OUT}")
    expect_golden(hero_brains.json "${STDOUT}")
    brainc("${HERO}" --rig-table "${HERO_TABLE}" --check --out-dir nowhere)
    expect_status(0)
    expect_no_files("${OUT}")

elseif (CASE STREQUAL "strict")
    # The hero's one warning fails a strict run and writes nothing.
    brainc("${HERO}" --rig-table "${HERO_TABLE}" --strict)
    expect_status(1)
    expect_stderr("--strict: warnings are errors")
    expect_no_files("${OUT}")
    # A warning code can be waived.
    # (no-inertializer: a compiler that knows the inertialize op warns
    # that the hero's ToJump transition has none bound.)
    brainc("${HERO}" --rig-table "${HERO_TABLE}" --strict
           --no-warn id-not-compiled --no-warn no-inertializer)
    expect_status(0)
    expect_no_stderr("warning")
    expect_file("${OUT}/Hero_Brain.brainexec")

elseif (CASE STREQUAL "printDesc")
    brainc("${HERO}" --rig-table "${HERO_TABLE}" --check --print-desc)
    expect_status(0)
    expect_golden(hero_desc.txt "${STDOUT}")
    brainc("${GUARD}" --rig-table "${GUARD_TABLE}" --check --print-desc
           --brain /Guard/Mind)
    expect_status(0)
    expect_golden(guard_mind_desc.txt "${STDOUT}")
    # The blend and robot fields: clips, sync groups, inertializers, the
    # manip options, Safety limits and bridge joints.
    brainc("${BLEND}" --rig-table "${BLEND_TABLE}" --check --print-desc)
    expect_status(0)
    expect_golden(hero_blend_desc.txt "${STDOUT}")
    brainc("${ROBOT}" --rig-table "${ROBOT_TABLE}" --check --print-desc
           --print-program)
    expect_status(0)
    expect_golden(robot_desc.txt "${STDOUT}")
    brainc("${HERO}" --rig-table "${HERO_TABLE}" --check --print-program)
    expect_status(0)
    string(FIND "${STDOUT}" "op 1 Landed bool.and v1" _at)
    if (_at EQUAL -1)
        message(FATAL_ERROR "printDesc: --print-program:\n${STDOUT}")
    endif()

elseif (CASE STREQUAL "manifest")
    # Two brains: both files, in tick order, and the upstream link.
    brainc("${GUARD}" --rig-table "${GUARD_TABLE}" --out-dir "${OUT}/a")
    expect_status(0)
    expect_file("${OUT}/a/Guard_Mind.brainexec")
    expect_file("${OUT}/a/Guard_Brain.brainexec")
    expect_file("${OUT}/a/brains.json")
    expect_stderr("/Bench/Seat:-: warning [not-compiled]")
    file(READ "${OUT}/a/brains.json" _manifest)
    expect_golden(guard_brains.json "${_manifest}")
    if (NOT STDOUT STREQUAL _manifest)
        message(FATAL_ERROR "manifest: stdout is not brains.json:\n${STDOUT}")
    endif()
    brainc("${GUARD}" --rig-table "${GUARD_TABLE}" --out-dir "${OUT}/b")
    expect_status(0)
    foreach (_file Guard_Mind.brainexec Guard_Brain.brainexec brains.json)
        expect_same("${OUT}/a/${_file}" "${OUT}/b/${_file}")
    endforeach()
    # One brain of the two: no manifest, and the link to the mind that is
    # not being compiled is not an error.
    brainc("${GUARD}" --rig-table "${GUARD_TABLE}" --brain /Guard/Brain
           --out-dir "${OUT}/c")
    expect_status(0)
    expect_same("${OUT}/a/Guard_Brain.brainexec" "${OUT}/c/Guard_Brain.brainexec")
    if (EXISTS "${OUT}/c/brains.json" OR EXISTS "${OUT}/c/Guard_Mind.brainexec")
        message(FATAL_ERROR "manifest: --brain wrote more than its brain")
    endif()
    # The robot end to end: its Safety and bridge are in the program.
    brainc("${ROBOT}" --rig-table "${ROBOT_TABLE}" --out-dir "${OUT}/r")
    expect_status(0)
    expect_no_stderr("[not-compiled]")
    expect_file("${OUT}/r/G1_Brain.brainexec")
    brainc("${ROBOT}" --rig-table "${ROBOT_TABLE}" --out-dir "${OUT}/r2")
    expect_status(0)
    expect_same("${OUT}/r/G1_Brain.brainexec" "${OUT}/r2/G1_Brain.brainexec")
    # The blended hero: the same bytes twice, and nothing to warn about
    # but brain:id (ToJump has its inertializer).
    brainc("${BLEND}" --rig-table "${BLEND_TABLE}" --out-dir "${OUT}/h")
    expect_status(0)
    expect_no_stderr("no-inertializer")
    brainc("${BLEND}" --rig-table "${BLEND_TABLE}" --out-dir "${OUT}/h2"
           --strict --no-warn id-not-compiled)
    expect_status(0)
    expect_same("${OUT}/h/Hero_Brain.brainexec" "${OUT}/h2/Hero_Brain.brainexec")

elseif (CASE STREQUAL "errors")
    # Diagnostics go to stderr as path:property: severity [code]: message,
    # the exit status is 1, and nothing is written.
    brainc("${HERO}" --no-rig)
    expect_status(1)
    expect_stderr("/Hero/Brain/PlantFootL:brain:target: error [rig-unbound]")
    expect_stderr("/Hero/Brain/FootContactL:brain:tap: error [rig-unbound]")
    expect_no_files("${OUT}")
    brainc("${HERO}" --rig-table "${HERO_TABLE}" --brain /Hero/Rig)
    expect_status(1)
    expect_stderr("/Hero/Rig:-: error [no-brain]")
    brainc("${HERO}" --rig-table "${HERO_TABLE}" --brain /Hero/Nothing)
    expect_status(1)
    expect_stderr("error [no-brain]")
    brainc("${OUT}/missing.usda" --no-rig)
    expect_status(1)
    expect_stderr("cannot open stage")
    brainc("${HERO}" --rig-table "${OUT}/missing.json")
    expect_status(1)
    expect_stderr("cannot open")
    file(WRITE "${OUT}/bad.json" "{ \"rigTable\": 1, \"inputs\": 3 }")
    brainc("${HERO}" --rig-table "${OUT}/bad.json")
    expect_status(1)
    expect_stderr("\"inputs\" is not an array")
    file(REMOVE "${OUT}/bad.json")
    # A stage with no brain at all.
    file(WRITE "${OUT}/empty.usda" "#usda 1.0\ndef Xform \"World\"\n{\n}\n")
    brainc("${OUT}/empty.usda" --no-rig)
    expect_status(1)
    expect_stderr("error [no-brain]: the stage has no BrainRoot prim")
    file(REMOVE "${OUT}/empty.usda")
    # Two prim paths that sanitise to one file name, and two that differ
    # only in case (one file on Windows and macOS): the second brain once
    # overwrote the first, and the manifest named one file twice.
    file(WRITE "${OUT}/collide.usda" "#usda 1.0\ndef \"A\"\n{\n"
         "    def BrainRoot \"B\"\n    {\n    }\n}\n"
         "def BrainRoot \"A_B\"\n{\n}\n")
    brainc("${OUT}/collide.usda" --no-rig --out-dir "${OUT}/collide")
    expect_status(1)
    expect_stderr("/A_B:-: error [file-collision]: this brain's output file A_B.brainexec is also the file of </A/B>")
    file(WRITE "${OUT}/case.usda" "#usda 1.0\ndef BrainRoot \"Hero\"\n{\n}\n"
         "def BrainRoot \"hero\"\n{\n}\n")
    brainc("${OUT}/case.usda" --no-rig --out-dir "${OUT}/collide")
    expect_status(1)
    expect_stderr("error [file-collision]")
    # A target to a deactivated output: the walk once failed without a
    # diagnostic, and brainc then wrote an empty .brainexec with status 0
    # (or, with --brain, compiled the state without its onEnter output).
    file(WRITE "${OUT}/inactive.usda" "#usda 1.0\n"
         "def BrainRoot \"Brain\"\n{\n"
         "    rel brain:entry = </Brain/M>\n"
         "    def BrainBlackboard \"BB\"\n    {\n        bool slot:go = 1\n    }\n"
         "    def BrainEvent \"Ev\" (\n        active = false\n    )\n    {\n"
         "        rel brain:trigger = </Brain/BB.slot:go>\n    }\n"
         "    def BrainStateMachine \"M\"\n    {\n"
         "        rel brain:initial = </Brain/M/S>\n"
         "        def BrainState \"S\"\n        {\n"
         "            rel brain:onEnter = </Brain/Ev>\n        }\n    }\n}\n")
    brainc("${OUT}/inactive.usda" --no-rig --out-dir "${OUT}/inactive")
    expect_status(1)
    expect_stderr("/Brain/M/S:brain:onEnter: error [unresolved-target]")
    brainc("${OUT}/inactive.usda" --no-rig --brain /Brain
           -o "${OUT}/inactive/one.brainexec")
    expect_status(1)
    expect_stderr("error [unresolved-target]")
    file(REMOVE "${OUT}/collide.usda" "${OUT}/case.usda" "${OUT}/inactive.usda")
    file(GLOB _left "${OUT}/collide/*" "${OUT}/inactive/*")
    if (_left)
        message(FATAL_ERROR "errors: files were written: ${_left}")
    endif()
    file(REMOVE_RECURSE "${OUT}/collide" "${OUT}/inactive")
    # A write that fails partway through a multi-brain run: the second
    # brain's file is a directory. The first brain's file was once left
    # behind; now nothing is written, not even a temporary.
    file(WRITE "${OUT}/partial.usda" "#usda 1.0\ndef BrainRoot \"A\"\n{\n}\n"
         "def BrainRoot \"B\"\n{\n}\n")
    file(MAKE_DIRECTORY "${OUT}/partial/B.brainexec")
    brainc("${OUT}/partial.usda" --no-rig --out-dir "${OUT}/partial")
    expect_status(1)
    expect_stderr("cannot write")
    expect_stderr("nothing was written")
    file(GLOB _left "${OUT}/partial/*")
    if (NOT _left STREQUAL "${OUT}/partial/B.brainexec")
        message(FATAL_ERROR "partial write: files were left: ${_left}")
    endif()
    # The same stage into a clean directory writes both and the manifest.
    brainc("${OUT}/partial.usda" --no-rig --out-dir "${OUT}/partial2")
    expect_status(0)
    expect_file("${OUT}/partial2/A.brainexec")
    expect_file("${OUT}/partial2/B.brainexec")
    expect_file("${OUT}/partial2/brains.json")
    file(GLOB _tmp "${OUT}/partial2/*.brainc-tmp")
    if (_tmp)
        message(FATAL_ERROR "temporaries were left: ${_tmp}")
    endif()
    file(REMOVE_RECURSE "${OUT}/partial" "${OUT}/partial2")
    file(REMOVE "${OUT}/partial.usda")
    if (DEFINED CASES_DIR AND EXISTS "${CASES_DIR}/cases.tsv")
        brainc("${CASES_DIR}/unknownProperty.usda"
               --rig-table "${CASES_DIR}/rig_table.json")
        expect_status(1)
        expect_stderr("/C/Brain:brain:tickrate: error [unknown-property]")
        # A compiler diagnostic, mapped back to the slot it is about.
        brainc("${CASES_DIR}/slotWriters.usda"
               --rig-table "${CASES_DIR}/rig_table.json")
        expect_status(1)
        expect_stderr("/C/Brain/Mem:slot:contact: error [slot-writers]")
        brainc("${CASES_DIR}/valid.usda"
               --rig-table "${CASES_DIR}/rig_table.json" --strict --check)
        expect_status(0)
    endif()
    expect_no_files("${OUT}")

elseif (CASE STREQUAL "rigexec")
    # Against a real baked rig.
    set(BALL "${EXAMPLES}/ball/ball_brain.usda")
    brainc("${BALL}" --rigexec "${BALL_RIGEXEC}" -o "${OUT}/ball.brainexec")
    expect_status(0)
    expect_file("${OUT}/ball.brainexec")
    brainc("${BALL}" --rigexec "${BALL_RIGEXEC}" -o "${OUT}/again.brainexec")
    expect_status(0)
    expect_same("${OUT}/ball.brainexec" "${OUT}/again.brainexec")
    # The rig's tables as a rig table file give the very same program.
    brainc(--print-rig-table --rigexec "${BALL_RIGEXEC}")
    expect_status(0)
    file(WRITE "${OUT}/ball_table.json" "${STDOUT}")
    brainc("${BALL}" --rig-table "${OUT}/ball_table.json"
           -o "${OUT}/table.brainexec")
    expect_status(0)
    expect_same("${OUT}/ball.brainexec" "${OUT}/table.brainexec")
    # A rig baked at another prim path than the stage has it at.
    file(READ "${BALL}" _text)
    string(REPLACE "BallAsset" "Shot" _text "${_text}")
    file(WRITE "${OUT}/shot.usda" "${_text}")
    brainc("${OUT}/shot.usda" --rigexec "${BALL_RIGEXEC}" --check)
    expect_status(1)
    expect_stderr("error [rig-target]")
    expect_stderr("no host input named '/Shot/Rig/Controls/Move.avars:tx'")
    brainc("${OUT}/shot.usda" --rigexec "${BALL_RIGEXEC}" --check
           --rig-prefix /Shot=/BallAsset)
    expect_status(0)
    # A tap against a file that publishes no op outputs says why.
    string(REPLACE "        def BrainEvent \"StartedRolling\""
        "        def BrainTapBinding \"Roll\"\n        {\n            rel brain:tap = </Shot/Rig/Controls/Move.avars:tx>\n            rel brain:slot = </Shot/Brain/Memory.slot:held>\n        }\n\n        def BrainEvent \"StartedRolling\""
        _tapped "${_text}")
    file(WRITE "${OUT}/tapped.usda" "${_tapped}")
    brainc("${OUT}/tapped.usda" --rigexec "${BALL_RIGEXEC}" --check
           --rig-prefix /Shot=/BallAsset)
    expect_status(1)
    expect_stderr("/Shot/Brain/Roll:brain:tap: error [rig-target]")
    expect_stderr("the bake must publish this output")
    brainc("${BALL}" --rigexec "${HERO_TABLE}")
    expect_status(1)
    # A control prim is its posed:space transform; the Controls scope's
    # prim-path transform input is refused, saying why.
    string(REPLACE "rel brain:target = </Shot/Rig/Controls/Move.avars:tx>"
        "rel brain:target = </Shot/Rig/Controls>" _scope "${_text}")
    file(WRITE "${OUT}/scope.usda" "${_scope}")
    brainc("${OUT}/scope.usda" --rigexec "${BALL_RIGEXEC}" --check
           --rig-prefix /Shot=/BallAsset)
    expect_status(1)
    expect_stderr("/Shot/Brain/MoveTx:brain:target: error [rig-target]")
    expect_stderr("anchored to the asset root")
    # The two-bone IK rig, with published op outputs, and the anim layers
    # rig: real bakes, byte-identical rebuilds, and the description.
    set(IK "${EXAMPLES}/ik/ik_brain.usda")
    set(IK_RIGEXEC "${EXAMPLES}/ik/two_bone_ik_taps.rigexec")
    brainc("${IK}" --rigexec "${IK_RIGEXEC}" -o "${OUT}/ik.brainexec")
    expect_status(0)
    brainc("${IK}" --rigexec "${IK_RIGEXEC}" -o "${OUT}/ik2.brainexec")
    expect_status(0)
    expect_same("${OUT}/ik.brainexec" "${OUT}/ik2.brainexec")
    brainc("${IK}" --rigexec "${IK_RIGEXEC}" --check --print-desc)
    expect_status(0)
    expect_golden(ik_desc.txt "${STDOUT}")
    brainc("${EXAMPLES}/layers/layers_brain.usda"
           --rigexec "${EXAMPLES}/layers/anim_layers.rigexec"
           -o "${OUT}/layers.brainexec")
    expect_status(0)
    expect_file("${OUT}/layers.brainexec")

else()
    message(FATAL_ERROR "braincTest.cmake: unknown case ${CASE}")
endif()
message(STATUS "brainc ${CASE}: ok")

# One braintrace command line case: cmake -DCASE=<case> -DBRAINTRACE=<exe>
#   -DTESTS_DIR=<this directory> -DWORK_DIR=<dir with the fixture programs>
#   -P braintraceTest.cmake
# Add -DUPDATE_GOLDENS=ON to rewrite the files under golden/ from what the
# tool prints now; review the diff like code.
cmake_minimum_required(VERSION 3.26)

foreach (_var CASE BRAINTRACE TESTS_DIR WORK_DIR)
    if (NOT DEFINED ${_var})
        message(FATAL_ERROR "braintraceTest.cmake needs -D${_var}=...")
    endif()
endforeach()

set(_program "${WORK_DIR}/example.brainexec")
set(_slow "${WORK_DIR}/example_slow.brainexec")
set(_dir "${WORK_DIR}/${CASE}")
file(MAKE_DIRECTORY "${_dir}")

# run(<expected exit> <output variable> <arguments...>): runs braintrace;
# fails unless it exits as expected. Sets <var> to stdout, <var>_ERR to
# stderr.
function(run expected var)
    execute_process(COMMAND "${BRAINTRACE}" ${ARGN}
        RESULT_VARIABLE _code OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    if (NOT _code STREQUAL "${expected}")
        message(FATAL_ERROR "braintrace ${ARGN}\nexited ${_code}, expected ${expected}\n"
                            "stdout:\n${_out}\nstderr:\n${_err}")
    endif()
    set(${var} "${_out}" PARENT_SCOPE)
    set(${var}_ERR "${_err}" PARENT_SCOPE)
endfunction()

function(expect_match text regex what)
    if (NOT "${text}" MATCHES "${regex}")
        message(FATAL_ERROR "${what}: no match for '${regex}' in:\n${text}")
    endif()
endfunction()

# golden(<text> <file>): compares with golden/<file>, or writes it.
function(golden text name)
    set(_file "${TESTS_DIR}/golden/${name}")
    if (UPDATE_GOLDENS)
        file(WRITE "${_file}" "${text}")
        message(STATUS "wrote ${_file}")
        return()
    endif()
    if (NOT EXISTS "${_file}")
        message(FATAL_ERROR "no golden ${_file}; run with -DUPDATE_GOLDENS=ON")
    endif()
    file(READ "${_file}" _expected)
    if (NOT text STREQUAL _expected)
        file(WRITE "${_dir}/${name}.actual" "${text}")
        message(FATAL_ERROR "the output differs from ${_file}; it is in "
                            "${_dir}/${name}.actual (rerun with -DUPDATE_GOLDENS=ON "
                            "for a deliberate change)")
    endif()
endfunction()

# record(<out> <script> [options...])
function(record out script)
    run(0 _o record "${_program}" --script "${TESTS_DIR}/${script}" -o "${out}" ${ARGN})
endfunction()

if (CASE STREQUAL "usage")
    run(2 out)
    expect_match("${out_ERR}" "no command given" "no arguments")
    run(0 out --help)
    expect_match("${out}" "usage: braintrace info" "--help")
    run(2 out frobnicate x)
    expect_match("${out_ERR}" "unknown command frobnicate" "unknown command")
    run(2 out info)
    expect_match("${out_ERR}" "info takes 1 file" "missing file")
    run(2 out diff a)
    expect_match("${out_ERR}" "diff takes 2 files" "diff with one file")
    run(2 out record "${_program}" -o x)
    expect_match("${out_ERR}" "record needs --script and -o" "record without a script")
    run(2 out export x)
    expect_match("${out_ERR}" "exactly one of --csv and --json" "export without a format")
    run(2 out dump x --from 5 --to 2)
    expect_match("${out_ERR}" "--from is after --to" "inverted range")
    run(2 out dump x --bogus)
    expect_match("${out_ERR}" "unknown option --bogus" "unknown option")
    run(2 out record "${_program}" --script s -o x --keyframe 0)
    expect_match("${out_ERR}" "--keyframe needs" "keyframe 0")

elseif (CASE STREQUAL "record")
    set(_trace "${_dir}/hero.braintrace")
    record("${_trace}" hero.script --keyframe 8)
    run(0 out verify "${_trace}" --program "${_program}")
    expect_match("${out}" "^ok: 30 ticks re-simulated from 1 keyframe\\(s\\) of 31 frames"
                 "verify")
    run(0 out info "${_trace}" --program "${_program}")
    expect_match("${out}" "format: 1\n" "info format")
    expect_match("${out}" "program: [0-9a-f]+ \\(not embedded\\), the given program matches"
                 "info program")
    expect_match("${out}" "seed: 42\n" "info seed")
    expect_match("${out}" "keyframe interval: 8\n" "info interval")
    expect_match("${out}" "frames: 31 \\(keyframes 4\\), ticks 0..30\n" "info frames")
    expect_match("${out}" "complete: yes\n" "info complete")
    # The same script, the same bytes.
    record("${_dir}/again.braintrace" hero.script --keyframe 8)
    file(SHA256 "${_trace}" _a)
    file(SHA256 "${_dir}/again.braintrace" _b)
    if (NOT _a STREQUAL _b)
        message(FATAL_ERROR "two recordings of one script differ")
    endif()
    # Another seed is recorded as such.
    record("${_dir}/seeded.braintrace" hero.script --seed 7)
    run(0 out info "${_dir}/seeded.braintrace")
    expect_match("${out}" "seed: 7\n" "--seed")

elseif (CASE STREQUAL "dump")
    set(_trace "${_dir}/hero.braintrace")
    record("${_trace}" hero.script --keyframe 1000)
    run(0 out dump "${_trace}" --program "${_program}" --from 1 --to 20)
    golden("${out}" dump.txt)
    run(0 out dump "${_trace}" --program "${_program}" --from 10 --to 14 --json)
    golden("${out}" dump.json)
    run(0 out dump "${_trace}" --program "${_program}" --from 1 --to 30
        --slots verticalSpeed,0)
    golden("${out}" dump_slots.txt)
    # Without the program: indices only.
    run(0 out dump "${_trace}" --from 3 --to 3)
    expect_match("${out}" "tick 3\n  slot 0 = float2 0 0 \\(tick 3 confidence 1 source none\\)" "dump without labels")
    run(1 out dump "${_trace}" --slots nosuch --program "${_program}")
    expect_match("${out_ERR}" "no slot 'nosuch'" "unknown slot")

elseif (CASE STREQUAL "export")
    set(_trace "${_dir}/hero.braintrace")
    record("${_trace}" hero.script --keyframe 8)
    run(0 out export "${_trace}" --program "${_program}" --csv)
    golden("${out}" export.csv)
    run(0 out export "${_trace}" --program "${_program}" --json --from 5 --to 9
        --slots move,jump)
    golden("${out}" export.json)
    run(0 out export "${_trace}" --program "${_program}" --csv -o "${_dir}/out.csv")
    file(READ "${_dir}/out.csv" _file)
    run(0 csv export "${_trace}" --program "${_program}" --csv)
    if (NOT _file STREQUAL csv)
        message(FATAL_ERROR "export -o wrote other bytes than stdout")
    endif()

elseif (CASE STREQUAL "diff")
    record("${_dir}/a.braintrace" hero.script --keyframe 8)
    record("${_dir}/b.braintrace" hero.script --keyframe 8)
    record("${_dir}/c.braintrace" hero_other.script --keyframe 8)
    run(0 out diff "${_dir}/a.braintrace" "${_dir}/b.braintrace" --program "${_program}")
    expect_match("${out}" "^identical: 31 ticks compared \\(0..30\\)" "identical")
    run(1 out diff "${_dir}/a.braintrace" "${_dir}/c.braintrace" --program "${_program}")
    expect_match("${out}" "^first difference at tick 2 \\(input\\): tick 2: input 0 is push 1 event 1 source 0 in a, absent in b"
                 "different scripts")

elseif (CASE STREQUAL "diverge")
    set(_trace "${_dir}/hero.braintrace")
    record("${_trace}" hero.script --keyframe 8)
    # The recorded program, then one whose Land -> Ground blend is longer.
    run(0 out verify "${_trace}" --program "${_program}")
    run(1 out verify "${_trace}" --program "${_slow}")
    expect_match("${out}" "^diverged at tick [0-9]+ \\([a-z-]+\\): tick [0-9]+: "
                 "verify with another program")
    expect_match("${out}" "note: the program is not the one the trace was recorded with"
                 "verify note")
    run(0 out info "${_trace}" --program "${_slow}")
    expect_match("${out}" "THE GIVEN PROGRAM DIFFERS" "info with another program")
    run(1 out dump "${_trace}" --program "${_slow}")
    expect_match("${out_ERR}" "is not the one the trace was recorded with" "dump refuses")

elseif (CASE STREQUAL "errors")
    run(1 out record "${_program}" --script "${TESTS_DIR}/bad.script" -o "${_dir}/bad.braintrace")
    expect_match("${out_ERR}" "bad.script: line 2: 'perhaps' is not true, false, 1 or 0"
                 "bad script")
    run(1 out info "${_dir}/missing.braintrace")
    expect_match("${out_ERR}" "cannot open" "missing file")
    file(WRITE "${_dir}/not.braintrace" "hello")
    run(1 out info "${_dir}/not.braintrace")
    expect_match("${out_ERR}" "too short" "not a trace")
    run(1 out record "${_dir}/not.braintrace" --script "${TESTS_DIR}/hero.script" -o x)
    expect_match("${out_ERR}" "not.braintrace: " "not a program")
    # Bytes after the trailer (a file appended to, or overwritten in part):
    # the chunks still read, with a warning. Files cut inside a chunk are
    # covered by brainTraceResume and brainTraceFuzz.
    set(_trace "${_dir}/hero.braintrace")
    record("${_trace}" hero.script --keyframe 8)
    file(COPY_FILE "${_trace}" "${_dir}/cut.braintrace")
    file(APPEND "${_dir}/cut.braintrace" "garbage")
    run(0 out info "${_dir}/cut.braintrace")
    expect_match("${out}" "warning: the file has bytes after its trailer" "damaged tail")
    expect_match("${out_ERR}" "warning: .*cut.braintrace: " "damaged tail warning")
    run(0 out verify "${_dir}/cut.braintrace" --program "${_program}")
    expect_match("${out}" "^ok: 30 ticks" "verify a damaged tail")

elseif (CASE STREQUAL "embed")
    set(_trace "${_dir}/hero.braintrace")
    record("${_trace}" hero.script --embed)
    run(0 out verify "${_trace}")
    expect_match("${out}" "^ok: 30 ticks" "verify with the embedded program")
    run(0 out info "${_trace}")
    expect_match("${out}" "\\(embedded\\), the given program matches" "info embedded")
    run(0 out dump "${_trace}" --from 2 --to 2)
    expect_match("${out}" "machine 0 \"Main\" -> 1 \"Jump\"" "labels from the embedded program")
    record("${_dir}/bare.braintrace" hero.script)
    run(1 out verify "${_dir}/bare.braintrace")
    expect_match("${out_ERR}" "embeds no program; give --program" "no program")

else()
    message(FATAL_ERROR "unknown case ${CASE}")
endif()

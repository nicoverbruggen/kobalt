# Checks the resource gate of the comparator: a pass, one profile write in one page turn, a
# resource metric beyond its band, a resource scenario missing from the target, a run
# without resource scenarios, and the paired change of two quick.cmake runs.
cmake_minimum_required(VERSION 3.22)
set(root "${CMAKE_CURRENT_BINARY_DIR}/resource-gate")
file(REMOVE_RECURSE "${root}")
set(meta [=[{
    "subject":{"label":"fixture","sha":"0000000000000000000000000000000000000000"},
    "profile":"quick","parts":["perf"],"host":{},"device_failures":[]
}]=])

# One performance file with a turn scenario. `writes` lists the profile
# transactions of each turn, `cpu` the CPU time of each turn and `freed` the
# heap growth of each turn, which is negative.
function(write_run side writes cpu freed)
    file(MAKE_DIRECTORY "${root}/${side}")
    file(WRITE "${root}/${side}/meta.json" "${meta}")
    file(WRITE "${root}/${side}/perf-1.json" "{\"kind\":\"kobalt-perf\",\"scenarios\":[
        {\"id\":\"resources.turn.forward\",\"kind\":\"e2e\",\"unit\":\"ms\",\"paths\":[\"src/\"],
         \"samples_ms\":[3,3,3,3],\"resources\":true,\"counts\":[\"profile_transactions\"],
         \"expect\":{\"profile_transactions\":0},
         \"stages\":{\"profile_transactions\":[${writes}],\"cpu_ms\":[${cpu}],
                    \"rss_growth_kib\":[0,0,0,0],\"heap_growth_kib\":[${freed}],\"thread_cpu_ms.QThread\":[1,1,1,1]}}]}")
endfunction()

function(compare base target output)
    execute_process(COMMAND "${COMPARE}" --base "${root}/${base}" --target "${root}/${target}"
        --output "${root}/${output}" --config "${CONFIG}"
        RESULT_VARIABLE result OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT result STREQUAL "0")
        message(FATAL_ERROR "Comparator failed: ${stdout}\n${stderr}")
    endif()
endfunction()

# Fails unless the gate of `output` has `verdict` and the report names `text`.
function(check output verdict text)
    file(READ "${root}/${output}/report.json" report)
    file(READ "${root}/${output}/report.md" markdown)
    string(JSON gate GET "${report}" gate verdict)
    if(NOT gate STREQUAL verdict)
        message(FATAL_ERROR "${output}: expected the gate to ${verdict}, got ${gate}: ${markdown}")
    endif()
    string(FIND "${markdown}" "${text}" found)
    if(found LESS 0)
        message(FATAL_ERROR "${output}: the report omitted \"${text}\": ${markdown}")
    endif()
endfunction()

write_run(base "0,0,0,0" "4,4,4,4" "-50000,-50000,-50000,-50000")
# Freeing 3% less memory than the base is within the band, and so is a
# small growth where the base freed memory in one sample.
write_run(same "0,0,0,0" "4,4,5,4" "-48500,-48500,-48500,-48500")
write_run(reclaimed "0,0,0,0" "4,4,4,4" "-5000,0,0,0")
write_run(small "0,0,0,0" "4,4,4,4" "100,0,0,0")
write_run(write "0,0,1,0" "4,4,4,4" "-50000,-50000,-50000,-50000")
write_run(cpu "0,0,0,0" "9,9,9,9" "-50000,-50000,-50000,-50000")
compare(base same same)
check(same pass "Resource gate: pass.")
write_run(incomplete "0,0,0,0" "4,4,4,4" "-50000,-50000,-50000,-50000")
string(JSON incomplete_meta SET "${meta}" perf_failures 1)
file(WRITE "${root}/incomplete/meta.json" "${incomplete_meta}")
compare(base incomplete incomplete-target)
check(incomplete-target fail "Performance processes failed in the target run.")
compare(incomplete base incomplete-base)
check(incomplete-base fail "Performance processes failed in the base run.")
# Thread names are not compared.
file(READ "${root}/same/report.json" report)
string(FIND "${report}" "thread_cpu_ms" thread)
if(NOT thread LESS 0)
    message(FATAL_ERROR "A thread's CPU time became a compared metric: ${report}")
endif()
compare(reclaimed small small)
check(small pass "Resource gate: pass.")
compare(base write write)
check(write fail "`resources.turn.forward:profile_transactions` is above 0 in 1 of 4 samples")
compare(base cpu cpu)
check(cpu fail "`resources.turn.forward:cpu_ms` is slower")

# Linux counts 512-byte units in ru_oublock. Exercise the block metric
# independently so a disk_written_bytes failure cannot mask a missed gate.
function(write_io side os blocks calls)
    file(MAKE_DIRECTORY "${root}/${side}")
    string(JSON metadata SET "${meta}" host os "\"${os}\"")
    file(WRITE "${root}/${side}/meta.json" "${metadata}")
    file(WRITE "${root}/${side}/perf-1.json" "{\"kind\":\"kobalt-perf\",\"scenarios\":[
        {\"id\":\"resources.layout\",\"kind\":\"e2e\",\"unit\":\"ms\",\"samples_ms\":[3],
         \"resources\":true,\"stages\":{\"block_writes\":[${blocks}],\"write_calls\":[${calls}]}}]}")
endfunction()

write_io(io-base "Linux 7.3.9" 48 4)
write_io(io-small "Linux 7.3.9" 80 4)
write_io(io-limit "Linux 7.3.9" 176 4)
write_io(io-calls "Linux 7.3.9" 48 8)
compare(io-base io-small io-blocks)
check(io-blocks pass "`resources.layout:block_writes` | 48.00 count | 80.00 count")
compare(io-base io-limit io-bytes)
check(io-bytes fail "`resources.layout:block_writes` is higher")
compare(io-base io-calls io-operations)
check(io-operations fail "`resources.layout:write_calls` is higher")

# Both runs must identify Linux, including any per-process host records.
write_io(io-unknown "" 48 4)
write_io(io-mac "15.5" 80 4)
compare(io-unknown io-small io-no-os)
check(io-no-os fail "`resources.layout:block_writes` is higher")
compare(io-base io-mac io-mixed)
check(io-mixed fail "`resources.layout:block_writes` is higher")
file(READ "${root}/io-small/meta.json" io_meta)
string(JSON io_meta SET "${io_meta}" measurement_hosts [=[ [{"os":"Linux 7.3.9"},{}] ]=])
file(WRITE "${root}/io-small/meta.json" "${io_meta}")
compare(io-base io-small io-unknown-process)
check(io-unknown-process fail "`resources.layout:block_writes` is higher")

# Turn CPU doubled, but the spread is too large to judge the change.
write_run(noisy "0,0,0,0" "2,2,14,14" "-50000,-50000,-50000,-50000")
compare(base noisy noisy)
check(noisy pass "resources.turn.forward:cpu_ms is noisy")
file(READ "${root}/noisy/report.json" report)
string(JSON warning GET "${report}" flags 0)
if(NOT warning MATCHES "resources.turn.forward:cpu_ms is noisy")
    message(FATAL_ERROR "Noisy turn CPU was missing from the report summary: ${warning}")
endif()

file(MAKE_DIRECTORY "${root}/missing")
file(WRITE "${root}/missing/meta.json" "${meta}")
file(WRITE "${root}/missing/perf-1.json" [=[{"kind":"kobalt-perf","scenarios":[
    {"id":"book.open","kind":"e2e","unit":"ms","paths":[],"samples_ms":[30],"stages":{}}]}]=])
compare(base missing missing)
check(missing fail "`resources.turn.forward` was not measured in the target")
compare(missing missing none)
check(none "not measured" "Not checked: neither run has resource scenarios.")

function(set_affinity run cpus)
    file(READ "${root}/${run}/meta.json" metadata)
    string(JSON metadata SET "${metadata}" host perf_cpus "\"${cpus}\"")
    file(WRITE "${root}/${run}/meta.json" "${metadata}")
endfunction()

function(check_perf output compared)
    file(READ "${root}/${output}/report.json" report)
    string(JSON actual GET "${report}" perf compared)
    if(NOT actual STREQUAL compared)
        message(FATAL_ERROR "${output}: expected performance compared=${compared}, got ${actual}")
    endif()
endfunction()

write_run(pinned "0,0,0,0" "4,4,4,4" "-50000,-50000,-50000,-50000")
set_affinity(pinned "2-3")
compare(pinned pinned pinned-same)
check(pinned-same pass "Resource gate: pass.")
check_perf(pinned-same ON)

set_affinity(same "4-5")
compare(pinned same pinned-different)
check(pinned-different fail "Performance CPU affinity differs: base 2-3, target 4-5.")
check_perf(pinned-different OFF)

compare(base pinned unknown-pinned)
check(unknown-pinned fail "Performance CPU affinity differs: base unrecorded or unpinned, target 2-3.")
check_perf(unknown-pinned OFF)
set_affinity(base "")
compare(base pinned unpinned-pinned)
check(unpinned-pinned fail "Performance CPU affinity differs: base unrecorded or unpinned, target 2-3.")
compare(base noisy unpinned-legacy)
check(unpinned-legacy pass "Resource gate: pass.")
check_perf(unpinned-legacy ON)

file(MAKE_DIRECTORY "${root}/tests-only")
string(JSON test_meta SET "${meta}" parts [=[["tests"]]=])
file(WRITE "${root}/tests-only/meta.json" "${test_meta}")
compare(tests-only pinned tests-perf)
check(tests-perf pass "a run has no performance results.")
check_perf(tests-perf OFF)

file(COPY "${root}/missing/" DESTINATION "${root}/perf-only")
set_affinity(missing "2-3")
set_affinity(perf-only "4-5")
compare(missing perf-only different-perf-only)
check(different-perf-only "not measured" "Performance CPU affinity differs:")
check_perf(different-perf-only OFF)

execute_process(COMMAND "${COMPARE}" --base "${root}/pinned" --target "${root}/same"
    --output "${root}/calibration" --config "${CONFIG}"
    --calibration "${root}/calibration.json" --record-calibration
    RESULT_VARIABLE result)
if(NOT result STREQUAL "0" OR EXISTS "${root}/calibration.json")
    message(FATAL_ERROR "A pair with different CPU affinities must not be used for calibration")
endif()

# Two runs from quick.cmake: their processes ran in pairs under the same
# names. The paired change is the median change within a pair, here 10%, 20%
# and 30%. A scenario that only the target measured is named, not compared.
string(JSON paired_meta SET "${meta}" paired true)
foreach(side paired-base paired-target)
    file(MAKE_DIRECTORY "${root}/${side}")
    file(WRITE "${root}/${side}/meta.json" "${paired_meta}")
endforeach()
foreach(pair 1 2 3)
    math(EXPR target "100 + ${pair} * 10")
    file(WRITE "${root}/paired-base/perf-${pair}.json" "{\"kind\":\"kobalt-perf\",\"scenarios\":[
        {\"id\":\"page.turn\",\"kind\":\"e2e\",\"unit\":\"ms\",\"paths\":[\"src/\"],\"samples_ms\":[100]}]}")
    file(WRITE "${root}/paired-target/perf-${pair}.json" "{\"kind\":\"kobalt-perf\",\"scenarios\":[
        {\"id\":\"page.turn\",\"kind\":\"e2e\",\"unit\":\"ms\",\"paths\":[\"src/\"],\"samples_ms\":[${target}]},
        {\"id\":\"contents.jump\",\"kind\":\"e2e\",\"unit\":\"ms\",\"paths\":[\"src/\"],\"samples_ms\":[5]}]}")
endforeach()
compare(paired-base paired-target paired)
check(paired "not measured" "| +20.0% (+10.0% to +30.0%)")
check(paired "not measured" "`contents.jump` (target only)")
file(READ "${root}/paired/report.json" report)
string(JSON pairs GET "${report}" perf metrics 0 pairs)
if(NOT pairs EQUAL 3)
    message(FATAL_ERROR "Expected three pairs, got ${pairs}")
endif()

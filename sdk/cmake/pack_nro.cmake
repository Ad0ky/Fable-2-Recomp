# Port 2257: rexglue_switch_add_nro's last step: OUT packed from PLAIN (sdk/switch_pack/pack_nro.py). No zstd at hand (its exit code 3): PLAIN
# copied to OUT, with a warning. Any other failure ends the build: a half-made NRO is never left under the program's name.
#   cmake -DPYTHON=.. -DPLAIN=.. -DOUT=.. -DLOADER=.. -DLEVEL=19 -P pack_nro.cmake
file(REMOVE "${OUT}")
execute_process(COMMAND "${PYTHON}" -I "${CMAKE_CURRENT_LIST_DIR}/../switch_pack/pack_nro.py" "${PLAIN}" "${OUT}" --loader "${LOADER}"
    --level "${LEVEL}" RESULT_VARIABLE rc)
if(rc EQUAL 3)
  message(WARNING "the NRO is not packed: no zstd for Python (3.14 has it, or: pip install zstandard) and no zstd program")
  execute_process(COMMAND "${CMAKE_COMMAND}" -E copy "${PLAIN}" "${OUT}" RESULT_VARIABLE rc)
endif()
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "packing ${PLAIN} failed (${rc})")
endif()

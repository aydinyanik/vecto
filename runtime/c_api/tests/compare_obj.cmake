# GAME-070: runs the C API sample and `vchar pose ... --vertices --indices` on the same file,
# action and frame, then compares the two with vecto_runtime_c_api_obj_compare.
#
#   cmake -DVCHAR=<vchar> -DSAMPLE=<vrt_pose_obj> -DCOMPARE=<obj_compare> -DFILE=<file.vchar>
#         -DACTION=<action> -DFRAME=<frame> -DOUT=<output stem> -P compare_obj.cmake

foreach(_variable VCHAR SAMPLE COMPARE FILE ACTION FRAME OUT)
  if(NOT DEFINED ${_variable})
    message(FATAL_ERROR "compare_obj.cmake: ${_variable} is not set")
  endif()
endforeach()

execute_process(COMMAND "${VCHAR}" pose "${FILE}" "${ACTION}" "${FRAME}" --vertices --indices
                OUTPUT_FILE "${OUT}.vchar.txt" RESULT_VARIABLE _result)
if(NOT _result EQUAL 0)
  message(FATAL_ERROR "vchar pose failed (${_result})")
endif()

execute_process(COMMAND "${SAMPLE}" "${FILE}" "${ACTION}" "${FRAME}" "${OUT}.obj" RESULT_VARIABLE _result)
if(NOT _result EQUAL 0)
  message(FATAL_ERROR "vrt_pose_obj failed (${_result})")
endif()

execute_process(COMMAND "${COMPARE}" "${OUT}.obj" "${OUT}.vchar.txt" RESULT_VARIABLE _result)
if(NOT _result EQUAL 0)
  message(FATAL_ERROR "the sample's OBJ differs from vchar pose (${_result})")
endif()

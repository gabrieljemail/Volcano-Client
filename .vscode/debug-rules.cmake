# CMAKE_PROJECT_INCLUDE for the VS Code debug build only (it runs after project(), when the CXX rules exist) (see tasks.json "Debug: Configure").
# CMakeLists.txt puts -O3 on the target; the last -O flag wins, so adding -O0 after <FLAGS> in every rule that uses the
# flags (compile, PCH and module BMI builds, and the clang-scan-deps step, which must agree with the PCH) gives real
# debug codegen: locals stay inspectable and stepping follows the source. CMakeLists.txt itself is untouched.
foreach(_rule CMAKE_CXX_COMPILE_OBJECT CMAKE_CXX_SCANDEP_SOURCE CMAKE_CXX_PREPROCESS_SOURCE CMAKE_CXX_CREATE_ASSEMBLY_SOURCE)
    if(DEFINED ${_rule})
        string(REPLACE "<FLAGS>" "<FLAGS> -O0" ${_rule} "${${_rule}}")
    endif()
endforeach()

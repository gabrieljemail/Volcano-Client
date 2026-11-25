# Makes LINK a link to the directory TARGET, if it is not there already:
#   cmake -DLINK=<new path> -DTARGET=<existing directory> -P LinkDirectory.cmake
# A junction on Windows (no administrator rights or developer mode needed, unlike a symlink), a symlink elsewhere.
if(NOT LINK OR NOT TARGET)
    message(FATAL_ERROR "LinkDirectory.cmake needs -DLINK= and -DTARGET=")
endif()
if(NOT IS_DIRECTORY "${TARGET}")
    message(FATAL_ERROR "Link target ${TARGET} is not a directory")
endif()
if(EXISTS "${LINK}" OR IS_SYMLINK "${LINK}")
    return()
endif()

get_filename_component(_parent "${LINK}" DIRECTORY)
file(MAKE_DIRECTORY "${_parent}")
if(CMAKE_HOST_WIN32)
    file(TO_NATIVE_PATH "${LINK}" _link)
    file(TO_NATIVE_PATH "${TARGET}" _target)
    execute_process(COMMAND cmd /c mklink /J "${_link}" "${_target}"
        RESULT_VARIABLE _result OUTPUT_QUIET ERROR_VARIABLE _error)
    if(NOT _result EQUAL 0)
        message(WARNING "Could not link ${LINK} to ${TARGET}: ${_error}")
    endif()
else()
    file(CREATE_LINK "${TARGET}" "${LINK}" SYMBOLIC)
endif()

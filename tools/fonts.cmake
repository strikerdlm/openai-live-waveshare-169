function(pocket_fonts target)
    if(NOT PYTHON)
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        set(PYTHON "${Python3_EXECUTABLE}")
    endif()
    set(path "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    set(fonts "${path}/../sdk/examples/common/fonts")
    set(result "${CMAKE_CURRENT_BINARY_DIR}/font_data.hpp")
    add_custom_command(OUTPUT "${result}"
        COMMAND "${PYTHON}" "${path}/fonts.py" "${fonts}" "${result}"
        DEPENDS "${path}/fonts.py" "${fonts}/live_font_16.c" "${fonts}/live_font_18.c"
                "${fonts}/live_font_28.c" VERBATIM)
    target_sources(${target} PRIVATE "${result}")
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
endfunction()

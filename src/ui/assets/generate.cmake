function(knomi_generate_gifs output python)
    set(converter "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../../tools/bin2c.py")
    foreach(name wifi creality homing_green probing_green qgling_green input_shaping_green)
        set(asset "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/gif/${name}.gif")
        set(source "${CMAKE_CURRENT_BINARY_DIR}/gif_${name}.c")
        set(symbol "gif_${name}")
        if(name STREQUAL "wifi")
            set(symbol gif_welcome)
        endif()
        add_custom_command(OUTPUT "${source}"
            COMMAND "${python}" "${converter}" "${asset}" "${source}" "${symbol}"
            DEPENDS "${converter}" "${asset}"
            VERBATIM)
        list(APPEND sources "${source}")
    endforeach()
    set(${output} "${sources}" PARENT_SCOPE)
endfunction()

function(knomi_generate_telemetry_icons output python)
    set(assets "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    set(converter "${assets}/../../../tools/icons_to_c.py")
    set(source "${CMAKE_CURRENT_BINARY_DIR}/telemetry_icons.c")
    foreach(icon nozzle bed chamber hourglass stopwatch runout)
        list(APPEND icons "${assets}/icons/${icon}.png")
    endforeach()
    add_custom_command(OUTPUT "${source}"
        COMMAND "${python}" "${converter}" "${source}" ${icons}
        DEPENDS "${converter}" ${icons}
        VERBATIM)
    set(${output} "${source}" PARENT_SCOPE)
endfunction()

function(knomi_generate_heater_art output python byte_order)
    set(assets "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    set(converter "${assets}/../../../tools/heater_png_to_c.py")
    set(source "${CMAKE_CURRENT_BINARY_DIR}/heater_art.c")
    foreach(name nozzle_gray nozzle_red bed_gray bed_red)
        list(APPEND images "${assets}/images/${name}.png")
    endforeach()
    add_custom_command(OUTPUT "${source}"
        COMMAND "${python}" "${converter}" "${byte_order}" "${source}" ${images}
        DEPENDS "${converter}" ${images}
        VERBATIM)
    set(${output} "${source}" PARENT_SCOPE)
endfunction()
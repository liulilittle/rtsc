cmake_minimum_required(VERSION 3.20)

# Behavioural checks for the rtsc_gui command line.
#
# rtsc_gui owns its own main(), so the suite can only observe it as a process.
# These cases assert exit status and printed text. The no-microphone/no-camera
# cases are the exact switches the connection dialog emits when its boxes are
# unticked (mstsc_args.cpp ConnectionRequestToArgs): before batch1060 the
# front-end rejected them with "unsupported option" and exit 2, so every dialog
# connection with a disabled resource failed. The relay case pins the error
# message to the switch that actually exists (there is no RTSC_RELAY env).
#
# Invoked as:
#   cmake -DGUI=<path to rtsc_gui> -DCASE=<case> -DWORK_DIR=<dir>
#         -P gui_cli_check.cmake

if(NOT DEFINED GUI OR NOT DEFINED CASE)
    message(FATAL_ERROR "gui_cli_check.cmake requires -DGUI= and -DCASE=")
endif()
if(NOT EXISTS "${GUI}")
    message(FATAL_ERROR "gui binary not found: ${GUI}")
endif()
if(NOT DEFINED WORK_DIR OR WORK_DIR STREQUAL "")
    set(WORK_DIR "${CMAKE_CURRENT_BINARY_DIR}")
endif()
file(MAKE_DIRECTORY "${WORK_DIR}")

function(check_output label rc expect_exit text)
    if(NOT rc STREQUAL "${expect_exit}")
        message(FATAL_ERROR
                "CASE ${CASE} (${label}): exit status '${rc}', expected "
                "'${expect_exit}'. Output:\n${text}")
    endif()
    foreach(need IN LISTS must_have)
        string(FIND "${text}" "${need}" found)
        if(found EQUAL -1)
            message(FATAL_ERROR
                    "CASE ${CASE} (${label}): output is missing '${need}'. "
                    "Output:\n${text}")
        endif()
    endforeach()
    foreach(bad IN LISTS must_not_have)
        string(FIND "${text}" "${bad}" found)
        if(NOT found EQUAL -1)
            message(FATAL_ERROR
                    "CASE ${CASE} (${label}): output must not contain '${bad}'. "
                    "Output:\n${text}")
        endif()
    endforeach()
endfunction()

if(CASE STREQUAL "no_camera_help")
    # --no-camera is what the dialog emits for an unticked camera box. It must
    # be accepted (help exits 0) and must not reach the unsupported-option
    # rejection. The usage text must document it.
    execute_process(
        COMMAND "${GUI}" --no-camera --help
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        TIMEOUT 25)
    set(text "${out}${err}")
    set(must_have "--camera[=true|false]" "--no-camera" "usage: rtsc_gui")
    set(must_not_have "unsupported option")
    check_output("help" "${rc}" 0 "${text}")
elseif(CASE STREQUAL "no_microphone_help")
    # Same contract for the microphone box's off form.
    execute_process(
        COMMAND "${GUI}" --no-microphone --help
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        TIMEOUT 25)
    set(text "${out}${err}")
    set(must_have "--microphone[=true|false]" "--no-microphone" "usage: rtsc_gui")
    set(must_not_have "unsupported option")
    check_output("help" "${rc}" 0 "${text}")
elseif(CASE STREQUAL "no_audio_help")
    # Positive control: the clipboard/audio off forms already worked, so a
    # runner that rejects every --no-* switch is distinguishable from a
    # missing microphone/camera branch.
    execute_process(
        COMMAND "${GUI}" --no-audio --help
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        TIMEOUT 25)
    set(text "${out}${err}")
    set(must_have "--audio[=true|false]" "--no-audio" "usage: rtsc_gui")
    set(must_not_have "unsupported option")
    check_output("help" "${rc}" 0 "${text}")
elseif(CASE STREQUAL "microphone_camera_positive_forms")
    # The existing --microphone/--camera spellings must keep working after the
    # --no-* off forms are added: false, true and bare, plus the invalid-value
    # rejection. --save-rdp exits before any window or network work.
    set(saved "${WORK_DIR}/gui_cli_positive.rdp")

    file(REMOVE "${saved}")
    execute_process(
        COMMAND "${GUI}" 127.0.0.1 3389 d u p --microphone=false
                --camera=false --save-rdp "${saved}"
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        TIMEOUT 25)
    set(text "${out}${err}")
    set(must_have "saved connection file")
    set(must_not_have "unsupported option" "invalid --")
    check_output("false forms" "${rc}" 0 "${text}")
    if(NOT EXISTS "${saved}")
        message(FATAL_ERROR
                "CASE ${CASE} (false forms): no saved connection file at "
                "'${saved}'. Output:\n${text}")
    endif()

    file(REMOVE "${saved}")
    execute_process(
        COMMAND "${GUI}" 127.0.0.1 3389 d u p --microphone=true
                --camera=true --save-rdp "${saved}"
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        TIMEOUT 25)
    set(text "${out}${err}")
    set(must_have "saved connection file")
    set(must_not_have "unsupported option" "invalid --")
    check_output("true forms" "${rc}" 0 "${text}")

    file(REMOVE "${saved}")
    execute_process(
        COMMAND "${GUI}" 127.0.0.1 3389 d u p --microphone --camera
                --save-rdp "${saved}"
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        TIMEOUT 25)
    set(text "${out}${err}")
    set(must_have "saved connection file")
    set(must_not_have "unsupported option" "invalid --")
    check_output("bare forms" "${rc}" 0 "${text}")

    file(REMOVE "${saved}")
    execute_process(
        COMMAND "${GUI}" 127.0.0.1 3389 d u p --camera=maybe
                --save-rdp "${saved}"
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        TIMEOUT 25)
    set(text "${out}${err}")
    set(must_have "invalid --camera value 'maybe'")
    set(must_not_have "saved connection file")
    check_output("camera invalid value" "${rc}" 2 "${text}")

    file(REMOVE "${saved}")
    execute_process(
        COMMAND "${GUI}" 127.0.0.1 3389 d u p --microphone=maybe
                --save-rdp "${saved}"
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        TIMEOUT 25)
    set(text "${out}${err}")
    set(must_have "invalid --microphone value 'maybe'")
    set(must_not_have "saved connection file")
    check_output("microphone invalid value" "${rc}" 2 "${text}")
elseif(CASE STREQUAL "clipboard_audio_positive_forms")
    # Batch1063: usage documents --clipboard[=true|false] and --audio[=true|false],
    # so the bare forms must be accepted as =true (same convention as
    # --microphone/--camera). Read back the saved .rdp fields, not just the exit
    # status, so a "bare form parsed but ignored" no-op mutation is still caught.
    set(saved "${WORK_DIR}/gui_cli_clip_audio.rdp")

    file(REMOVE "${saved}")
    execute_process(
        COMMAND "${GUI}" 127.0.0.1 3389 d u p --clipboard --audio
                --save-rdp "${saved}"
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        TIMEOUT 25)
    set(text "${out}${err}")
    set(must_have "saved connection file")
    set(must_not_have "unsupported option" "invalid --")
    check_output("bare forms" "${rc}" 0 "${text}")
    if(NOT EXISTS "${saved}")
        message(FATAL_ERROR
                "CASE ${CASE} (bare forms): no saved file at '${saved}'. "
                "Output:\n${text}")
    endif()
    file(READ "${saved}" rdp)
    foreach(field IN ITEMS "redirectclipboard:i:1" "audiomode:i:0")
        string(FIND "${rdp}" "${field}" found)
        if(found EQUAL -1)
            message(FATAL_ERROR
                    "CASE ${CASE} (bare forms): saved .rdp is missing '${field}'. "
                    "Output:\n${text}")
        endif()
    endforeach()

    file(REMOVE "${saved}")
    execute_process(
        COMMAND "${GUI}" 127.0.0.1 3389 d u p --clipboard
                --save-rdp "${saved}"
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        TIMEOUT 25)
    set(text "${out}${err}")
    set(must_have "saved connection file")
    set(must_not_have "unsupported option" "invalid --")
    check_output("bare clipboard only" "${rc}" 0 "${text}")
    if(NOT EXISTS "${saved}")
        message(FATAL_ERROR
                "CASE ${CASE} (bare clipboard only): no saved file at '${saved}'. "
                "Output:\n${text}")
    endif()
    file(READ "${saved}" rdp)
    string(FIND "${rdp}" "redirectclipboard:i:1" found)
    if(found EQUAL -1)
        message(FATAL_ERROR
                "CASE ${CASE} (bare clipboard only): saved .rdp is missing "
                "'redirectclipboard:i:1'. Output:\n${text}")
    endif()

    file(REMOVE "${saved}")
    execute_process(
        COMMAND "${GUI}" 127.0.0.1 3389 d u p --audio
                --save-rdp "${saved}"
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        TIMEOUT 25)
    set(text "${out}${err}")
    set(must_have "saved connection file")
    set(must_not_have "unsupported option" "invalid --")
    check_output("bare audio only" "${rc}" 0 "${text}")
    if(NOT EXISTS "${saved}")
        message(FATAL_ERROR
                "CASE ${CASE} (bare audio only): no saved file at '${saved}'. "
                "Output:\n${text}")
    endif()
    file(READ "${saved}" rdp)
    string(FIND "${rdp}" "audiomode:i:0" found)
    if(found EQUAL -1)
        message(FATAL_ERROR
                "CASE ${CASE} (bare audio only): saved .rdp is missing "
                "'audiomode:i:0'. Output:\n${text}")
    endif()

    # Invariants: the accepted =false / --no-* forms must keep writing the
    # off values, and the bare (=true) form must still lose to a later --no-*.
    # These lock the unchanged-behavior requirement and kill "break --no-*"
    # mutations that the positive forms alone cannot catch.
    foreach(invcase IN ITEMS "--clipboard=false|--audio=false|0|1"
                             "--no-clipboard|--no-audio|0|1"
                             "--clipboard|--no-clipboard|0|0"
                             "--audio|--no-audio|1|1")
        string(REPLACE "|" ";" parts "${invcase}")
        list(GET parts 0 clipopt)
        list(GET parts 1 audopt)
        list(GET parts 2 clipval)
        list(GET parts 3 audval)
        file(REMOVE "${saved}")
        execute_process(
            COMMAND "${GUI}" 127.0.0.1 3389 d u p "${clipopt}" "${audopt}"
                    --save-rdp "${saved}"
            RESULT_VARIABLE rc
            OUTPUT_VARIABLE out
            ERROR_VARIABLE err
            TIMEOUT 25)
        set(text "${out}${err}")
        set(must_have "saved connection file")
        set(must_not_have "unsupported option" "invalid --")
        check_output("invariant ${clipopt} ${audopt}" "${rc}" 0 "${text}")
        if(NOT EXISTS "${saved}")
            message(FATAL_ERROR
                    "CASE ${CASE} (invariant ${clipopt} ${audopt}): no saved file. "
                    "Output:\n${text}")
        endif()
        file(READ "${saved}" rdp)
        string(FIND "${rdp}" "redirectclipboard:i:${clipval}" found)
        if(found EQUAL -1)
            message(FATAL_ERROR
                    "CASE ${CASE} (invariant ${clipopt} ${audopt}): missing "
                    "'redirectclipboard:i:${clipval}'. Output:\n${text}")
        endif()
        string(FIND "${rdp}" "audiomode:i:${audval}" found)
        if(found EQUAL -1)
            message(FATAL_ERROR
                    "CASE ${CASE} (invariant ${clipopt} ${audopt}): missing "
                    "'audiomode:i:${audval}'. Output:\n${text}")
        endif()
    endforeach()

    # Negative controls: invalid values, --no-* with a value, and prefix typos
    # must stay rejected exactly as before the fix.
    foreach(badcase IN ITEMS "--clipboard=maybe|--clipboard" "--audio=maybe|--audio"
                             "--no-clipboard=true|--no-clipboard=true"
                             "--no-audio=true|--no-audio=true"
                             "--clipboardfoo|--clipboardfoo"
                             "--audiofoo|--audiofoo")
        string(REGEX REPLACE "\\|.*$" "" opt "${badcase}")
        string(REGEX REPLACE "^[^|]*\\|" "" label "${badcase}")
        file(REMOVE "${saved}")
        execute_process(
            COMMAND "${GUI}" 127.0.0.1 3389 d u p "${opt}"
                    --save-rdp "${saved}"
            RESULT_VARIABLE rc
            OUTPUT_VARIABLE out
            ERROR_VARIABLE err
            TIMEOUT 25)
        set(text "${out}${err}")
        set(must_have "")
        if(opt MATCHES "^--clipboard=maybe" OR opt MATCHES "^--audio=maybe")
            set(must_have "invalid ")
        else()
            set(must_have "unsupported option")
        endif()
        set(must_not_have "saved connection file")
        check_output("negative ${label}" "${rc}" 2 "${text}")
    endforeach()
elseif(CASE STREQUAL "relay_bad_port")
    # --relay has no environment fallback: the failure text may only name the
    # switch that exists. Both a bad port and an empty host must be rejected
    # with the exact host:port message, not mention RTSC_RELAY.
    foreach(addr IN ITEMS "host:99999" ":3389")
        execute_process(
            COMMAND "${GUI}" 127.0.0.1 3389 d u p 1280 1024 headless
                    "--relay=${addr}" --ui-debug-port=1
            RESULT_VARIABLE rc
            OUTPUT_VARIABLE out
            ERROR_VARIABLE err
            TIMEOUT 25)
        set(text "${out}${err}")
        set(must_have "--relay must be host:port")
        set(must_not_have "RTSC_RELAY")
        check_output("relay ${addr}" "${rc}" 1 "${text}")
    endforeach()
elseif(CASE STREQUAL "usb_spec_bare_rejected")
    # --usb-spec=<spec> is the only documented form (usage: line 274). A bare
    # --usb-spec has no '=' value; before the fix the parser matched it and
    # read usb_spec_arg = a + 11 past the terminating NUL (UB / fail-open),
    # so it was accepted with rc=0 and a saved file. It must instead fall
    # through to the catch-all unsupported-option rejection at main.cpp:1247.
    set(saved "${WORK_DIR}/gui_cli_usb_spec_bare.rdp")

    # PRIMARY: reject the bare form, name the exact switch, never save.
    file(REMOVE "${saved}")
    execute_process(
        COMMAND "${GUI}" 127.0.0.1 3389 d u p --usb-spec
                --save-rdp "${saved}"
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        TIMEOUT 25)
    set(text "${out}${err}")
    set(must_have "unsupported option --usb-spec")
    set(must_not_have "saved connection file")
    check_output("bare usb-spec rejected" "${rc}" 2 "${text}")
    if(EXISTS "${saved}")
        message(FATAL_ERROR
                "CASE ${CASE} (bare usb-spec rejected): bare --usb-spec must "
                "not create a .rdp file. Output:\n${text}")
    endif()

    # Positive controls: every in-contract form must keep working.
    foreach(goodcase IN ITEMS "--usb-spec=ALL" "--usb-spec=VID_1234&PID_5678"
                               "--no-usb" "--usb-spec=")
        file(REMOVE "${saved}")
        execute_process(
            COMMAND "${GUI}" 127.0.0.1 3389 d u p "${goodcase}"
                    --save-rdp "${saved}"
            RESULT_VARIABLE rc
            OUTPUT_VARIABLE out
            ERROR_VARIABLE err
            TIMEOUT 25)
        set(text "${out}${err}")
        set(must_have "saved connection file")
        set(must_not_have "unsupported option" "invalid --")
        check_output("positive ${goodcase}" "${rc}" 0 "${text}")
        if(NOT EXISTS "${saved}")
            message(FATAL_ERROR
                    "CASE ${CASE} (positive ${goodcase}): no saved file at "
                    "'${saved}'. Output:\n${text}")
        endif()
    endforeach()

    # last-wins: --no-usb after --usb-spec=ALL must still be accepted (rc=0).
    file(REMOVE "${saved}")
    execute_process(
        COMMAND "${GUI}" 127.0.0.1 3389 d u p --usb-spec=ALL --no-usb
                --save-rdp "${saved}"
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        TIMEOUT 25)
    set(text "${out}${err}")
    set(must_have "saved connection file")
    set(must_not_have "unsupported option" "invalid --")
    check_output("last-wins no-usb" "${rc}" 0 "${text}")
    if(NOT EXISTS "${saved}")
        message(FATAL_ERROR
                "CASE ${CASE} (last-wins no-usb): no saved file at '${saved}'. "
                "Output:\n${text}")
    endif()
else()
    message(FATAL_ERROR "unknown CASE '${CASE}'")
endif()

message(STATUS "CASE ${CASE}: OK")

cmake_minimum_required(VERSION 3.25)

project(rtsc
    VERSION 0.1.0
    DESCRIPTION "RTSC - RDP client protocol stack (reverse-engineered from mstsc)"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W4 /WX /permissive- /Zc:__cplusplus /utf-8)
else()
    add_compile_options(-Wall -Wextra -Werror -Wpedantic)
endif()

add_library(rtsc_proto STATIC
    src/proto/byte_order.cpp
    src/proto/ber.cpp
    src/proto/tpkt.cpp
    src/proto/x224.cpp
    src/proto/rdp_neg.cpp
    src/proto/connection_initiation.cpp
    src/proto/mcs.cpp
    src/proto/mcs_domain.cpp
    src/proto/client_info.cpp
    src/proto/connect_machine.cpp
    src/proto/framing.cpp
    src/proto/licensing.cpp
    src/proto/share.cpp
    src/proto/capabilities.cpp
    src/proto/multimon.cpp
    src/proto/finalization.cpp
    src/proto/session_setup.cpp
    src/proto/licensing_machine.cpp
    src/proto/input.cpp
    src/proto/output.cpp
    src/proto/bitmap.cpp
    src/proto/channel.cpp
    src/proto/surface.cpp
    src/proto/cliprdr.cpp
    src/proto/drdynvc.cpp
    src/proto/display_control.cpp
    src/proto/rdpusb.cpp
    src/proto/rdpdr.cpp
    src/proto/smartcard.cpp
    src/proto/rdpsnd.cpp
    src/proto/rdp6.cpp
    src/proto/nsc.cpp
    src/proto/rfx.cpp
    src/proto/rfx_rlgr.cpp
    src/proto/rfx_dwt.cpp
    src/proto/rfx_quant.cpp
    src/proto/rfx_tile.cpp
    src/proto/rfx_progressive.cpp
    src/proto/rdpgfx.cpp
    src/proto/h264.cpp
src/proto/orders.cpp
src/proto/rop.cpp
src/proto/secondary.cpp
    src/proto/rail.cpp
    src/proto/gateway.cpp
    src/proto/bulk.cpp
    src/proto/rdpei.cpp
)
target_include_directories(rtsc_proto PUBLIC include)
# RDP 8.0 bulk decompressor header.
target_sources(rtsc_proto PRIVATE include/rtsc/proto/bulk.h)
target_link_libraries(rtsc_proto PUBLIC rtsc_crypto)

# rdpsnd (audio output) virtual channel handler. Platform neutral: it decodes
# the [MS-RDPEA] protocol and hands PCM to an injected AudioPlayer; the server
# half captures PCM from an injected AudioCaptureSource (sine_source for the
# deterministic test / v1 path, a WASAPI loopback backend in a later phase).
add_library(rtsc_rdpsnd STATIC
    src/channel/rdpsnd_client.cpp
    src/channel/rdpsnd_server.cpp
    src/audio/sine_source.cpp)
target_include_directories(rtsc_rdpsnd PUBLIC include)
target_link_libraries(rtsc_rdpsnd PUBLIC rtsc_proto)

# cliprdr (clipboard) virtual channel handler. Platform neutral: the handler
# reads and writes the local clipboard through the rtsc::clipboard interface;
# the Win32 backend is the platform implementation (user32).
add_library(rtsc_cliprdr STATIC
    src/channel/cliprdr_client.cpp
    src/channel/cliprdr_server.cpp
    src/clipboard/clipboard.cpp
    src/clipboard/drop_files.cpp)
target_include_directories(rtsc_cliprdr PUBLIC include)
target_link_libraries(rtsc_cliprdr PUBLIC rtsc_proto)
if(WIN32)
    target_link_libraries(rtsc_cliprdr PUBLIC user32)
endif()

# RAIL (Remote Programs Virtual Channel) client handler ([MS-RDPERP]). Platform
# neutral: it runs the RAIL order protocol and reassembles the "rail" static
# virtual channel through proto::RailChannel.
add_library(rtsc_rail STATIC src/channel/rail_client.cpp)
target_include_directories(rtsc_rail PUBLIC include)
target_link_libraries(rtsc_rail PUBLIC rtsc_proto)

# rdpdr (device redirection) virtual channel handler ([MS-RDPEFS]). Platform
# neutral: it runs the drive redirection protocol and serves file I/O through
# the rdpdr::IFileSystem seam; HostFileSystem is the host implementation
# (std::fstream / std::filesystem). rdpdr_server.cpp is the server-side half:
# the channel-level minimum handshake (v1 announces no devices).
add_library(rtsc_rdpdr STATIC
    src/channel/rdpdr_client.cpp
    src/channel/rdpdr_server.cpp
    src/rdpdr/file_system.cpp
    src/rdpdr/lock_table.cpp
    src/rdpdr/serial_win32.cpp
    src/rdpdr/printer_win32.cpp
    src/rdpdr/drive_enum_win32.cpp)
target_include_directories(rtsc_rdpdr PUBLIC include)
target_link_libraries(rtsc_rdpdr PUBLIC rtsc_proto winspool)

# Smart card redirection backend ([MS-RDPESC] 3.1.4). Platform neutral seam
# plus a null backend; the Win32 implementation binds winscard.dll at runtime
# (no link-time dependency), so it is a separate archive that only rtsc_gui
# pulls in.
add_library(rtsc_smartcard STATIC
    src/smartcard/backend_null.cpp
    src/smartcard/backend_win32.cpp)
target_include_directories(rtsc_smartcard PUBLIC include)
target_link_libraries(rtsc_smartcard PUBLIC rtsc_proto rtsc_rdpdr)

# waveOut audio backend (Windows only). Also carries the WASAPI loopback capture
# source: both are Win32-only system-audio backends behind platform-neutral
# seams (AudioSink / AudioCaptureSource).
if(WIN32)
    add_library(rtsc_audio STATIC src/audio/audio_win32.cpp src/audio/wasapi_loopback.cpp src/audio/wasapi_capture.cpp src/audio/wasapi_render.cpp)
    target_include_directories(rtsc_audio PUBLIC include)
    target_link_libraries(rtsc_audio PUBLIC winmm ole32)
endif()

# Crash capture (minidump + symbolized text) shared by every executable.
# The platform CSPRNG is a separate source per platform so neither file has to
# carry the other platform's system headers (scripts/linux-build-gate.sh asserts
# that windows.h never reaches the Linux build log). bcrypt is Windows-only.
add_library(rtsc_crypto STATIC src/crypto/hash.cpp src/crypto/rdp_security.cpp)
target_include_directories(rtsc_crypto PUBLIC include)
if(WIN32)
    target_sources(rtsc_crypto PRIVATE src/crypto/random_win.cpp src/crypto/rsa_win.cpp)
    target_link_libraries(rtsc_crypto PUBLIC bcrypt)
else()
    target_sources(rtsc_crypto PRIVATE src/crypto/random_posix.cpp src/crypto/rsa_posix.cpp)
endif()

add_library(rtsc_util STATIC
    src/util/crash_guard.cpp
    src/util/timer_resolution.cpp)
target_include_directories(rtsc_util PUBLIC include)
if(MSVC)
    target_link_libraries(rtsc_util PUBLIC dbghelp)
endif()
if(WIN32)
    # timeBeginPeriod/timeEndPeriod ([MSDN] Multimedia Timers). Without winmm the
    # 2 ms read poll is quantized to the 15.6 ms system tick and forwarded input
    # lags by a whole tick.
    target_link_libraries(rtsc_util PUBLIC winmm)
endif()

# RDP connection file (.rdp) settings codec: text <-> RdpFileSettings.
add_library(rtsc_config STATIC
    src/config/rdp_file.cpp
    src/config/credential_store_win32.cpp)
target_include_directories(rtsc_config PUBLIC include)
if(WIN32)
    target_link_libraries(rtsc_config PUBLIC advapi32)
endif()

# TLS transport, three layers (S21 / M28).
#   rtsc_tls_api       INTERFACE, platform neutral, header only.
#   rtsc_tls_schannel  Windows only: the SChannel translation unit.
#   rtsc_tls           facade with the public CreateTlsTransport; always built,
#                      returns nullptr + reason on platforms with no backend.
add_library(rtsc_tls_api INTERFACE)
target_include_directories(rtsc_tls_api INTERFACE include)

if(WIN32)
    add_library(rtsc_tls_schannel STATIC src/net/tls_schannel.cpp)
    target_link_libraries(rtsc_tls_schannel PUBLIC rtsc_tls_api)
    target_link_libraries(rtsc_tls_schannel PUBLIC secur32 crypt32 bcrypt)
endif()

# OpenSSL backend for non-Windows platforms. Off by default (design-a D5: a
# REQUIRED find_package would break configure on hosts without OpenSSL).
option(RTSC_TLS_OPENSSL "Build the OpenSSL TLS backend (non-Windows)" OFF)
if(NOT WIN32 AND RTSC_TLS_OPENSSL)
    find_package(OpenSSL REQUIRED)
    add_library(rtsc_tls_openssl STATIC src/net/tls_openssl.cpp)
    target_link_libraries(rtsc_tls_openssl PUBLIC rtsc_tls_api)
    target_link_libraries(rtsc_tls_openssl PUBLIC OpenSSL::SSL OpenSSL::Crypto)
    target_compile_definitions(rtsc_tls_openssl PUBLIC RTSC_TLS_OPENSSL=1)
endif()

add_library(rtsc_tls STATIC src/net/tls_factory.cpp)
target_include_directories(rtsc_tls PUBLIC include)
target_link_libraries(rtsc_tls PUBLIC rtsc_tls_api)
target_include_directories(rtsc_tls PRIVATE src/net)
if(WIN32)
    target_link_libraries(rtsc_tls PUBLIC rtsc_tls_schannel)
elseif(RTSC_TLS_OPENSSL)
    target_link_libraries(rtsc_tls PUBLIC rtsc_tls_openssl)
endif()

add_executable(rtsc_tests tests/test_connection_initiation.cpp)
target_link_libraries(rtsc_tests PRIVATE rtsc_proto rtsc_util)
target_include_directories(rtsc_tests PRIVATE tests)

add_executable(rtsc_ber_tests tests/test_ber.cpp)
target_link_libraries(rtsc_ber_tests PRIVATE rtsc_proto rtsc_util)
target_include_directories(rtsc_ber_tests PRIVATE tests)

add_executable(rtsc_mcs_tests tests/test_mcs.cpp)
target_link_libraries(rtsc_mcs_tests PRIVATE rtsc_proto rtsc_util)
target_include_directories(rtsc_mcs_tests PRIVATE tests)

add_executable(rtsc_mcs_domain_tests tests/test_mcs_domain.cpp)
target_link_libraries(rtsc_mcs_domain_tests PRIVATE rtsc_proto rtsc_util)
target_include_directories(rtsc_mcs_domain_tests PRIVATE tests)

add_executable(rtsc_client_info_tests tests/test_client_info.cpp)
target_link_libraries(rtsc_client_info_tests PRIVATE rtsc_proto rtsc_util)
target_include_directories(rtsc_client_info_tests PRIVATE tests)

add_executable(rtsc_connect_machine_tests tests/test_connect_machine.cpp)
target_link_libraries(rtsc_connect_machine_tests PRIVATE rtsc_proto rtsc_util)
target_include_directories(rtsc_connect_machine_tests PRIVATE tests)

add_executable(rtsc_finalization_tests tests/test_finalization.cpp)
target_link_libraries(rtsc_finalization_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_finalization_tests PRIVATE tests)

add_executable(rtsc_session_setup_tests tests/test_session_setup.cpp)
target_link_libraries(rtsc_session_setup_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_session_setup_tests PRIVATE tests)

add_executable(rtsc_input_tests tests/test_input.cpp)
target_link_libraries(rtsc_input_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_input_tests PRIVATE tests)

add_executable(rtsc_output_tests tests/test_output.cpp)
target_link_libraries(rtsc_output_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_output_tests PRIVATE tests)

add_executable(rtsc_bitmap_tests tests/test_bitmap.cpp)
target_link_libraries(rtsc_bitmap_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_bitmap_tests PRIVATE tests)

add_executable(rtsc_channel_tests tests/test_channel.cpp)
target_link_libraries(rtsc_channel_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_channel_tests PRIVATE tests)

add_executable(rtsc_surface_tests tests/test_surface.cpp)
target_link_libraries(rtsc_surface_tests PRIVATE rtsc_proto rtsc_crypto rtsc_ui rtsc_util)
target_include_directories(rtsc_surface_tests PRIVATE tests)

add_executable(rtsc_cliprdr_tests tests/test_cliprdr.cpp)
target_link_libraries(rtsc_cliprdr_tests PRIVATE rtsc_cliprdr rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_cliprdr_tests PRIVATE tests)

# Server-side cliprdr handler: the protocol mirror of the client handler, driven
# with an injected fake clipboard (design S1-S13).
add_executable(rtsc_cliprdr_server_tests tests/test_cliprdr_server.cpp)
target_link_libraries(rtsc_cliprdr_server_tests PRIVATE rtsc_cliprdr rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_cliprdr_server_tests PRIVATE tests)

# Direction-B file-list provider (DropFileList / CreateDropFileListFromBytes).
add_executable(rtsc_clipboard_tests tests/test_drop_files.cpp)
target_link_libraries(rtsc_clipboard_tests PRIVATE rtsc_cliprdr rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_clipboard_tests PRIVATE tests)
# The Win32 clipboard backend guard reads the source tree (RTSC_SOURCE_DIR
# comes from CMake in forward-slash form).
target_compile_definitions(rtsc_clipboard_tests PRIVATE
                           "RTSC_SOURCE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")

# RDP connection file (.rdp) settings codec.
add_executable(rtsc_rdp_file_tests tests/test_rdp_file.cpp)
target_link_libraries(rtsc_rdp_file_tests PRIVATE rtsc_config rtsc_util)
target_include_directories(rtsc_rdp_file_tests PRIVATE tests)

add_executable(rtsc_drdynvc_tests tests/test_drdynvc.cpp)
target_link_libraries(rtsc_drdynvc_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_drdynvc_tests PRIVATE tests)

add_executable(rtsc_display_control_tests tests/test_display_control.cpp)
target_link_libraries(rtsc_display_control_tests PRIVATE rtsc_proto rtsc_util)
target_include_directories(rtsc_display_control_tests PRIVATE tests)

# drdynvc (dynamic virtual channel) handlers, both roles: the client transport
# ([MS-RDPEDYC] 2.2 server-manager half as seen from a client) and the server
# transport (the mirror: CAPS_REQ originator and CREATE_REQ issuer).
add_library(rtsc_drdynvc STATIC
    src/channel/drdynvc_client.cpp
    src/channel/drdynvc_server.cpp
    src/channel/rdpgfx_server.cpp)
target_include_directories(rtsc_drdynvc PUBLIC include)
target_link_libraries(rtsc_drdynvc PUBLIC rtsc_proto)

add_executable(rtsc_drdynvc_server_tests tests/test_drdynvc_server.cpp)
target_link_libraries(rtsc_drdynvc_server_tests
                      PRIVATE rtsc_drdynvc rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_drdynvc_server_tests PRIVATE tests)

add_executable(rtsc_rdpgfx_server_tests tests/test_rdpgfx_server.cpp)
target_link_libraries(rtsc_rdpgfx_server_tests
                      PRIVATE rtsc_drdynvc rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rdpgfx_server_tests PRIVATE tests)

# URBDRC (RemoteFX USB redirection) channel handler. Platform neutral: it
# forwards TS_URB requests to an injected rtsc::usb::UsbDevice; the WinUSB
# backend is the platform implementation (see src/usb/usb_win32.cpp).
add_library(rtsc_urbrdc STATIC
    src/channel/display_control_client.cpp
    src/channel/drdynvc_client.cpp
    src/channel/rdpgfx_client.cpp
    src/channel/rdpei_client.cpp
    src/channel/rdpusb_client.cpp)
target_include_directories(rtsc_urbrdc PUBLIC include)
target_link_libraries(rtsc_urbrdc PUBLIC rtsc_proto rtsc_wav_recorder)

add_executable(rtsc_display_control_client_tests
               tests/test_display_control_client.cpp)
target_link_libraries(rtsc_display_control_client_tests
                      PRIVATE rtsc_urbrdc rtsc_proto rtsc_util)
target_include_directories(rtsc_display_control_client_tests PRIVATE tests)

# Windows USB backend (SetupAPI enumeration + WinUSB transfers).
if(WIN32)
    add_library(rtsc_usb_win32 STATIC src/usb/usb_win32.cpp)
    target_include_directories(rtsc_usb_win32 PUBLIC include)
    target_link_libraries(rtsc_usb_win32 PUBLIC setupapi winusb)
endif()

add_executable(rtsc_rdpusb_tests tests/test_rdpusb.cpp)
target_link_libraries(rtsc_rdpusb_tests PRIVATE rtsc_urbrdc rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rdpusb_tests PRIVATE tests)
# The source-level regression guards (WinUSB control-transfer OUT copy and the
# GUI drdynvc advertisement gate) read the source tree, like the rdpdr ActiveLoop
# guard; RTSC_SOURCE_DIR comes from CMake in forward-slash form.
target_compile_definitions(rtsc_rdpusb_tests PRIVATE
                           "RTSC_SOURCE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")

add_executable(rtsc_rdpdr_tests tests/test_rdpdr.cpp tests/test_rdpdr_client.cpp)
target_link_libraries(rtsc_rdpdr_tests PRIVATE rtsc_rdpdr rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rdpdr_tests PRIVATE tests)

# [MS-RDPESC] smart card payload codec: NDR headers, the SCARD_IOCTL_* call
# and return structures, and the fail-closed range/pointer checks.
add_executable(rtsc_smartcard_tests tests/test_smartcard.cpp)
target_link_libraries(rtsc_smartcard_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_smartcard_tests PRIVATE tests)

# Smart card redirection wiring: SCARD device announce, SMARTCARD_CAPS_SET and
# the SCARD_IOCTL_* dispatch through the rdpdr channel ([MS-RDPEFS] 2.2.1.3 /
# [MS-RDPESC] 3.1.4). Links the backend seam so the null backend is covered.
add_executable(rtsc_smartcard_channel_tests tests/test_smartcard_channel.cpp)
target_link_libraries(rtsc_smartcard_channel_tests
                      PRIVATE rtsc_smartcard rtsc_rdpdr rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_smartcard_channel_tests PRIVATE tests)

# Server-side rdpdr handler: the channel-level minimum handshake (design S1-S6).
add_executable(rtsc_rdpdr_server_tests tests/test_rdpdr_server.cpp)
target_link_libraries(rtsc_rdpdr_server_tests PRIVATE rtsc_rdpdr rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rdpdr_server_tests PRIVATE tests)

# Route-A async I/O engine: the server issues DR_DEVICE_IOREQUEST toward the
# client's shared drive and matches DR_DEVICE_IOCOMPLETION back through the
# outstanding table. Driven against the in-tree RdpdrClient over real wire
# encoding (design docs/spec/rdpdr-server-io-design.md section 8).
add_executable(rtsc_rdpdr_server_io_tests tests/test_rdpdr_server_io.cpp)
target_link_libraries(rtsc_rdpdr_server_io_tests PRIVATE rtsc_rdpdr rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rdpdr_server_io_tests PRIVATE tests)

# Drive-enumeration policy: default fixed drives / whitelist / ALL / invalid
# spec over an injected candidate list, so no case touches a real drive.
add_executable(rtsc_drive_enum_tests tests/test_drive_enum.cpp)
target_link_libraries(rtsc_drive_enum_tests PRIVATE rtsc_rdpdr rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_drive_enum_tests PRIVATE tests)

add_executable(rtsc_rdpsnd_tests tests/test_rdpsnd.cpp)
target_link_libraries(rtsc_rdpsnd_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rdpsnd_tests PRIVATE tests)

# [MS-RDPEAI] audio input redirection structure layer: version/formats/open/
# open-reply/data/formatchange PDUs, the subset rule and the client-side
# cbSizeFormatsPacket contract.
add_executable(rtsc_rdpei_tests tests/test_rdpei.cpp)
target_link_libraries(rtsc_rdpei_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rdpei_tests PRIVATE tests)

# RDPEAI audio input client channel handler on the real drdynvc transport.
add_executable(rtsc_rdpei_client_tests tests/test_rdpei_client.cpp)
target_link_libraries(rtsc_rdpei_client_tests PRIVATE rtsc_urbrdc rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rdpei_client_tests PRIVATE tests)

add_executable(rtsc_rdpsnd_client_tests tests/test_rdpsnd_client.cpp)
target_link_libraries(rtsc_rdpsnd_client_tests PRIVATE rtsc_rdpsnd rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rdpsnd_client_tests PRIVATE tests)

# Server-side rdpsnd handler: byte-exact Wire2/formats contract, the training
# gate, the 8-block in-flight window, block-number wrap and the negotiation
# timeouts (design 7.1/7.2).
add_executable(rtsc_rdpsnd_server_tests tests/test_rdpsnd_server.cpp)
target_link_libraries(rtsc_rdpsnd_server_tests PRIVATE rtsc_rdpsnd rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rdpsnd_server_tests PRIVATE tests)

# Server-side audio capture source seam and the sine test source. The suite
# also carries structural guards on the WASAPI loopback backend's platform
# isolation, so it needs the source root.
add_executable(rtsc_audio_source_tests tests/test_audio_source.cpp)
target_link_libraries(rtsc_audio_source_tests PRIVATE rtsc_rdpsnd rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_audio_source_tests PRIVATE tests)
target_compile_definitions(rtsc_audio_source_tests PRIVATE
                           "RTSC_SOURCE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")

add_executable(rtsc_wasapi_capture_tests tests/test_wasapi_capture.cpp)
target_link_libraries(rtsc_wasapi_capture_tests PRIVATE rtsc_audio rtsc_proto rtsc_util)
target_include_directories(rtsc_wasapi_capture_tests PRIVATE tests)

add_executable(rtsc_wasapi_render_tests tests/test_wasapi_render.cpp)
target_link_libraries(rtsc_wasapi_render_tests PRIVATE rtsc_audio rtsc_proto rtsc_util)
target_include_directories(rtsc_wasapi_render_tests PRIVATE tests)

# WAV recording sink for the redirected microphone capture: platform-neutral, so
# it is built on every configuration (the Linux gate can compile it too).
add_library(rtsc_wav_recorder STATIC src/audio/wav_recorder.cpp)
target_include_directories(rtsc_wav_recorder PUBLIC include)
target_link_libraries(rtsc_wav_recorder PUBLIC rtsc_proto)

add_executable(rtsc_wav_recorder_tests tests/test_wav_recorder.cpp)
target_link_libraries(rtsc_wav_recorder_tests PRIVATE rtsc_wav_recorder rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_wav_recorder_tests PRIVATE tests)

add_executable(rtsc_sink_queue_tests tests/test_sink_queue.cpp)
target_link_libraries(rtsc_sink_queue_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_sink_queue_tests PRIVATE tests)

add_executable(rtsc_rdp6_tests tests/test_rdp6.cpp)
target_link_libraries(rtsc_rdp6_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rdp6_tests PRIVATE tests)


add_executable(rtsc_bulk_tests tests/test_bulk.cpp)
target_link_libraries(rtsc_bulk_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_bulk_tests PRIVATE tests)
add_test(NAME bulk COMMAND rtsc_bulk_tests)

add_executable(rtsc_nsc_tests tests/test_nsc.cpp)
target_link_libraries(rtsc_nsc_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_nsc_tests PRIVATE tests)

add_executable(rtsc_rfx_tests tests/test_rfx.cpp)
target_link_libraries(rtsc_rfx_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rfx_tests PRIVATE tests)

add_executable(rtsc_rfx_rlgr_tests tests/test_rfx_rlgr.cpp)
target_link_libraries(rtsc_rfx_rlgr_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rfx_rlgr_tests PRIVATE tests)

add_executable(rtsc_rfx_dwt_tests tests/test_rfx_dwt.cpp)
target_link_libraries(rtsc_rfx_dwt_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rfx_dwt_tests PRIVATE tests)

add_executable(rtsc_rfx_quant_tests tests/test_rfx_quant.cpp)
target_link_libraries(rtsc_rfx_quant_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rfx_quant_tests PRIVATE tests)

add_executable(rtsc_rfx_tile_tests tests/test_rfx_tile.cpp)
target_link_libraries(rtsc_rfx_tile_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rfx_tile_tests PRIVATE tests)

add_executable(rtsc_rfx_decode_tests tests/test_rfx_decode.cpp)
target_link_libraries(rtsc_rfx_decode_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rfx_decode_tests PRIVATE tests)

add_executable(rtsc_rfx_progressive_tests tests/test_rfx_progressive.cpp)
target_link_libraries(rtsc_rfx_progressive_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rfx_progressive_tests PRIVATE tests)

add_executable(rtsc_h264_tests tests/test_h264.cpp)
target_link_libraries(rtsc_h264_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_h264_tests PRIVATE tests)
add_test(NAME h264 COMMAND rtsc_h264_tests)

add_executable(rtsc_rdpgfx_tests tests/test_rdpgfx.cpp)
target_link_libraries(rtsc_rdpgfx_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rdpgfx_tests PRIVATE tests)

add_executable(rtsc_rdpgfx_client_tests tests/test_rdpgfx_client.cpp)
target_link_libraries(rtsc_rdpgfx_client_tests
                      PRIVATE rtsc_urbrdc rtsc_proto rtsc_util)
target_include_directories(rtsc_rdpgfx_client_tests PRIVATE tests)

add_executable(rtsc_orders_tests tests/test_orders.cpp tests/test_order_engine.cpp tests/test_secondary.cpp)
target_link_libraries(rtsc_orders_tests PRIVATE rtsc_proto rtsc_render rtsc_crypto rtsc_util rtsc_client)
target_include_directories(rtsc_orders_tests PRIVATE tests)

add_executable(rtsc_rop_tests tests/test_rop.cpp)
target_link_libraries(rtsc_rop_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rop_tests PRIVATE tests)

# UI debug channel (loopback HTTP + JSON) used by rtsc_gui when launched
# with --ui-debug-port. Platform code is confined to the socket layer.
add_library(rtsc_debug STATIC
    src/debug/ui_debug_server.cpp
    src/debug/gui_debug_host.cpp
    src/debug/pending_command_queue.cpp)
target_include_directories(rtsc_debug PUBLIC include)
if(WIN32)
    target_link_libraries(rtsc_debug PUBLIC ws2_32)
endif()

add_executable(rtsc_ui_tests tests/test_ui.cpp)
target_link_libraries(rtsc_ui_tests PRIVATE rtsc_ui rtsc_util)
target_include_directories(rtsc_ui_tests PRIVATE tests)
# The dark-frame corner policy is a pure function declared in
# src/ui/win32_frame_theme.h so this suite can test it without an HWND.
if(WIN32)
    target_include_directories(rtsc_ui_tests PRIVATE src/ui)
endif()
# The fullscreen-dispatch regression guard in test_ui.cpp reads the one
# front-end file the suite cannot link (rtsc_gui is an executable running a
# full network client). CMake reports CMAKE_CURRENT_SOURCE_DIR with forward
# slashes, so the definition is directly usable as a C++ string literal.
target_compile_definitions(rtsc_ui_tests PRIVATE
                           "RTSC_SOURCE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")

add_executable(rtsc_ui_debug_tests tests/test_ui_debug.cpp)
target_link_libraries(rtsc_ui_debug_tests PRIVATE rtsc_debug rtsc_util)

# The Present hot path: RgbaToBgra (the per-frame conversion inside PresentRect)
# behaviour + budget, and structural guards on PresentRect's dirty-row clip.
add_executable(rtsc_present_path_tests tests/test_present_path.cpp)
target_link_libraries(rtsc_present_path_tests PRIVATE rtsc_ui rtsc_util)
target_include_directories(rtsc_present_path_tests PRIVATE tests)
target_compile_definitions(rtsc_present_path_tests PRIVATE
                           "RTSC_SOURCE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")

# The opt-in Direct2D presenter (RTSC_RENDER=d2d): the selection/clipping rules,
# structural guards on the Win32 integration, and a real-window pixel check.
add_executable(rtsc_d2d_render_path_tests tests/test_d2d_render_path.cpp)
target_link_libraries(rtsc_d2d_render_path_tests PRIVATE rtsc_ui rtsc_util)
target_include_directories(rtsc_d2d_render_path_tests PRIVATE tests src/ui)
target_compile_definitions(rtsc_d2d_render_path_tests PRIVATE
                           "RTSC_SOURCE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")
target_include_directories(rtsc_ui_debug_tests PRIVATE tests)

add_executable(rtsc_gui_debug_tests tests/test_gui_debug_host.cpp)
target_link_libraries(rtsc_gui_debug_tests PRIVATE rtsc_debug rtsc_util)
target_include_directories(rtsc_gui_debug_tests PRIVATE tests)

add_executable(rtsc_mstsc_args_tests
               tests/test_mstsc_args.cpp tools/rtsc_gui/mstsc_args.cpp)
target_link_libraries(rtsc_mstsc_args_tests PRIVATE rtsc_util)
target_include_directories(rtsc_mstsc_args_tests PRIVATE tests tools/rtsc_gui)

# Connection dialog: the pure tab/validation/state-machine layer (linkable on
# CI) plus structural guards for the Win32 dark-glass front-end, which lives in
# the rtsc_gui executable and cannot be linked here.
add_executable(rtsc_connection_dialog_tests
               tests/test_connection_dialog.cpp
               tools/rtsc_gui/connect_dialog_model.cpp
               tools/rtsc_gui/error_dialog_layout.cpp
               tools/rtsc_gui/mstsc_args.cpp)
target_link_libraries(rtsc_connection_dialog_tests PRIVATE rtsc_util rtsc_ui)
target_include_directories(rtsc_connection_dialog_tests PRIVATE tests tools/rtsc_gui)
target_compile_definitions(rtsc_connection_dialog_tests PRIVATE
                           "RTSC_SOURCE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")
add_test(NAME connection_dialog COMMAND rtsc_connection_dialog_tests)

# CLI argument parsers moved out of main.cpp (an executable the suite cannot
# link) into cli_args.{h,cpp} so the value parsers are directly testable.
add_executable(rtsc_cli_args_tests
               tests/test_cli_args.cpp tools/rtsc_gui/cli_args.cpp)
target_link_libraries(rtsc_cli_args_tests PRIVATE rtsc_util)
target_include_directories(rtsc_cli_args_tests PRIVATE tests tools/rtsc_gui)
add_test(NAME cli_args COMMAND rtsc_cli_args_tests)

# Per-window view-size tracking: the render loop keeps ONE remembered client
# size per window. A single shared pair flipped on every iteration under
# /multimon (windows of different sizes), which made the full-source repaint run
# forever on an idle session.
add_executable(rtsc_view_size_tracker_tests tests/test_view_size_tracker.cpp)
target_link_libraries(rtsc_view_size_tracker_tests PRIVATE rtsc_util)
target_include_directories(rtsc_view_size_tracker_tests PRIVATE tests tools/rtsc_gui)
target_compile_definitions(rtsc_view_size_tracker_tests PRIVATE
                           "RTSC_SOURCE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")
add_test(NAME view_size_tracker COMMAND rtsc_view_size_tracker_tests)

# RTSC_REDIRECT_USB whitelist semantics (fail-closed parsing) moved out of
# main.cpp into usb_spec.{h,cpp} so the matching rules are directly testable.
add_executable(rtsc_usb_spec_tests
               tests/test_usb_spec.cpp tools/rtsc_gui/usb_spec.cpp)
target_link_libraries(rtsc_usb_spec_tests PRIVATE rtsc_util)
target_include_directories(rtsc_usb_spec_tests PRIVATE tests tools/rtsc_gui)
add_test(NAME usb_spec COMMAND rtsc_usb_spec_tests)

# Screenshot naming and BMP save: the platform-neutral helper the GUI uses.
add_executable(rtsc_screenshot_tests
               tests/test_screenshot_save.cpp                tools/rtsc_gui/screenshot_save.cpp
               tools/rtsc_gui/file_trace.cpp)
target_link_libraries(rtsc_screenshot_tests PRIVATE rtsc_ui rtsc_debug rtsc_util)
target_include_directories(rtsc_screenshot_tests PRIVATE tests tools/rtsc_gui)
add_test(NAME screenshot COMMAND rtsc_screenshot_tests)

# GUI diagnostic evidence-file ownership (RTSC_PDU_REJECT_TRACE / RTSC_DVC_TRACE).
add_executable(rtsc_file_trace_tests
               tests/test_file_trace.cpp tools/rtsc_gui/file_trace.cpp)
target_link_libraries(rtsc_file_trace_tests PRIVATE rtsc_util)
target_include_directories(rtsc_file_trace_tests PRIVATE tests tools/rtsc_gui)
add_test(NAME file_trace COMMAND rtsc_file_trace_tests)

# Process-wide timer resolution: the GUI raises it to 1 ms so the read poll's
# timeout is not quantized to the 15.6 ms Windows tick (forwarded input lag).
add_executable(rtsc_timer_resolution_tests tests/test_timer_resolution.cpp)
target_link_libraries(rtsc_timer_resolution_tests PRIVATE rtsc_util)
target_include_directories(rtsc_timer_resolution_tests PRIVATE tests)
target_compile_definitions(rtsc_timer_resolution_tests PRIVATE
                           "RTSC_SOURCE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")
add_test(NAME timer_resolution COMMAND rtsc_timer_resolution_tests)

# GUI diagnostic-line formatters: pure text assembly for the operator-visible
# rdpgfx / clipboard-reject lines, extracted so the suite can link them (the
# printf sites themselves live in the rtsc_gui executable).
add_executable(rtsc_diag_format_tests
               tests/test_diag_format.cpp tools/rtsc_gui/diag_format.cpp)
target_link_libraries(rtsc_diag_format_tests PRIVATE rtsc_util rtsc_gateway rtsc_client rtsc_security rtsc_proto rtsc_ui)
target_include_directories(rtsc_diag_format_tests PRIVATE src/net)
target_include_directories(rtsc_diag_format_tests PRIVATE tests tools/rtsc_gui)
target_compile_definitions(rtsc_diag_format_tests PRIVATE
                           "RTSC_SOURCE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")
add_test(NAME diag_format COMMAND rtsc_diag_format_tests)

# USB hot-plug reconciliation: pure diff between the physical snapshot and
# the announced instance ids, extracted so the suite can link it (the call
# site lives in the rtsc_gui executable; the gate/device callbacks stay in
# main.cpp).
add_executable(rtsc_usb_reconcile_tests
               tests/test_usb_reconcile.cpp tools/rtsc_gui/usb_reconcile.cpp)
target_link_libraries(rtsc_usb_reconcile_tests PRIVATE rtsc_util)
target_include_directories(rtsc_usb_reconcile_tests PRIVATE tests tools/rtsc_gui)
target_compile_options(rtsc_usb_reconcile_tests PRIVATE /W4 /WX)
add_test(NAME usb_reconcile COMMAND rtsc_usb_reconcile_tests)

# Server-side per-session diagnostic formatting (batch545): the text for one
# live RdpSession's cliprdr/rdpdr/rdpsnd counters, extracted so the suite can
# link it (the print site lives in the rtsc_server executable).
add_executable(rtsc_server_diag_format_tests
tests/test_server_diag_format.cpp tools/rtsc_server/diag_format.cpp
src/server/session_diag.cpp)
target_link_libraries(rtsc_server_diag_format_tests PRIVATE
                      rtsc_util rtsc_cliprdr rtsc_rdpdr rtsc_rdpsnd rtsc_drdynvc)
target_include_directories(rtsc_server_diag_format_tests PRIVATE tests tools/rtsc_server)
add_test(NAME server_diag_format COMMAND rtsc_server_diag_format_tests)

add_executable(rtsc_graphics_tests tests/test_graphics.cpp)
target_link_libraries(rtsc_graphics_tests PRIVATE rtsc_client rtsc_proto rtsc_ui rtsc_util)
target_include_directories(rtsc_graphics_tests PRIVATE tests src/client)

add_executable(rtsc_rdpgfx_pipeline_tests tests/test_rdpgfx_pipeline.cpp)
target_link_libraries(rtsc_rdpgfx_pipeline_tests
                      PRIVATE rtsc_client rtsc_urbrdc rtsc_proto rtsc_ui rtsc_util)
target_include_directories(rtsc_rdpgfx_pipeline_tests PRIVATE tests)

add_executable(rtsc_view_tests tests/test_view.cpp)
target_link_libraries(rtsc_view_tests PRIVATE rtsc_client rtsc_proto rtsc_ui rtsc_util)
target_include_directories(rtsc_view_tests PRIVATE tests)

add_executable(rtsc_client_tests tests/test_client.cpp)
target_link_libraries(rtsc_client_tests PRIVATE rtsc_client rtsc_security rtsc_net rtsc_proto rtsc_ui rtsc_util)
target_include_directories(rtsc_client_tests PRIVATE tests)

add_executable(rtsc_session_info_tests tests/test_session_info.cpp)
target_link_libraries(rtsc_session_info_tests PRIVATE rtsc_client rtsc_proto rtsc_ui rtsc_util)
target_include_directories(rtsc_session_info_tests PRIVATE tests)

add_executable(rtsc_capabilities_tests tests/test_capabilities.cpp)
target_link_libraries(rtsc_capabilities_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_capabilities_tests PRIVATE tests)

add_executable(rtsc_multimon_tests tests/test_multimon.cpp)
target_link_libraries(rtsc_multimon_tests PRIVATE rtsc_client rtsc_proto rtsc_ui rtsc_util)
target_include_directories(rtsc_multimon_tests PRIVATE tests)

add_executable(rtsc_share_tests tests/test_share.cpp)
target_link_libraries(rtsc_share_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_share_tests PRIVATE tests)

add_executable(rtsc_licensing_tests tests/test_licensing.cpp)
target_link_libraries(rtsc_licensing_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_licensing_tests PRIVATE tests)

add_executable(rtsc_licensing_machine_tests tests/test_licensing_machine.cpp)
target_link_libraries(rtsc_licensing_machine_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_licensing_machine_tests PRIVATE tests)

add_executable(rtsc_crypto_tests tests/test_crypto.cpp)
target_link_libraries(rtsc_crypto_tests PRIVATE rtsc_crypto rtsc_util)
target_include_directories(rtsc_crypto_tests PRIVATE tests)

add_executable(rtsc_rsa_tests tests/test_rsa.cpp)
target_link_libraries(rtsc_rsa_tests PRIVATE rtsc_crypto rtsc_util)
target_include_directories(rtsc_rsa_tests PRIVATE tests)

add_executable(rtsc_rdp_security_tests tests/test_rdp_security.cpp)
target_link_libraries(rtsc_rdp_security_tests PRIVATE rtsc_crypto rtsc_util)
target_include_directories(rtsc_rdp_security_tests PRIVATE tests)

add_executable(rtsc_framing_tests tests/test_framing.cpp)
target_link_libraries(rtsc_framing_tests PRIVATE rtsc_proto rtsc_util)
target_include_directories(rtsc_framing_tests PRIVATE tests)

if(WIN32)
    add_executable(rtsc_tls_tests tests/test_tls.cpp)
    target_link_libraries(rtsc_tls_tests PRIVATE rtsc_tls rtsc_util)
    target_include_directories(rtsc_tls_tests PRIVATE tests)
endif()

if(NOT WIN32 AND RTSC_TLS_OPENSSL)
    add_executable(rtsc_tls_openssl_tests tests/test_tls_openssl.cpp)
    target_link_libraries(rtsc_tls_openssl_tests PRIVATE rtsc_tls rtsc_util OpenSSL::SSL OpenSSL::Crypto)
    target_include_directories(rtsc_tls_openssl_tests PRIVATE tests)
endif()

# CredSSP message layer. Platform neutral: it only needs the crypto primitives,
# so it builds unchanged on Linux/Android/macOS.
add_library(rtsc_credssp STATIC
    src/credssp/ts_request.cpp
    src/credssp/ntlm.cpp
    src/credssp/credssp.cpp
    src/credssp/credssp_server.cpp
)
target_include_directories(rtsc_credssp PUBLIC include)
target_link_libraries(rtsc_credssp PUBLIC rtsc_crypto)

add_executable(rtsc_credssp_tests tests/test_credssp.cpp)
target_link_libraries(rtsc_credssp_tests PRIVATE rtsc_credssp rtsc_util)
target_include_directories(rtsc_credssp_tests PRIVATE tests)

add_executable(rtsc_ntlm_tests tests/test_ntlm.cpp)
target_link_libraries(rtsc_ntlm_tests PRIVATE rtsc_credssp rtsc_util)
target_include_directories(rtsc_ntlm_tests PRIVATE tests)

add_executable(rtsc_credssp_sm_tests tests/test_credssp_sm.cpp)
target_link_libraries(rtsc_credssp_sm_tests PRIVATE rtsc_credssp rtsc_util)
target_include_directories(rtsc_credssp_sm_tests PRIVATE tests)

add_library(rtsc_security STATIC src/security/security_layer.cpp src/security/standard_rdp_security.cpp src/security/connection_driver.cpp src/security/server_security_layer.cpp)
target_include_directories(rtsc_security PUBLIC include)
target_link_libraries(rtsc_security PUBLIC rtsc_tls rtsc_credssp rtsc_proto rtsc_crypto)

add_executable(rtsc_security_tests tests/test_security_layer.cpp)
target_link_libraries(rtsc_security_tests PRIVATE rtsc_security rtsc_tls rtsc_credssp rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_security_tests PRIVATE tests)

add_test(NAME security COMMAND rtsc_security_tests)

# Standard RDP Security (PROTOCOL_RDP): unit tests for the RC4 data plane plus
# an end-to-end loopback against the in-tree RDP server.
add_executable(rtsc_rdp_standard_security_tests
               tests/test_rdp_standard_security.cpp)
target_link_libraries(rtsc_rdp_standard_security_tests PRIVATE
                      rtsc_security rtsc_server rtsc_client rtsc_net
                      rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rdp_standard_security_tests PRIVATE tests)
add_test(NAME rdp_standard_security COMMAND rtsc_rdp_standard_security_tests)

# Server-side enhanced security: TLS accept + CredSSP server + EUAR, driven
# against the project's own client security stack.
add_executable(rtsc_server_security_tests tests/test_server_security.cpp)
target_link_libraries(rtsc_server_security_tests PRIVATE
                      rtsc_client rtsc_server rtsc_security rtsc_tls rtsc_credssp
                      rtsc_proto rtsc_crypto rtsc_net rtsc_util)
target_include_directories(rtsc_server_security_tests PRIVATE tests)
add_test(NAME server_security COMMAND rtsc_server_security_tests)

# GUI send path: input and static virtual channels through the application
# data plane, against the in-tree server over PROTOCOL_RDP.
add_executable(rtsc_gui_send_tests tests/test_gui_send.cpp)
target_link_libraries(rtsc_gui_send_tests PRIVATE
                      rtsc_client rtsc_security rtsc_server rtsc_net
                      rtsc_proto rtsc_crypto rtsc_ui rtsc_util rtsc_urbrdc)
target_include_directories(rtsc_gui_send_tests PRIVATE tests)
# tests/test_gui_send.cpp is entirely inside `#if defined(_WIN32)` (the GUI send
# path drives the Win32 UI layer), so on Linux this target links but registers
# zero cases. Registering it unconditionally made `gui_send` a green test that
# asserted nothing for as long as the gate has existed -- the same "ran nothing,
# reported success" shape as the guarded-out OpenSSL P0 case. Keep the target
# (it is still compiled, so it catches build breaks) but only register the test
# where the cases actually exist. tests/test_main.h exits 2 on an empty registry
# so a future regression of this kind cannot pass silently either.
if(WIN32)
    add_test(NAME gui_send COMMAND rtsc_gui_send_tests)
endif()

# Blocking TCP transport. Windows = Winsock; POSIX = POSIX sockets.
if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    add_library(rtsc_net STATIC src/net/winsock_transport.cpp)
    target_include_directories(rtsc_net PUBLIC include)
    target_link_libraries(rtsc_net PUBLIC ws2_32)
else()
    add_library(rtsc_net STATIC src/net/posix_transport.cpp)
    target_include_directories(rtsc_net PUBLIC include)
endif()

# ConnectTcp hardening: connect-timeout / refused / success (and boundary)
# behavior of the handshake, driven over the public Transport/Listener API.
# src/net is on the include path for the internal ConnectAddresses() seam the
# budget-slicing regression test injects an address list through.
add_executable(rtsc_net_tests tests/test_transport.cpp)
target_link_libraries(rtsc_net_tests PRIVATE rtsc_net rtsc_util)
target_include_directories(rtsc_net_tests PRIVATE tests src/net)
add_test(NAME net COMMAND rtsc_net_tests)

# RD Gateway tunnel + RDP-UDP transport ([MS-TSGU] / [MS-RDPEUDP]).
# Platform neutral: the transport logic lives in gateway_transport.cpp; the
# UDP socket seam has a Winsock backend (Windows) and a POSIX backend.
# The RDGSP transport composes two byte transports and runs the NTLM message
# layer, so the library links rtsc_net (ConnectTcp fallback), rtsc_credssp
# (NTLM messages) and rtsc_tls (outer-gateway TLS byte adapter).
add_library(rtsc_gateway STATIC src/net/gateway_transport.cpp)
target_include_directories(rtsc_gateway PUBLIC include)
target_link_libraries(rtsc_gateway PUBLIC rtsc_proto rtsc_net rtsc_credssp rtsc_tls)
if(WIN32)
    target_sources(rtsc_gateway PRIVATE src/net/udp_winsock.cpp)
    target_link_libraries(rtsc_gateway PUBLIC ws2_32)
else()
    target_sources(rtsc_gateway PRIVATE src/net/udp_posix.cpp)
endif()

# Network phase: P2P (批779) and server relay (批780) live in separate
# source/header directories so the two implementation agents never touch the
# same file. Each is its own static library with its own test executable.
add_library(rtsc_p2p STATIC src/net/p2p/p2p.cpp src/net/p2p/stun_discovery.cpp src/net/p2p/signaling.cpp src/net/p2p/hole_punch.cpp src/net/p2p/punch_turn.cpp)
target_include_directories(rtsc_p2p PUBLIC include)
target_link_libraries(rtsc_p2p PUBLIC rtsc_net rtsc_proto rtsc_util rtsc_gateway)
if(WIN32)
    target_link_libraries(rtsc_p2p PUBLIC ws2_32)
endif()

add_library(rtsc_relay STATIC src/net/relay/relay_placeholder.cpp src/net/relay/relay.cpp src/net/relay/relay_server.cpp src/net/relay/relay_client.cpp)
target_include_directories(rtsc_relay PUBLIC include)
target_link_libraries(rtsc_relay PUBLIC rtsc_net rtsc_proto rtsc_util rtsc_server)

add_library(rtsc_client STATIC
    src/client/graphics.cpp src/client/client.cpp src/client/view.cpp src/client/resample.cpp src/client/session_info.cpp)
target_include_directories(rtsc_client PUBLIC include)
# view.cpp includes "resample.h" from its own directory.
target_include_directories(rtsc_client PRIVATE src/client)
target_link_libraries(rtsc_client PUBLIC rtsc_proto rtsc_render rtsc_ui rtsc_security rtsc_net rtsc_rail rtsc_urbrdc)
# RtlGetVersion (the connection-information dialog's local-OS field) lives in
# ntdll.dll. GetVersionExW is the alternative but is deprecated and trips C4996,
# which is fatal under /WX.
if(WIN32)
    target_link_libraries(rtsc_client PUBLIC ntdll)
endif()

# The security test also exercises the client's channel registration wrapper.
target_link_libraries(rtsc_security_tests PRIVATE rtsc_client)

add_library(rtsc_ui STATIC src/ui/surface.cpp src/ui/window.cpp src/ui/connection_bar.cpp)
target_include_directories(rtsc_ui PUBLIC include)
if(WIN32)
    target_sources(rtsc_ui PRIVATE src/ui/window_win32.cpp src/ui/window_win32_d2d.cpp src/ui/display_enum_win32.cpp)
    target_include_directories(rtsc_ui PRIVATE src/ui)
    target_link_libraries(rtsc_ui PUBLIC user32 gdi32 d2d1 dwmapi rtsc_cliprdr)
else()
    # X11 backend. Off by default (a REQUIRED find_package would break configure
    # on hosts without libX11).
    option(RTSC_UI_X11 "Build the X11 window backend (non-Windows)" OFF)
    if(RTSC_UI_X11)
        find_package(X11 REQUIRED)
        target_sources(rtsc_ui PRIVATE src/ui/window_x11.cpp)
        target_include_directories(rtsc_ui PRIVATE src/ui)
        target_link_libraries(rtsc_ui PUBLIC X11::X11)
        target_compile_definitions(rtsc_ui PUBLIC RTSC_UI_X11=1)
    endif()

    option(RTSC_UI_WAYLAND "Build the Wayland window backend (non-Windows)" OFF)
    if(RTSC_UI_WAYLAND)
        # wayland-scanner emits a C translation unit; the project is CXX-only.
        enable_language(C)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(WAYLAND_CLIENT REQUIRED wayland-client)
        find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)
        find_file(XDG_SHELL_XML xdg-shell.xml
                  PATHS /usr/share/wayland-protocols/stable/xdg-shell REQUIRED)
        set(WS_DIR ${CMAKE_CURRENT_BINARY_DIR}/wayland-protocols)
        add_custom_command(
            OUTPUT ${WS_DIR}/xdg-shell-client-protocol.h ${WS_DIR}/xdg-shell-protocol.c
            COMMAND ${CMAKE_COMMAND} -E make_directory ${WS_DIR}
            COMMAND ${WAYLAND_SCANNER} client-header ${XDG_SHELL_XML}
                    ${WS_DIR}/xdg-shell-client-protocol.h
            COMMAND ${WAYLAND_SCANNER} private-code ${XDG_SHELL_XML}
                    ${WS_DIR}/xdg-shell-protocol.c
            DEPENDS ${XDG_SHELL_XML})
        target_sources(rtsc_ui PRIVATE src/ui/window_wayland.cpp
                                     ${WS_DIR}/xdg-shell-protocol.c)
        target_include_directories(rtsc_ui PRIVATE src/ui ${WS_DIR}
                                   ${WAYLAND_CLIENT_INCLUDE_DIRS})
        target_link_libraries(rtsc_ui PUBLIC ${WAYLAND_CLIENT_LIBRARIES})
        target_compile_definitions(rtsc_ui PUBLIC RTSC_UI_WAYLAND=1)
    endif()
endif()

# Order application layer: the orders are decoded by rtsc::proto and applied to
# a ui::Surface here. This keeps rtsc::proto free of any UI dependency.
add_library(rtsc_render STATIC src/render/orders_apply.cpp src/render/order_engine.cpp)
target_include_directories(rtsc_render PUBLIC include)
target_link_libraries(rtsc_render PUBLIC rtsc_proto rtsc_ui)

add_executable(rtsc_probe tools/rtsc_probe/main.cpp)
target_link_libraries(rtsc_probe PRIVATE rtsc_proto rtsc_util)

# Reproducible performance benchmark. Measures bitmap decode throughput (raw /
# Interleaved RLE / RDP6 ARGB + AYCoCg / NSCodec), end-to-end frame latency over
# the scripted TLS loopback, and process CPU occupancy. Read-only w.r.t. the
# product sources: it only links the public libraries and the test TLS seam.
add_executable(rtsc_bench tools/rtsc_bench/main.cpp)
target_link_libraries(rtsc_bench PRIVATE
                      rtsc_client rtsc_proto rtsc_ui rtsc_util
                      rtsc_security rtsc_tls rtsc_credssp rtsc_crypto)
target_include_directories(rtsc_bench PRIVATE include)

# Real-connection driver: ties the state machine and the security layer to a
# TCP socket.
add_executable(rtsc_connect tools/rtsc_connect/main.cpp)
target_link_libraries(rtsc_connect PRIVATE rtsc_security rtsc_net rtsc_proto rtsc_util)

# Full client: connection driver + graphics pipeline + window backend.
# Windows only: the window backend, the connection-info dialog and the USB
# redirection path are all Win32.
if(WIN32)
add_executable(rtsc_gui tools/rtsc_gui/main.cpp
               tools/rtsc_gui/cli_args.cpp
               tools/rtsc_gui/usb_spec.cpp
               tools/rtsc_gui/mstsc_args.cpp
               tools/rtsc_gui/screenshot_save.cpp
               tools/rtsc_gui/file_trace.cpp
               tools/rtsc_gui/usb_reconcile.cpp
               tools/rtsc_gui/diag_format.cpp
               tools/rtsc_gui/connection_info_dialog_win32.cpp
               tools/rtsc_gui/connect_dialog_model.cpp
               tools/rtsc_gui/connect_dialog_win32.cpp
                tools/rtsc_gui/help_dialog_win32.cpp
                tools/rtsc_gui/error_dialog_layout.cpp
                tools/rtsc_gui/error_dialog_win32.cpp)
target_link_libraries(rtsc_gui PRIVATE rtsc_client rtsc_ui rtsc_security rtsc_net rtsc_gateway rtsc_relay rtsc_proto rtsc_util rtsc_debug rtsc_config)
target_link_libraries(rtsc_gui PRIVATE rtsc_rdpsnd rtsc_cliprdr rtsc_rdpdr rtsc_urbrdc rtsc_smartcard)
# Dark connection dialog: DWM glass attributes plus the dark-mode control
# theming call (SetWindowTheme).
target_link_libraries(rtsc_gui PRIVATE dwmapi uxtheme)
if(WIN32)
    target_link_libraries(rtsc_gui PRIVATE rtsc_audio rtsc_usb_win32)
endif()
target_link_libraries(rtsc_gui PRIVATE rtsc_wav_recorder)
endif()

# Crash-guard self test. Not registered with ctest: it intentionally terminates
# the process, so verify.ps1 -CrashCheck drives it and asserts on the artifacts.
add_executable(rtsc_crashtest tools/rtsc_crashtest/main.cpp)
target_link_libraries(rtsc_crashtest PRIVATE rtsc_util)

# RDP server role (Standard RDP Security, [MS-RDPBCGR] 3.3). Platform neutral:
# it only needs the proto/crypto/net seams. The RSA backend is Windows-only
# (rsa_server.cpp); rsa_posix_stub.cpp fails closed where there is no backend,
# so the server degrades to "no encryption" rather than a broken key.
add_library(rtsc_server STATIC
    src/server/server.cpp
    src/server/session_diag.cpp
    src/server/rsa_posix_stub.cpp
    src/crypto/rsa_server.cpp)
target_include_directories(rtsc_server PUBLIC include)
# The suite compiles the same server sources a second time with
# RTSC_SERVER_TESTING so it can force the two teardown-only failure modes
# (a failed registry snapshot, a failed condition-variable wait) that cannot be
# triggered with real std::bad_alloc / std::system_error. The production
# library above has no such code: the macro is never defined for it.
add_library(rtsc_server_testing STATIC
    src/server/server.cpp
    src/server/session_diag.cpp
    src/server/rsa_posix_stub.cpp
    src/crypto/rsa_server.cpp)
target_include_directories(rtsc_server_testing PUBLIC include)
target_compile_definitions(rtsc_server_testing PRIVATE RTSC_SERVER_TESTING)
target_link_libraries(rtsc_server_testing PUBLIC rtsc_proto rtsc_crypto rtsc_net rtsc_security rtsc_cliprdr rtsc_rdpdr rtsc_rdpsnd rtsc_drdynvc)
# The server's cliprdr static virtual channel runs the CliprdrServer handler
# (src/channel/cliprdr_server.cpp, built into rtsc_cliprdr); the rdpdr static
# virtual channel runs the RdpdrServer minimum handshake (built into
# rtsc_rdpdr); the rdpsnd static virtual channel runs the RdpsndServer audio
# handler fed by the ServerConfig audio_source_factory seam (built into
# rtsc_rdpsnd).
target_link_libraries(rtsc_server PUBLIC rtsc_proto rtsc_crypto rtsc_net rtsc_security rtsc_cliprdr rtsc_rdpdr rtsc_rdpsnd rtsc_drdynvc)

add_executable(rtsc_server_tests tests/test_server.cpp)
# The suite links the RTSC_SERVER_TESTING build so Stop()'s two teardown-only
# failure branches (snapshot allocation failure, condition-variable wait
# failure) can be forced through RTSC_TEST_STOP_FAIL. Behaviour without the
# variable is identical to the production library.
target_link_libraries(rtsc_server_tests PRIVATE rtsc_server_testing rtsc_proto rtsc_crypto rtsc_net rtsc_util)
target_include_directories(rtsc_server_tests PRIVATE tests)

# RDP server multi-session concurrency: N concurrent clients over Standard RDP
# Security, asserting per-session isolation (desktop geometry, framebuffer
# capture, session counter) plus cliprdr shared-clipboard concurrency
# (handshake, last-writer-wins, disconnect, stress).
add_executable(rtsc_server_multisession_tests tests/test_server_multisession.cpp)
target_link_libraries(rtsc_server_multisession_tests PRIVATE
                      rtsc_client rtsc_server rtsc_cliprdr rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_server_multisession_tests PRIVATE tests)

# Server-side CLIPRDR over real loopback sockets: one server session and the
# project's own client, asserting the clipboard round-trip in both directions
# and the handshake counters (design E1-E3).
add_executable(rtsc_server_cliprdr_e2e_tests tests/test_server_cliprdr_e2e.cpp)
target_link_libraries(rtsc_server_cliprdr_e2e_tests PRIVATE
                      rtsc_client rtsc_server rtsc_cliprdr rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_server_cliprdr_e2e_tests PRIVATE tests)

# Server-side RDPDR pairing over real loopback sockets: one server session
# running the RdpdrServer minimum handshake on its rdpdr static virtual channel
# and the project's own RdpdrClient, asserting the two sides interoperate
# (design R1-R5). A companion handler-pair harness pins the server-side
# diagnostics the live RdpServer does not publish.
add_executable(rtsc_server_rdpdr_e2e_tests tests/test_server_rdpdr_e2e.cpp)
target_link_libraries(rtsc_server_rdpdr_e2e_tests PRIVATE
                      rtsc_client rtsc_server rtsc_rdpdr rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_server_rdpdr_e2e_tests PRIVATE tests)
# The W11 route-A ActiveLoop wiring guard reads src/server/server.cpp at
# runtime, so the test needs the source root.
target_compile_definitions(rtsc_server_rdpdr_e2e_tests PRIVATE
                           "RTSC_SOURCE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")

# Server-side RDPSND over real loopback sockets: one server session running the
# RdpsndServer audio handler on its rdpsnd static virtual channel with the
# deterministic sine capture source, paired with the project's own RdpsndClient
# and a mock sink, asserting the negotiated wire handshake, that the client's
# Wave Confirm count matches the received Wave2 count, the channel id the name
# table assigns, and that a second concurrent session streams to a second
# client too (design 7.6).
add_executable(rtsc_server_rdpsnd_e2e_tests tests/test_server_rdpsnd_e2e.cpp)
target_link_libraries(rtsc_server_rdpsnd_e2e_tests PRIVATE
                      rtsc_client rtsc_server rtsc_rdpsnd rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_server_rdpsnd_e2e_tests PRIVATE tests)

# Windows GDI desktop capture: the real-desktop DesktopSource. Windows only;
# the DesktopSource interface stays platform neutral in rtsc/server/server.h.
# The implementation only needs the header plus gdi32/user32, so it does not
# link the whole rtsc_server library.
if(WIN32)
    add_library(rtsc_server_desktop_gdi STATIC src/server/desktop_gdi.cpp)
    target_include_directories(rtsc_server_desktop_gdi PUBLIC include)
    target_link_libraries(rtsc_server_desktop_gdi PUBLIC gdi32 user32)

add_executable(rtsc_desktop_gdi_tests tests/test_desktop_gdi.cpp)
target_link_libraries(rtsc_desktop_gdi_tests PRIVATE rtsc_server_desktop_gdi rtsc_util)
target_include_directories(rtsc_desktop_gdi_tests PRIVATE tests)
endif()

# Server-side desktop input injection. The mapping layer is platform neutral
# (it only turns InputEvent into PlatformInput) and is covered by ctest on every
# platform. The sink itself posts SendInput calls from a single worker thread on
# Windows; other platforms get a counting no-op so the host links unchanged.
add_library(rtsc_server_desktop_input_map STATIC src/server/desktop_input_map.cpp)
target_include_directories(rtsc_server_desktop_input_map PUBLIC include)

add_executable(rtsc_desktop_input_tests tests/test_desktop_input.cpp)
# The null sink is built into this test on every platform -- including Windows,
# where the production factory is the SendInput backend -- so the sink's
# Stats()/Inject accounting can be asserted without injecting real input or
# starting the Win32 worker thread.
target_sources(rtsc_desktop_input_tests PRIVATE
               src/server/desktop_input_null.cpp
               src/server/desktop_input_stats.cpp)
target_link_libraries(rtsc_desktop_input_tests PRIVATE rtsc_server_desktop_input_map rtsc_util)
target_include_directories(rtsc_desktop_input_tests PRIVATE tests)
if(WIN32)
    # The production Win32 sink is built into this suite as well, behind
    # RTSC_DESKTOP_INPUT_TESTING, so the teardown failure paths (a throwing
    # release append) can be reproduced without injecting real input. The
    # production factory stays compiled out in that build and the null sink
    # above keeps providing MakeWin32DesktopInputSink.
    target_sources(rtsc_desktop_input_tests PRIVATE src/server/desktop_input_win32.cpp)
    target_compile_definitions(rtsc_desktop_input_tests PRIVATE
                               RTSC_DESKTOP_INPUT_TESTING)
    target_link_libraries(rtsc_desktop_input_tests PRIVATE user32)
endif()

if(WIN32)
    add_library(rtsc_server_desktop_input STATIC
                src/server/desktop_input_win32.cpp
                src/server/desktop_input_stats.cpp)
    target_link_libraries(rtsc_server_desktop_input PUBLIC rtsc_server_desktop_input_map user32)
else()
    add_library(rtsc_server_desktop_input STATIC
                src/server/desktop_input_null.cpp
                src/server/desktop_input_stats.cpp)
    target_link_libraries(rtsc_server_desktop_input PUBLIC rtsc_server_desktop_input_map)
endif()

# Standalone host for the RDP server role: the same RdpServer the loopback
# tests drive, configured from the command line and served to a real client
# (mstsc). The GDI desktop capture is Windows-only; other platforms fall back to
# the synthetic test pattern inside the tool.
add_executable(rtsc_server_host
               tools/rtsc_server/main.cpp tools/rtsc_server/diag_format.cpp)
target_link_libraries(rtsc_server_host PRIVATE
                      rtsc_server rtsc_util rtsc_rdpsnd rtsc_server_desktop_input)
target_include_directories(rtsc_server_host PRIVATE tools/rtsc_server)
if(WIN32)
    target_link_libraries(rtsc_server_host PRIVATE rtsc_server_desktop_gdi rtsc_audio)
endif()

# RAIL ([MS-RDPERP]) wire structures and virtual channel.
add_executable(rtsc_rail_tests tests/test_rail.cpp)
target_link_libraries(rtsc_rail_tests PRIVATE rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_rail_tests PRIVATE tests)

# RAIL client integration: the "rail" static virtual channel handler, the
# Confirm Active RAIL capability set, and the Client-side registration.
add_executable(rtsc_rail_client_tests tests/test_rail_client.cpp)
target_link_libraries(rtsc_rail_client_tests PRIVATE
                       rtsc_rail rtsc_client rtsc_security rtsc_tls
                       rtsc_credssp rtsc_proto rtsc_crypto rtsc_net rtsc_ui rtsc_util)
target_include_directories(rtsc_rail_client_tests PRIVATE tests)

# RD Gateway ([MS-TSGU]) and RDP-UDP ([MS-RDPEUDP]) wire structures + tunnel.
# The end-to-end test drives the in-tree server through the tunnel, so this
# target links the client/server stack as well.
add_executable(rtsc_gateway_tests tests/test_gateway.cpp)
target_link_libraries(rtsc_gateway_tests PRIVATE
                      rtsc_gateway rtsc_client rtsc_server rtsc_proto
                      rtsc_crypto rtsc_util)
target_include_directories(rtsc_gateway_tests PRIVATE tests)

add_executable(rtsc_relay_tests tests/test_relay.cpp)
target_link_libraries(rtsc_relay_tests PRIVATE rtsc_relay rtsc_util)
target_include_directories(rtsc_relay_tests PRIVATE tests)

# 批782: standalone relay server executable. Parses a CONNECT frame naming the
# remote host:port and pumps bytes between the client and the target.
add_executable(rtsc_relay_server tools/rtsc_relay_server/main.cpp)
target_link_libraries(rtsc_relay_server PRIVATE rtsc_relay rtsc_net rtsc_util)
target_include_directories(rtsc_relay_server PRIVATE include)

add_executable(rtsc_relay_server_tests tests/test_relay_server.cpp)
target_link_libraries(rtsc_relay_server_tests PRIVATE rtsc_relay rtsc_util)
target_include_directories(rtsc_relay_server_tests PRIVATE tests)

# 批785: 多会话并发 + 鉴权 (offline, injectable seams).
add_executable(rtsc_relay_server_multi_tests tests/test_relay_server_multi.cpp)
target_link_libraries(rtsc_relay_server_multi_tests PRIVATE rtsc_relay rtsc_util)
target_include_directories(rtsc_relay_server_multi_tests PRIVATE tests)
add_test(NAME relay_server_multi COMMAND rtsc_relay_server_multi_tests)

# 批783: client-side relay handshake (send CONNECT, then raw byte stream).
add_executable(rtsc_relay_client_tests tests/test_relay_client.cpp)
target_link_libraries(rtsc_relay_client_tests PRIVATE rtsc_relay rtsc_util)
target_include_directories(rtsc_relay_client_tests PRIVATE tests)

add_executable(rtsc_p2p_tests tests/test_p2p.cpp)
target_link_libraries(rtsc_p2p_tests PRIVATE rtsc_p2p rtsc_util)
target_include_directories(rtsc_p2p_tests PRIVATE tests)

# 批784: P2P signaling + hole punch (offline, injectable seams; live STUN needs
# internet and is intentionally NOT in default ctest).
add_executable(rtsc_p2p_signaling_tests tests/test_p2p_signaling.cpp)
target_link_libraries(rtsc_p2p_signaling_tests PRIVATE rtsc_p2p rtsc_util)
target_include_directories(rtsc_p2p_signaling_tests PRIVATE tests)
add_test(NAME p2p_signaling COMMAND rtsc_p2p_signaling_tests)

# 批786: P2P two-end punch + TURN relay fallback (offline, injectable seams).
add_executable(rtsc_p2p_punch_turn_tests tests/test_p2p_punch_turn.cpp)
target_link_libraries(rtsc_p2p_punch_turn_tests PRIVATE rtsc_p2p rtsc_util)
target_include_directories(rtsc_p2p_punch_turn_tests PRIVATE tests)
add_test(NAME p2p_punch_turn COMMAND rtsc_p2p_punch_turn_tests)

# 批781: real public STUN client. The live probe needs internet access, so this
# executable is intentionally not registered with add_test (default ctest stays
# offline). Set RTSC_STUN_LIVE=1 to run the real UDP probe explicitly.
add_executable(rtsc_stun_live_tests tests/test_stun_live.cpp)
target_link_libraries(rtsc_stun_live_tests PRIVATE rtsc_p2p rtsc_util)
target_include_directories(rtsc_stun_live_tests PRIVATE tests)

enable_testing()
add_test(NAME proto COMMAND rtsc_tests)
add_test(NAME ber COMMAND rtsc_ber_tests)
add_test(NAME mcs COMMAND rtsc_mcs_tests)
add_test(NAME mcs_domain COMMAND rtsc_mcs_domain_tests)
add_test(NAME client_info COMMAND rtsc_client_info_tests)
add_test(NAME connect_machine COMMAND rtsc_connect_machine_tests)
add_test(NAME framing COMMAND rtsc_framing_tests)
add_test(NAME crypto COMMAND rtsc_crypto_tests)
add_test(NAME rsa COMMAND rtsc_rsa_tests)
add_test(NAME rdp_security COMMAND rtsc_rdp_security_tests)
add_test(NAME licensing COMMAND rtsc_licensing_tests)
add_test(NAME licensing_machine COMMAND rtsc_licensing_machine_tests)
add_test(NAME share COMMAND rtsc_share_tests)
add_test(NAME capabilities COMMAND rtsc_capabilities_tests)
add_test(NAME multimon COMMAND rtsc_multimon_tests)
add_test(NAME finalization COMMAND rtsc_finalization_tests)
add_test(NAME session_setup COMMAND rtsc_session_setup_tests)
add_test(NAME input COMMAND rtsc_input_tests)
add_test(NAME output COMMAND rtsc_output_tests)
add_test(NAME bitmap COMMAND rtsc_bitmap_tests)
add_test(NAME channel COMMAND rtsc_channel_tests)
add_test(NAME surface COMMAND rtsc_surface_tests)
add_test(NAME cliprdr COMMAND rtsc_cliprdr_tests)
add_test(NAME cliprdr_server COMMAND rtsc_cliprdr_server_tests)
add_test(NAME clipboard COMMAND rtsc_clipboard_tests)
add_test(NAME rdp_file COMMAND rtsc_rdp_file_tests)
add_test(NAME drdynvc COMMAND rtsc_drdynvc_tests)
add_test(NAME display_control COMMAND rtsc_display_control_tests)
add_test(NAME display_control_client
         COMMAND rtsc_display_control_client_tests)
add_test(NAME rdpusb COMMAND rtsc_rdpusb_tests)
add_test(NAME rdpdr COMMAND rtsc_rdpdr_tests)
add_test(NAME smartcard COMMAND rtsc_smartcard_tests)
add_test(NAME smartcard_channel COMMAND rtsc_smartcard_channel_tests)
add_test(NAME rdpdr_server COMMAND rtsc_rdpdr_server_tests)
add_test(NAME rdpdr_server_io COMMAND rtsc_rdpdr_server_io_tests)
add_test(NAME drive_enum COMMAND rtsc_drive_enum_tests)
add_test(NAME rdpsnd COMMAND rtsc_rdpsnd_tests)
add_test(NAME rdpei COMMAND rtsc_rdpei_tests)
add_test(NAME rdpei_client COMMAND rtsc_rdpei_client_tests)
add_test(NAME rdpsnd_client COMMAND rtsc_rdpsnd_client_tests)
add_test(NAME rdpsnd_server COMMAND rtsc_rdpsnd_server_tests)
add_test(NAME audio_source COMMAND rtsc_audio_source_tests)
add_test(NAME wasapi_capture COMMAND rtsc_wasapi_capture_tests)
add_test(NAME wasapi_render COMMAND rtsc_wasapi_render_tests)
add_test(NAME wav_recorder COMMAND rtsc_wav_recorder_tests)
add_test(NAME sink_queue COMMAND rtsc_sink_queue_tests)
add_test(NAME rdp6 COMMAND rtsc_rdp6_tests)
add_test(NAME nsc COMMAND rtsc_nsc_tests)
add_test(NAME rfx COMMAND rtsc_rfx_tests)
add_test(NAME rfx_rlgr COMMAND rtsc_rfx_rlgr_tests)
add_test(NAME rfx_dwt COMMAND rtsc_rfx_dwt_tests)
add_test(NAME rfx_quant COMMAND rtsc_rfx_quant_tests)
add_test(NAME rfx_tile COMMAND rtsc_rfx_tile_tests)
add_test(NAME rfx_decode COMMAND rtsc_rfx_decode_tests)
add_test(NAME rfx_progressive COMMAND rtsc_rfx_progressive_tests)
add_test(NAME rdpgfx COMMAND rtsc_rdpgfx_tests)
add_test(NAME rdpgfx_client COMMAND rtsc_rdpgfx_client_tests)
add_test(NAME drdynvc_server COMMAND rtsc_drdynvc_server_tests)
add_test(NAME rdpgfx_server COMMAND rtsc_rdpgfx_server_tests)
add_test(NAME orders COMMAND rtsc_orders_tests)
add_test(NAME rop COMMAND rtsc_rop_tests)
add_test(NAME ui COMMAND rtsc_ui_tests)
add_test(NAME present_path COMMAND rtsc_present_path_tests)
add_test(NAME d2d_render_path COMMAND rtsc_d2d_render_path_tests)
add_test(NAME ui_debug COMMAND rtsc_ui_debug_tests)
add_test(NAME gui_debug COMMAND rtsc_gui_debug_tests)
add_test(NAME mstsc_args COMMAND rtsc_mstsc_args_tests)
add_test(NAME graphics COMMAND rtsc_graphics_tests)
# The suite carries wall-clock budget assertions (fit_frame_under_16_7ms: a
# median under 16.7 ms for a 1440p fit frame). Those measure the whole machine,
# not just this process, so running them beside seven other test executables
# made the median read 18-25 ms on hardware that measures 3-7 ms alone: a false
# failure that says nothing about the renderer. Serialise this test so the
# budget stays a real gate instead of a scheduler artifact.
set_tests_properties(graphics PROPERTIES RUN_SERIAL TRUE)
add_test(NAME rdpgfx_pipeline COMMAND rtsc_rdpgfx_pipeline_tests)
add_test(NAME view COMMAND rtsc_view_tests)
add_test(NAME session_info COMMAND rtsc_session_info_tests)
add_test(NAME client COMMAND rtsc_client_tests)
add_test(NAME desktop_input COMMAND rtsc_desktop_input_tests)
if(WIN32)
    add_test(NAME tls COMMAND rtsc_tls_tests)
endif()
if(NOT WIN32 AND RTSC_TLS_OPENSSL)
    add_test(NAME tls_openssl COMMAND rtsc_tls_openssl_tests)
endif()
add_test(NAME credssp COMMAND rtsc_credssp_tests)
add_test(NAME ntlm COMMAND rtsc_ntlm_tests)
add_test(NAME credssp_sm COMMAND rtsc_credssp_sm_tests)
add_test(NAME server COMMAND rtsc_server_tests)
add_test(NAME server_multisession COMMAND rtsc_server_multisession_tests)
add_test(NAME server_cliprdr_e2e COMMAND rtsc_server_cliprdr_e2e_tests)
    add_test(NAME server_rdpdr_e2e COMMAND rtsc_server_rdpdr_e2e_tests)
    add_test(NAME server_rdpsnd_e2e COMMAND rtsc_server_rdpsnd_e2e_tests)

# Server-side RDPGFX over real loopback sockets: the in-tree RdpServer streams
# frames through the Graphics dynamic channel and the project's own RdpGfxClient
# renders them, asserting the whole chain (DVC caps exchange -> CREATE_RSP ->
# CAPS_CONFIRM -> START/WIRE/END_FRAME) plus zero static-channel framing errors.
add_executable(rtsc_server_rdpgfx_e2e_tests tests/test_server_rdpgfx_e2e.cpp)
target_link_libraries(rtsc_server_rdpgfx_e2e_tests PRIVATE
                      rtsc_client rtsc_server rtsc_drdynvc rtsc_urbrdc
                      rtsc_proto rtsc_crypto rtsc_util)
target_include_directories(rtsc_server_rdpgfx_e2e_tests PRIVATE tests)
add_test(NAME server_rdpgfx_e2e COMMAND rtsc_server_rdpgfx_e2e_tests)

# rtsc_server_host owns its own main(), so it is driven as a process. These
# cases cover the start-up safety gate (desktop input injection must not be
# combined silently with credentials that are not verified) and the shutdown
# counter line that main() assembles from FormatInputStats().
foreach(host_cli_case IN ITEMS help refuse_no_enhanced refuse_any_credentials
                               acknowledged_start stats_line periodic_stats_line)
    add_test(NAME host_cli_${host_cli_case}
             COMMAND ${CMAKE_COMMAND}
                     -DHOST=$<TARGET_FILE:rtsc_server_host>
                     -DCASE=${host_cli_case}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/host_cli_check.cmake)
endforeach()

# rtsc_gui also owns its own main(), so its command line is driven as a
# process. These cases pin the dialog-emitted --no-microphone/--no-camera
# switches (before batch1060 the front-end rejected them with exit 2), the
# positive toggle forms, and the --relay error text.
if(WIN32)
    foreach(gui_cli_case IN ITEMS no_camera_help no_microphone_help
                                   no_audio_help
                                   microphone_camera_positive_forms
                                   clipboard_audio_positive_forms
                                   relay_bad_port
                                   usb_spec_bare_rejected)
        add_test(NAME gui_cli_${gui_cli_case}
                 COMMAND ${CMAKE_COMMAND}
                         -DGUI=$<TARGET_FILE:rtsc_gui>
                         -DCASE=${gui_cli_case}
                         -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}
                         -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_cli_check.cmake)
    endforeach()
endif()
if(WIN32)
    add_test(NAME desktop_gdi COMMAND rtsc_desktop_gdi_tests)
endif()
add_test(NAME rail COMMAND rtsc_rail_tests)
add_test(NAME rail_client COMMAND rtsc_rail_client_tests)
add_test(NAME gateway COMMAND rtsc_gateway_tests)
add_test(NAME relay COMMAND rtsc_relay_tests)
add_test(NAME relay_server COMMAND rtsc_relay_server_tests)
add_test(NAME relay_client COMMAND rtsc_relay_client_tests)
add_test(NAME p2p COMMAND rtsc_p2p_tests)

if(MSVC)
    target_compile_options(rtsc_relay_server PRIVATE /W4 /WX)
    target_compile_options(rtsc_relay_server_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_relay_client_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_p2p_signaling_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_p2p_punch_turn_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_ber_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_mcs_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_mcs_domain_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_client_info_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_connect_machine_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_framing_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_crypto_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_rsa_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_rdp_security_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_licensing_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_licensing_machine_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_share_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_capabilities_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_multimon_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_finalization_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_session_setup_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_input_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_output_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_bitmap_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_channel_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_surface_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_cliprdr_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_cliprdr_server_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_clipboard_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_drdynvc_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_display_control_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_display_control_client_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_rdpusb_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_urbrdc PRIVATE /W4 /WX)
    if(WIN32)
        target_compile_options(rtsc_usb_win32 PRIVATE /W4 /WX)
    endif()
    target_compile_options(rtsc_rdpdr_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_smartcard_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_smartcard_channel_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_smartcard PRIVATE /W4 /WX)
    target_compile_options(rtsc_rdpdr_server_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_rdpdr_server_io_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_drive_enum_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_rdpdr PRIVATE /W4 /WX)
    target_compile_options(rtsc_rdpsnd_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_rdpei_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_rdpei_client_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_rdpsnd_client_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_rdpsnd_server_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_audio_source_tests PRIVATE /W4 /WX)
target_compile_options(rtsc_wasapi_capture_tests PRIVATE /W4 /WX)
target_compile_options(rtsc_wasapi_render_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_sink_queue_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_cliprdr PRIVATE /W4 /WX)
    if(WIN32)
        target_compile_options(rtsc_audio PRIVATE /W4 /WX)
        target_compile_options(rtsc_rdpsnd PRIVATE /W4 /WX)
    endif()
    target_compile_options(rtsc_rdp6_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_nsc_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_orders_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_rop_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_render PRIVATE /W4 /WX)
    target_compile_options(rtsc_ui_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_connection_dialog_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_screenshot_tests PRIVATE /W4 /WX)
target_compile_options(rtsc_diag_format_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_graphics_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_rdpgfx_pipeline_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_drdynvc PRIVATE /W4 /WX)
    target_compile_options(rtsc_drdynvc_server_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_rdpgfx_server_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_view_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_session_info_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_client_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_net_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_security_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_rdp_standard_security_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_server_security_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_gui_send_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_connect PRIVATE /W4 /WX)
    target_compile_options(rtsc_gui PRIVATE /W4 /WX)
    target_compile_options(rtsc_bench PRIVATE /W4 /WX)
    target_compile_options(rtsc_server_host PRIVATE /W4 /WX)
    if(WIN32)
        target_compile_options(rtsc_tls_tests PRIVATE /W4 /WX)
    endif()
    target_compile_options(rtsc_credssp_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_ntlm_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_credssp_sm_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_server PRIVATE /W4 /WX)
    target_compile_options(rtsc_server_testing PRIVATE /W4 /WX)
    target_compile_options(rtsc_server_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_server_multisession_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_server_cliprdr_e2e_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_server_rdpdr_e2e_tests PRIVATE /W4 /WX)
        target_compile_options(rtsc_server_rdpsnd_e2e_tests PRIVATE /W4 /WX)
        target_compile_options(rtsc_server_rdpgfx_e2e_tests PRIVATE /W4 /WX)
    if(WIN32)
        target_compile_options(rtsc_server_desktop_gdi PRIVATE /W4 /WX)
        target_compile_options(rtsc_desktop_gdi_tests PRIVATE /W4 /WX)
    endif()
    target_compile_options(rtsc_server_desktop_input_map PRIVATE /W4 /WX)
    target_compile_options(rtsc_server_desktop_input PRIVATE /W4 /WX)
    target_compile_options(rtsc_desktop_input_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_rail_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_rail PRIVATE /W4 /WX)
    target_compile_options(rtsc_rail_client_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_gateway_tests PRIVATE /W4 /WX)
    target_compile_options(rtsc_gateway PRIVATE /W4 /WX)
endif()

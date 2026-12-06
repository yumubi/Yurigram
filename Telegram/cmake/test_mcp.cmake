# This file is part of Telegram Desktop,
# the official desktop application for the Telegram messaging service.
#
# For license and copyright information please follow this link:
# https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL

add_executable(test_mcp)
init_non_host_target(test_mcp "(tests)")

nice_target_sources(test_mcp ${src_loc}
PRIVATE
    mcp/mcp_core_args.cpp
    mcp/mcp_core_args.h
    mcp/mcp_core_http.cpp
    mcp/mcp_core_http.h
    mcp/mcp_core_protocol.cpp
    mcp/mcp_core_protocol.h
    mcp/mcp_core_scan.cpp
    mcp/mcp_core_scan.h
    mcp/mcp_core_text.cpp
    mcp/mcp_core_text.h
    tests/test_mcp.cc
    tests/test_named_checks.hpp
)

target_include_directories(test_mcp
PRIVATE
    ${src_loc}
)

target_link_libraries(test_mcp
PRIVATE
    desktop-app::lib_base
)

set_target_properties(test_mcp PROPERTIES
    EXCLUDE_FROM_ALL TRUE
    EXCLUDE_FROM_DEFAULT_BUILD TRUE
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test_mcp
)

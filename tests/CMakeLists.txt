# Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
# SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
add_executable(spectra_dsp_tests test_dsp.cpp)
target_link_libraries(spectra_dsp_tests PRIVATE spectra_dsp)
add_test(NAME dsp COMMAND spectra_dsp_tests)
target_include_directories(spectra_dsp_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

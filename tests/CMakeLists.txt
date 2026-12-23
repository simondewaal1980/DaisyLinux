add_library(daisy_test_support STATIC
    test_support.h
    test_support.cpp
)
target_include_directories(daisy_test_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(daisy_test_support PUBLIC daisy_core Qt6::Test Qt6::Gui Qt6::Network Qt6::Sql)

set(DAISY_TEST_ENV "QT_QPA_PLATFORM=offscreen;XDG_RUNTIME_DIR=/tmp/opencode/xdg-runtime;HOME=/tmp/opencode/home")

function(daisy_add_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE daisy_test_support)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES
        ENVIRONMENT "${DAISY_TEST_ENV}"
        TIMEOUT 120
    )
endfunction()

daisy_add_test(test_daisy_core)
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test_security.cpp)
    daisy_add_test(test_security)
endif()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test_library.cpp)
    daisy_add_test(test_library)
endif()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test_audio.cpp)
    daisy_add_test(test_audio)
endif()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test_browser.cpp)
    daisy_add_test(test_browser)
endif()

if(DAISY_BUILD_GUI AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test_gui.cpp)
    add_executable(test_gui test_gui.cpp)
    target_link_libraries(test_gui PRIVATE daisy_test_support daisy_ui)
    add_test(NAME test_gui COMMAND test_gui)
    set_tests_properties(test_gui PROPERTIES
        ENVIRONMENT "${DAISY_TEST_ENV};QTWEBENGINE_CHROMIUM_FLAGS=--no-sandbox --disable-gpu;QTWEBENGINE_DISABLE_SANDBOX=1"
        TIMEOUT 180
    )
endif()

cmake_minimum_required(VERSION 3.22)
if(POLICY CMP0167)
    cmake_policy(SET CMP0167 NEW)
endif()
# Release jobs pass the tag version explicitly. A source checkout uses its
# nearest version tag, with a fallback for snapshots without Git metadata.
if(NOT DEFINED SOUXIN_VERSION AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git")
    execute_process(COMMAND git describe --tags --abbrev=0 --match "v[0-9]*"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" OUTPUT_VARIABLE tag
        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(tag MATCHES "^v([0-9]+[.][0-9]+[.][0-9]+)$")
        set(SOUXIN_VERSION "${CMAKE_MATCH_1}")
    endif()
endif()
if(NOT DEFINED SOUXIN_VERSION)
    set(SOUXIN_VERSION 0.2.0)
endif()
if(NOT SOUXIN_VERSION MATCHES "^[0-9]+[.][0-9]+[.][0-9]+$")
    message(FATAL_ERROR "Expected SOUXIN_VERSION in MAJOR.MINOR.PATCH format")
endif()
project(souxin VERSION "${SOUXIN_VERSION}" LANGUAGES CXX)
include(GNUInstallDirs)
include(CTest)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE
    GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
find_package(Fcitx5Core 5.1.13 REQUIRED)
find_package(LibIMEPinyin 1.1.13 REQUIRED)
set(SOUXIN_BASE_DICT "${LIBIME_INSTALL_PKGDATADIR}/sc.dict" CACHE FILEPATH "libime system Pinyin dictionary")

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS data/punctuation.tsv)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/data/punctuation.tsv" SOUXIN_PUNCTUATION)
configure_file(src/defaults.h.in defaults.h @ONLY)

add_library(souxin_core STATIC src/lexicon.cpp src/settings.cpp)
set_target_properties(souxin_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(souxin_core PRIVATE SOUXIN_BASE_DICT="${SOUXIN_BASE_DICT}")
if(LibIMEPinyin_VERSION VERSION_GREATER_EQUAL "1.1.15")
    target_compile_definitions(souxin_core PRIVATE SOUXIN_HISTORY_WITH_CODE)
endif()
if(LibIMEPinyin_VERSION VERSION_GREATER_EQUAL "1.1.18")
    target_compile_definitions(souxin_core PRIVATE SOUXIN_MIXED_LETTERS)
endif()
target_link_libraries(souxin_core PUBLIC LibIME::Pinyin Fcitx5::Core)
target_include_directories(souxin_core PUBLIC src PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_options(souxin_core PRIVATE -Wall -Wextra -Wpedantic)

add_library(souxin MODULE src/engine.cpp src/cloud.cpp)
target_link_libraries(souxin PRIVATE souxin_core)
target_compile_definitions(souxin PRIVATE SOUXIN_BINDIR="${CMAKE_INSTALL_FULL_BINDIR}")
target_compile_options(souxin PRIVATE -Wall -Wextra -Wpedantic)
set_target_properties(souxin PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/addon")
install(TARGETS souxin LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}/fcitx5")
foreach(folder addon inputmethod)
    configure_file(data/${folder}/souxin.conf share/fcitx5/${folder}/souxin.conf @ONLY)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/share/fcitx5/${folder}/souxin.conf"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/fcitx5/${folder}")
endforeach()
configure_file(tools/souxin-cloud souxin-cloud @ONLY)
install(PROGRAMS tools/souxin-dict "${CMAKE_CURRENT_BINARY_DIR}/souxin-cloud"
        tools/souxin-punctuation tools/souxin-dict-gui
        DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(FILES data/punctuation.tsv DESTINATION "${CMAKE_INSTALL_DATADIR}/fcitx5/souxin")
configure_file(data/souxin-cloud.service.in souxin-cloud.service @ONLY)
install(FILES data/souxin-cloud.socket "${CMAKE_CURRENT_BINARY_DIR}/souxin-cloud.service"
        DESTINATION lib/systemd/user)
install(FILES examples/words.tsv examples/punctuation.tsv examples/phrases.tsv
        DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/fcitx5-souxin/examples")
install(FILES examples/systemd/souxin-weekly.service examples/systemd/souxin-weekly.timer
        DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/fcitx5-souxin/examples/systemd")
install(FILES README.md DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/fcitx5-souxin")
install(FILES tests/everyday.tsv DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/fcitx5-souxin/tests")
install(FILES docs/cloud.md docs/dictionaries.md docs/evaluation.md
        DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/fcitx5-souxin/docs")
install(FILES docs/images/dictionary.png docs/images/punctuation.png
        docs/images/typing.png docs/images/settings.png
        DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/fcitx5-souxin/docs/images")

if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_executable(fcitx_integration tests/fcitx_integration.cpp)
    target_link_libraries(fcitx_integration PRIVATE Fcitx5::Core)
    add_dependencies(fcitx_integration souxin)
    set(runner ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_fcitx.py
               $<TARGET_FILE:fcitx_integration> ${CMAKE_CURRENT_BINARY_DIR})
    add_test(NAME fcitx_integration COMMAND ${runner})
    add_test(NAME fcitx_cloud COMMAND ${runner} --cloud)
    add_test(NAME dictionary COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_dict.py)
    add_test(NAME dictionary_gui COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_dict_gui.py)
    add_test(NAME punctuation_editor COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_punctuation.py)
    add_test(NAME cloud_provider COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cloud.py)
endif()

# Build a side-by-side Debian package. Packaging never changes the Fcitx profile.
set(CPACK_PACKAGE_NAME "fcitx5-souxin")
set(CPACK_PACKAGE_CONTACT "Souxin contributors")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Native Fcitx 5 Pinyin engine with SCEL import and local learning")
set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SECTION utils)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_DEPENDS "fcitx5 (>= 5.1.13), libime-data, libime-data-language-model, libime-bin, python3, python3-gi, gir1.2-gtk-3.0, libglib2.0-bin, ca-certificates")
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "curl")
set(CPACK_STRIP_FILES YES)
include(CPack)

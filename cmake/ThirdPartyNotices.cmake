foreach(var OUT SHARE REPO CESIUM PRODUCT QT_VERSION)
    if(NOT DEFINED ${var} OR "${${var}}" STREQUAL "")
        message(FATAL_ERROR "ThirdPartyNotices.cmake needs -D${var}=...")
    endif()
endforeach()

string(REPLACE "." ";" qt_parts "${QT_VERSION}")
list(GET qt_parts 0 qt_major)
list(GET qt_parts 1 qt_minor)

set(text "Third-party software in ${PRODUCT}\n\n")
string(APPEND text
    "Qt ${QT_VERSION} is used under the GNU Lesser General Public License version 3 (LGPL-3.0.txt, which "
    "incorporates GPL-3.0.txt) and is dynamically linked, as separate libraries you can replace. "
    "Copyright (C) The Qt Company Ltd. and other contributors. "
    "Source: https://download.qt.io/archive/qt/${qt_major}.${qt_minor}/${QT_VERSION}/\n\n"
    "FFmpeg, which Qt Multimedia ships as the separate libraries avcodec, avformat, avutil, swresample and "
    "swscale, is used under the GNU Lesser General Public License version 2.1 or later (LGPL-2.1.txt). "
    "Source: https://ffmpeg.org/download.html\n\n"
    "Other LGPL libraries are linked into the program. For three years after each release, anyone who received it can "
    "ask on the issues page for the object files needed to relink it with a modified version of those libraries, for "
    "no more than the cost of sending them. You may modify the program for your own use and reverse engineer it to "
    "debug those changes.\n\n"
    "Material Symbols icons, Copyright Google LLC, are used under the Apache License 2.0, whose text is in the "
    "Cesium Native section below.\n\n"
    "The notices of the other components follow, each as its authors publish it.\n")

macro(add_notice title file)
    if(EXISTS "${file}")
        file(READ "${file}" body)
        string(APPEND text "\n\n==================== ${title} ====================\n\n${body}")
    else()
        message(FATAL_ERROR "no licence file for ${title} at ${file}")
    endif()
endmacro()

add_notice("Cesium Native" "${CESIUM}/LICENSE")
add_notice("milsymbol" "${REPO}/src/app/third_party/milsymbol/LICENSE")
add_notice("PMTiles reader (Protomaps)" "${REPO}/src/map/engine/third_party/pmtiles/LICENSE")

file(GLOB ports LIST_DIRECTORIES true "${SHARE}/*")
list(SORT ports)
set(count 0)
foreach(dir IN LISTS ports)
    get_filename_component(name "${dir}" NAME)
    if(NOT EXISTS "${dir}/copyright" OR name MATCHES "^vcpkg-" OR name STREQUAL "catch2" OR name STREQUAL "doctest")
        continue()
    endif()
    add_notice("${name}" "${dir}/copyright")
    math(EXPR count "${count} + 1")
endforeach()
if(count EQUAL 0)
    message(FATAL_ERROR "no vcpkg copyright files under ${SHARE}")
endif()

file(MAKE_DIRECTORY "${OUT}")
file(WRITE "${OUT}/THIRD-PARTY-NOTICES.txt.new" "${text}")
file(COPY_FILE "${OUT}/THIRD-PARTY-NOTICES.txt.new" "${OUT}/THIRD-PARTY-NOTICES.txt" ONLY_IF_DIFFERENT)
file(REMOVE "${OUT}/THIRD-PARTY-NOTICES.txt.new")
foreach(licence LGPL-3.0.txt GPL-3.0.txt LGPL-2.1.txt)
    file(COPY_FILE "${REPO}/licenses/${licence}" "${OUT}/${licence}" ONLY_IF_DIFFERENT)
endforeach()

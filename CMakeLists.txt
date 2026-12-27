cmake_minimum_required(VERSION 3.13)
project(MacOS9Audio C)
set(CMAKE_C_STANDARD 99)
add_compile_options(-Wno-multichar -Wall)

add_application(SoundTest tonetest/tonetest.c TYPE "APPL" CREATOR "SndT")
target_link_libraries(SoundTest NameRegistryLib DriverServicesLib)

add_application(SoundTree regdump/regdump.c TYPE "APPL" CREATOR "SndR")
target_link_libraries(SoundTree NameRegistryLib)

add_application(SoundOutput stage1/output.c TYPE "APPL" CREATOR "SndO")
target_link_libraries(SoundOutput NameRegistryLib DriverServicesLib SoundLib)

# ---- the extension: a Component Manager file (type 'thng') for the Extensions folder ----
add_library(iBookSoundLib SHARED extension/output.c)
set_target_properties(iBookSoundLib PROPERTIES
    LINK_FLAGS "-Wl,-eMainRD -Wl,-bE:${CMAKE_CURRENT_SOURCE_DIR}/extension/output.exp"
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/extension/output.exp")
target_link_libraries(iBookSoundLib NameRegistryLib DriverServicesLib SoundLib InterfaceLib)
add_custom_command(OUTPUT iBookSound.pef
    COMMAND ${MAKE_PEF} libiBookSoundLib.so -o iBookSound.pef
    DEPENDS iBookSoundLib)
add_custom_command(OUTPUT iBookSound.bin
    COMMAND ${REZ} ${REZ_FLAGS} ${CMAKE_CURRENT_SOURCE_DIR}/extension/output.r
            ${CMAKE_CURRENT_SOURCE_DIR}/extension/icons.r
            -o "Sound Support" --cc iBookSound.bin -t "thng" -c "iBkS"
    DEPENDS iBookSound.pef ${CMAKE_CURRENT_SOURCE_DIR}/extension/output.r ${CMAKE_CURRENT_SOURCE_DIR}/extension/icons.r
    VERBATIM)
add_custom_target(iBookSound ALL DEPENDS iBookSound.bin)

add_application(SoundCheck check/check.c TYPE "APPL" CREATOR "SndC")
target_link_libraries(SoundCheck SoundLib)

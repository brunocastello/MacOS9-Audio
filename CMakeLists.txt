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

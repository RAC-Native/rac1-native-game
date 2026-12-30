# The console's forms of the engine's maths (../over_engine/rac/math) compared on the console with the engine's own (main_wiiu.cpp), with
# devkitPro's powerpc-eabi-cmake: rac1_mathtest.rpx, its lines over UDP. To run after a change to them, or to the engine's rac/math.
cmake_minimum_required(VERSION 3.20)
project(rac1_wiiu_mathtest CXX)

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
# (the game's own options and definitions: ../game/CMakeLists.txt)
add_compile_options(-O2 -frounding-math -ffp-contract=off -fno-strict-aliasing -w)
foreach(side engine console)
    add_library(mathtest_${side} OBJECT ${side}_forms.cpp ${ROOT}/engine/src/rac/math/trig.cpp ${ROOT}/engine/src/rac/math/motion.cpp)
    target_compile_features(mathtest_${side} PRIVATE cxx_std_20)
    target_compile_definitions(mathtest_${side} PRIVATE RAC_PS2_NS=mathtest_${side} RAC_PS2_ENV_PREFIX="RAC1_" RAC_PS2_EE_DIRECT_BASE=939524096
        RAC_PS2_EE_SESSION=1 RAC_PS2_EE_WORDS_BE=1 RAC_PS2_FPU_ARM_FZ=1 RAC_PS2_FPU_RAW=1 thread_local=)
    if(side STREQUAL "console")
        target_include_directories(mathtest_console PRIVATE ${ROOT}/ports/wiiu/over_engine)
    endif()
    target_include_directories(mathtest_${side} PRIVATE ${ROOT}/engine/src)
endforeach()
add_executable(rac1_mathtest main_wiiu.cpp $<TARGET_OBJECTS:mathtest_engine> $<TARGET_OBJECTS:mathtest_console>)
target_compile_features(rac1_mathtest PRIVATE cxx_std_20)
wut_create_rpx(rac1_mathtest)

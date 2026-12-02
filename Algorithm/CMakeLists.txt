# 作用：将纯波形算法加入固件，不依赖 HAL。
target_sources(${CMAKE_PROJECT_NAME} PRIVATE wave_shape.c signal_timing.c signal_measure.c sweep.c)
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_sources(${CMAKE_PROJECT_NAME} PRIVATE signal_spectrum.c)

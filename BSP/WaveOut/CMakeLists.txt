# 作用：加入 TIM6、DAC1、DMA 输出适配模块。
target_sources(${CMAKE_PROJECT_NAME} PRIVATE bsp_wave_out.c bsp_wave_copy.c)
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

# 作用：接入 ADC 回采驱动。
target_sources(${CMAKE_PROJECT_NAME} PRIVATE bsp_adc_capture.c)
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

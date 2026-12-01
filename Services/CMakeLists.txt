# 作用：将波形输出业务服务加入固件。
target_sources(${CMAKE_PROJECT_NAME} PRIVATE generator.c self_test.c)
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

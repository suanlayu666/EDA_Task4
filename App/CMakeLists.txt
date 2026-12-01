# 作用：加入应用调度、波形控制页、数字键盘和触摸校准页。
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    app.c
    UI/ui.c
    UI/ui_calibration.c
)
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/UI
)

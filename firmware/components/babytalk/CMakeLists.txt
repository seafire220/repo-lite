# BabyTalk's speech-to-text engine (third_party/babytalk, MIT) on the board: the same files the computer builds,
# here with the ESP32-P4's vector unit and both cores (as BabyTalk's own mmrt component builds them for the P4).
set(B ${CMAKE_CURRENT_LIST_DIR}/../../../third_party/babytalk)
idf_component_register(SRCS ${B}/mmrt/mmrt.c ${B}/mmrt/mmrt_ref.c ${B}/mmrt/mmrt_port.c ${B}/mmrt/mmrt_f32.c
                            ${B}/mmrt/mmrt_p4.S ${B}/stt/stt_core.c ${B}/stt/kws.c ${B}/lite_vocab.c
                       INCLUDE_DIRS ${B} ${B}/mmrt ${B}/stt
                       REQUIRES esp_timer heap freertos esp_hw_support)
target_compile_definitions(${COMPONENT_LIB} PUBLIC MMRT_P4 PRIVATE MMRT_C1 MMRT_ROWDOT)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)

# QR Code generator (third_party/qrcodegen, MIT): the QR code the settings page shows a phone, as the computer
# builds it.
set(Q ${CMAKE_CURRENT_LIST_DIR}/../../../third_party/qrcodegen)
idf_component_register(SRCS ${Q}/qrcodegen.c
                       INCLUDE_DIRS ${Q})
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -w)

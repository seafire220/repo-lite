# The core: the conversation, the speech planner and memory. Nothing here is board-specific.
add_library(lite_core STATIC
  src/lite/core/audio.cpp
  src/lite/core/backgrounds.cpp
  src/lite/core/backup.cpp
  src/lite/core/cards.cpp
  src/lite/core/characters.cpp
  src/lite/core/cloning.cpp
  src/lite/core/conversation.cpp
  src/lite/core/crypto.cpp
  src/lite/core/day.cpp
  src/lite/core/device.cpp
  src/lite/core/files.cpp
  src/lite/core/listen.cpp
  src/lite/core/listening.cpp
  src/lite/core/live_motion.cpp
  src/lite/core/llm.cpp
  src/lite/core/memory.cpp
  src/lite/core/mocap.cpp
  src/lite/core/motions.cpp
  src/lite/core/onboard.cpp
  src/lite/core/overlays.cpp
  src/lite/core/phone_apps.cpp
  src/lite/core/pico_voice.cpp
  src/lite/core/persona.cpp
  src/lite/core/planner.cpp
  src/lite/core/net.cpp
  src/lite/core/prompt.cpp
  src/lite/core/qr.cpp
  src/lite/core/search.cpp
  src/lite/core/settings.cpp
  src/lite/core/speech_text.cpp
  src/lite/core/stage_link.cpp
  src/lite/core/syllables.cpp
  src/lite/core/temperament.cpp
  src/lite/core/threads.cpp
  src/lite/core/updates.cpp
  src/lite/core/voice.cpp
  src/lite/core/weather.cpp
  src/lite/core/wifi.cpp
  src/lite/core/wakeword.cpp
  src/lite/core/web.cpp
  src/lite/core/zip_write.cpp
)
target_include_directories(lite_core PUBLIC src)
find_package(Threads REQUIRED)
target_link_libraries(lite_core PUBLIC lite_stage Threads::Threads PRIVATE babytalk_stt miniz qrcodegen svox_pico tweetnacl)
target_include_directories(lite_core PRIVATE ${PROJECT_SOURCE_DIR}/third_party/babytalk)
target_compile_options(lite_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)

add_executable(lite-tests main.cpp test_json.cpp test_puppet.cpp test_physics.cpp test_raster.cpp test_director.cpp test_rig.cpp test_planner.cpp test_llm.cpp test_voice.cpp test_onboard.cpp test_backdrop.cpp test_shots.cpp test_speech_text.cpp test_conversation.cpp test_listening.cpp test_memory.cpp test_characters.cpp test_settings.cpp test_persona.cpp test_day.cpp test_alarms.cpp test_weather.cpp test_web.cpp test_overlays.cpp test_backgrounds.cpp test_wakeword.cpp test_live.cpp
  test_live_motion.cpp test_gestures.cpp test_mocap.cpp test_pico_voice.cpp test_cards.cpp test_wifi.cpp test_updates.cpp test_temperament.cpp test_cloning.cpp test_touch.cpp)
target_link_libraries(lite-tests PRIVATE lite_host_support lite_core miniz tweetnacl)
if(TARGET lite_host_tls)   # the live camera's HTTPS on a computer, with OpenSSL (host/tls.*)
  target_link_libraries(lite-tests PRIVATE lite_host_tls)
endif()
target_compile_definitions(lite-tests PRIVATE LITE_SHARED="${PROJECT_SOURCE_DIR}/shared"
                                               LITE_FIXTURES="${PROJECT_SOURCE_DIR}/fixtures"
                                               LITE_SPEECH_MODEL="${PROJECT_SOURCE_DIR}/build/speech/citrinet256_noisy_int8.mmrt")
add_test(NAME lite-tests COMMAND lite-tests)

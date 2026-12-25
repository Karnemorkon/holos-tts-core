# CLI: unit-тести парсера аргументів + базові smoke-перевірки (без моделей).
add_executable(test_cli_args test_cli_args.cpp ${CMAKE_SOURCE_DIR}/src/cli/cli_args.cpp)
target_include_directories(test_cli_args PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME cli_args COMMAND test_cli_args)

if(TARGET holos-cli)
  add_test(NAME cli_version COMMAND holos-cli version)
  add_test(NAME cli_help COMMAND holos-cli --help)
  add_test(NAME cli_synth_help COMMAND holos-cli synth --help)
  add_test(NAME cli_verbalize_rule COMMAND holos-cli verbalize --mode rule "Привіт 123")
  add_test(NAME cli_bad_option COMMAND holos-cli synth --bogus)
  set_tests_properties(cli_bad_option PROPERTIES WILL_FAIL TRUE)
  add_test(NAME cli_bad_speed COMMAND holos-cli synth --speed 9 "Привіт")
  set_tests_properties(cli_bad_speed PROPERTIES WILL_FAIL TRUE)
  add_test(NAME cli_bad_chunk_without_stream COMMAND holos-cli synth --chunk-frames 10 "Привіт")
  set_tests_properties(cli_bad_chunk_without_stream PROPERTIES WILL_FAIL TRUE)
endif()

  # M0: мінімальні тести. Golden-тести PCM (порівняння з Python) — M1.
if(TARGET holos_core)
  add_executable(test_text_limits test_text_limits.cpp)
  target_include_directories(test_text_limits PRIVATE ${CMAKE_SOURCE_DIR}/src)
  add_test(NAME text_limits COMMAND test_text_limits)

  add_executable(test_stress_dictionary test_stress_dictionary.cpp)
  target_link_libraries(test_stress_dictionary PRIVATE holos_core)
  add_test(NAME stress_dictionary COMMAND test_stress_dictionary "${CMAKE_SOURCE_DIR}/models/stress.trie")

  # Golden parity for the ipa_uk phonemizer (vs Python ipa_uk.ipa).
  add_executable(test_ipa test_ipa.cpp)
  target_link_libraries(test_ipa PRIVATE holos_core)
  add_test(NAME ipa_golden COMMAND test_ipa "${CMAKE_CURRENT_SOURCE_DIR}/ipa_golden.tsv")

  # Golden parity for the text-prep stage (vs Python app.tts_pipeline text funcs).
  add_executable(test_text_prep test_text_prep.cpp)
  target_link_libraries(test_text_prep PRIVATE holos_core)
  add_test(NAME textprep_golden COMMAND test_text_prep "${CMAKE_CURRENT_SOURCE_DIR}/textprep_golden.json")

  # Golden parity for the CharTokenizer (vs Python CharTokenizer on phonemes).
  add_executable(test_tokenizer test_tokenizer.cpp)
  target_link_libraries(test_tokenizer PRIVATE holos_core)
  add_test(NAME tokenizer_golden COMMAND test_tokenizer
    "${CMAKE_CURRENT_SOURCE_DIR}/vocab.json"
    "${CMAKE_CURRENT_SOURCE_DIR}/tokenizer_golden.json")

  # M1e smoke: повний text->audio ланцюжок (потрібні моделі; не ctest).
  if(HOLOS_WITH_ORT)
    add_executable(test_synth test_synth.cpp)
    target_link_libraries(test_synth PRIVATE holos_core)

    # WAV decode/resample (без моделей).
    add_executable(test_audio_io test_audio_io.cpp)
    target_link_libraries(test_audio_io PRIVATE holos_core)
    add_test(NAME audio_io COMMAND test_audio_io)

    # PCM16-конвертація стрімінгу (без моделей, Issue #18).
    add_executable(test_audio_pcm test_audio_pcm.cpp)
    target_link_libraries(test_audio_pcm PRIVATE holos_core)
    add_test(NAME audio_pcm COMMAND test_audio_pcm)

    # Декод/ресемпл універсальний; + native npy roundtrip (без моделей).
    add_executable(test_custom_voices test_custom_voices.cpp)
    target_link_libraries(test_custom_voices PRIVATE holos_core)
    add_test(NAME custom_voices COMMAND test_custom_voices
      "${CMAKE_CURRENT_SOURCE_DIR}/voice_npy_fixture.npy")

    # Golden-тест voice encoder (порівняння з Python ONNX); skip (77) без моделі.
    add_executable(test_voice_encoder test_voice_encoder.cpp)
    target_link_libraries(test_voice_encoder PRIVATE holos_core)
    add_test(NAME voice_encoder_golden COMMAND test_voice_encoder
      "${CMAKE_CURRENT_SOURCE_DIR}/voice_encoder_golden.txt"
      "${HOLOS_TEST_VOICE_ENCODER}")
    set_tests_properties(voice_encoder_golden PROPERTIES SKIP_RETURN_CODE 77)

    # Golden-тест lilstressor-uk (INT8, C++ ORT vs Python ORT на dev500);
    # skip (77) без моделі. HOLOS_TEST_TRIE додатково перевіряє гібридний пріоритет.
    add_executable(test_lilstressor_golden test_lilstressor_golden.cpp)
    target_link_libraries(test_lilstressor_golden PRIVATE holos_core)
    add_test(NAME lilstressor_golden COMMAND test_lilstressor_golden
      "${CMAKE_CURRENT_SOURCE_DIR}/lilstressor_golden.tsv"
      "$ENV{HOLOS_TEST_LILSTRESSOR}"
      "$ENV{HOLOS_TEST_TRIE}")
    set_tests_properties(lilstressor_golden PROPERTIES SKIP_RETURN_CODE 77)
  endif()

  # Neural verbalizer golden (vs Python ONNX); skip (77) якщо моделі недоступні.
  if(HOLOS_WITH_VERBALIZER)
    add_executable(test_verbalizer_neural test_verbalizer_neural.cpp)
    target_link_libraries(test_verbalizer_neural PRIVATE holos_core)
    add_test(NAME verbalizer_neural_golden COMMAND test_verbalizer_neural
      "${CMAKE_CURRENT_SOURCE_DIR}/verbalizer_neural_golden.tsv"
      "${HOLOS_TEST_VERBALIZER_DIR}")
    set_tests_properties(verbalizer_neural_golden PROPERTIES SKIP_RETURN_CODE 77)

    # Gemma verbalizer: препроцесинг (без моделей) + golden (skip 77).
    add_executable(test_gemma_prep test_gemma_prep.cpp)
    target_link_libraries(test_gemma_prep PRIVATE holos_core)
    add_test(NAME gemma_prep COMMAND test_gemma_prep)

    add_executable(test_verbalizer_gemma test_verbalizer_gemma.cpp)
    target_link_libraries(test_verbalizer_gemma PRIVATE holos_core)
    add_test(NAME verbalizer_gemma_golden COMMAND test_verbalizer_gemma
      "${CMAKE_CURRENT_SOURCE_DIR}/gemma_verbalizer_golden.tsv"
      "${HOLOS_TEST_VERBALIZER_GEMMA_DIR}")
    set_tests_properties(verbalizer_gemma_golden PROPERTIES SKIP_RETURN_CODE 77)

    # lilnormalizer-uk: golden + перевірка вибору backend фабрикою (skip 77).
    add_executable(test_verbalizer_lil test_verbalizer_lil.cpp)
    target_link_libraries(test_verbalizer_lil PRIVATE holos_core)
    add_test(NAME verbalizer_lil_golden COMMAND test_verbalizer_lil
      "${CMAKE_CURRENT_SOURCE_DIR}/lil_verbalizer_golden.tsv"
      "${HOLOS_TEST_VERBALIZER_LIL_DIR}")
    set_tests_properties(verbalizer_lil_golden PROPERTIES SKIP_RETURN_CODE 77)
  endif()
endif()

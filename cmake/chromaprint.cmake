# Both the static desktop tools and Android library use the bundled FFT and resampler
function(dxx_add_chromaprint library_type config_dir)
    set(src "${chromaprint_SOURCE_DIR}/src")
    # The Android pin bundles KissFFT's real transform under tools, desktop beside kiss_fft.c
    set(fft "${src}/3rdparty/kissfft")
    if(EXISTS "${fft}/tools/kiss_fftr.c")
        set(real_fft "${fft}/tools/kiss_fftr.c")
    else()
        set(real_fft "${fft}/kiss_fftr.c")
    endif()
    add_library(
        chromaprint
        ${library_type}
        ${src}/chromaprint.cpp
        ${src}/audio_processor.cpp
        ${src}/chroma.cpp
        ${src}/chroma_filter.cpp
        ${src}/chroma_resampler.cpp
        ${src}/fft.cpp
        ${src}/fft_lib_kissfft.cpp
        ${src}/fingerprint_calculator.cpp
        ${src}/fingerprint_compressor.cpp
        ${src}/fingerprint_decompressor.cpp
        ${src}/fingerprint_matcher.cpp
        ${src}/fingerprinter.cpp
        ${src}/fingerprinter_configuration.cpp
        ${src}/image_builder.cpp
        ${src}/silence_remover.cpp
        ${src}/simhash.cpp
        ${src}/spectrum.cpp
        ${src}/utils/base64.cpp
        # KissFFT (bundled with Chromaprint)
        ${fft}/kiss_fft.c
        ${real_fft}
        # Bundled avresample (resampler from libav, included with Chromaprint)
        ${src}/avresample/resample2.c)
    target_include_directories(chromaprint PUBLIC ${src} PRIVATE ${config_dir} ${fft} ${fft}/tools)
    target_compile_definitions(chromaprint PRIVATE HAVE_CONFIG_H)
    if(MSVC)
        target_compile_options(chromaprint PRIVATE /w)
    else()
        target_compile_options(chromaprint PRIVATE -w)
    endif()
endfunction()

# librashader C headers - https://github.com/SnowflakePowered/librashader
# Only the headers are vendored. librashader itself is loaded at runtime through librashader_ld.h,
# so the emulator works without the library and gains shader support when librashader.dll /
# librashader.so / librashader.dylib is placed next to the executable or on the library search path.
add_library(librashader INTERFACE)
add_library(librashader::headers ALIAS librashader)

target_include_directories(librashader
    INTERFACE
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
)

# Host implementations compiled into kobalt_platform. The module check uses
# the same repository-relative paths for every product.
set(kobalt_platform_desktop
    src/hosts/desktop/display.cpp
    src/hosts/standalone/native_image.cpp)
set(kobalt_platform_standalone
    src/hosts/standalone/device-loopback.cpp
    src/hosts/standalone/native_image.cpp)
set(kobalt_platform_kobo
    src/hosts/kobo/common/loopback.cpp
    src/hosts/kobo/common/native_image.cpp)

FROM registry.fedoraproject.org/fedora:45
RUN dnf -y --setopt=install_weak_deps=False install gcc-c++ clang lld cmake ninja-build ccache python3 gdb binutils SDL2-devel mesa-libGL-devel mesa-libEGL-devel vulkan-loader-devel vulkan-headers glslang ffmpeg-free-devel && dnf clean all
RUN dnf -y install binutils-mips64-linux-gnu && dnf clean all

# SOD Integration in LightNVR

This document explains how SOD (an embedded computer vision & machine learning library) is integrated into LightNVR and how to build the project with or without SOD support.

## Overview

SOD provides embedded motion and object detection that runs inside LightNVR, with no external detection service. It is optional, and the current CMake target builds it as a shared library (`libsod.so`).

## Building Options

### Building with SOD (Default)

By default, LightNVR is built with SOD support. The CMake SOD target builds
`libsod.so` and LightNVR links against it. `SOD_DYNAMIC_LINK=ON` also enables the
installed RPATH and copies `libsod.so` into `build/lib`; `OFF` uses the default
build-tree linkage. Both modes compile the same shared-library target.

To build with SOD support:

```bash
# Using the standard build script (SOD is enabled by default)
./scripts/build.sh --release

# Or explicitly enable SOD
./scripts/build.sh --release --with-sod

# With installed RPATH and build/lib copy
./scripts/build.sh --release --with-sod --sod-dynamic

# Or manually
mkdir -p build
cd build
cmake -DCMAKE_BUILD_TYPE=Release -DENABLE_SOD=ON ..
make -j$(nproc)
```

### Building without SOD

You can also build LightNVR without SOD support. In this case:

1. SOD is not compiled into LightNVR
2. LightNVR is not linked against SOD
3. CNN SOD models report that SOD support is not enabled at compile time

Legacy RealNet model loading (`sod_realnet.c`) separately attempts to `dlopen("libsod.so")`;
installing a compatible `libsod.so` can make that legacy path available, but it does
not enable the CNN SOD detection system.

To build without SOD support:

```bash
# Using the standard build script with the --without-sod option
./scripts/build.sh --release --without-sod

# Or manually
mkdir -p build
cd build
cmake -DCMAKE_BUILD_TYPE=Release -DENABLE_SOD=OFF ..
make -j$(nproc)
```

## Runtime Behavior

### When Built with SOD

When LightNVR is built with SOD support:

- All SOD functionality is available
- Detection models that require SOD can be loaded and used

### When Built without SOD

When LightNVR is built without SOD support:

- CNN SOD detection is unavailable; models that require it cannot be loaded
- Legacy RealNet loading still probes `libsod.so` with `dlopen` and works if a compatible library is installed
- If `libsod.so` is missing, the legacy path is disabled but LightNVR still runs

## Installation Options

### Installing with SOD (Default)

By default, the installation script will install both LightNVR and the SOD library:

```bash
# Build with SOD support first
./scripts/build.sh --release

# Install with SOD support (default)
sudo ./scripts/install.sh

# Or explicitly specify SOD installation
sudo ./scripts/install.sh --with-sod
```

### Installing without SOD

You can also install LightNVR without the SOD library:

```bash
# Build without SOD support first
./scripts/build.sh --release --without-sod

# Install without SOD
sudo ./scripts/install.sh --without-sod
```

### Installing SOD Separately

If you build LightNVR without SOD support, you can still install SOD separately:

```bash
# Clone the repository
git clone https://github.com/opensensor/lightNVR.git
cd lightNVR

# Build just the SOD library
cmake -S src/sod -B build_sod
cmake --build build_sod -- -j$(nproc)

# Install the library and headers under /usr/local
sudo cmake --install build_sod
sudo ldconfig
```

Installing a compatible `libsod.so` enables the legacy RealNet `dlopen` loader for a build without SOD support. CNN `.sod` models still require `ENABLE_SOD` at compile time.

## Detection Models

The following detection model types are supported:

- SOD models (`.sod` extension)
- SOD RealNet models (`.realnet.sod` extension)
- TensorFlow Lite models (`.tflite` extension)

CNN SOD models require `ENABLE_SOD` at compile time. Legacy SOD RealNet models can also load through a dynamically available `libsod.so`.
TensorFlow Lite models run on the in-process LiteRT engine, which needs a build with `-DENABLE_LITERT=ON` and `[detection_engine] enabled = true` (see [Configuration](CONFIGURATION.md#in-process-litert-engine)). For larger models, an external detector such as light-object-detect is usually the better fit; see [Detection Engines](DETECTION_ENGINES.md).

## Unified Detection Interface

LightNVR now includes a unified detection interface that supports both RealNet and CNN model architectures. This allows you to use either model type with the same API, making it easy to switch between models based on your requirements.

For more information, see [SOD Unified Detection](internal/SOD_UNIFIED_DETECTION.md).

### Test program

`test_sod_unified` runs a RealNet or CNN model against a still image, detecting the model
type automatically. It is built with the test suite (`-DBUILD_TESTS=ON`) when SOD is enabled:

```bash
./test_sod_unified test.jpg face.realnet.sod output.jpg
./test_sod_unified test.jpg face_cnn.sod output.jpg
```

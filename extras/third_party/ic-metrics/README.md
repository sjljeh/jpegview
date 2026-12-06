# ic-metrics (vendored SSIMULACRA2 core)

- Upstream: https://github.com/Ludicon/ic-metrics
- Upstream commit: `1c7a7771b230c39c6b6ac73bd4f3b106fc81a3c7`
- Based on: Cloudinary SSIMULACRA 2 (https://github.com/cloudinary/ssimulacra2)
- License: BSD-3-Clause (see `LICENSE`)

## Local Portability Adjustments
1. `ic_shared.h`: guard `#define __attribute__(...)` with `&& !IC_CC_CLANG` so
   `clang-cl` intrinsic/system headers remain intact.
2. `ic_metrics.cpp`: gate the x64 AVX2+FMA path on `IC_CPU_X64 && defined(__AVX2__)`
   so baseline x64 builds without `/arch:AVX2` remain portable across all x64 CPUs.

// Golden-image comparison (design M3 exit: NVIDIA vs lavapipe agree within
// tolerance). usage: vx_image_compare a.png b.png <channel tolerance> <max bad fraction>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "io/image_io.h"

int main(int argc, char** argv) {
    if (argc != 5) {
        std::fprintf(stderr, "usage: %s a.png b.png tolerance maxBadFraction\n", argv[0]);
        return 2;
    }
    std::vector<uint8_t> a, b;
    uint32_t wa = 0, ha = 0, wb = 0, hb = 0;
    std::string error;
    if (!vx::io::readImage(argv[1], a, wa, ha, error) || !vx::io::readImage(argv[2], b, wb, hb, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    if (wa != wb || ha != hb) {
        std::fprintf(stderr, "size mismatch: %ux%u vs %ux%u\n", wa, ha, wb, hb);
        return 1;
    }
    const int tolerance = std::atoi(argv[3]);
    const double maxBad = std::atof(argv[4]);
    size_t bad = 0;
    int maxDiff = 0;
    for (size_t p = 0; p < static_cast<size_t>(wa) * ha; ++p) {
        int worst = 0;
        for (int c = 0; c < 3; ++c) worst = std::max(worst, std::abs(a[p * 4 + c] - b[p * 4 + c]));
        maxDiff = std::max(maxDiff, worst);
        if (worst > tolerance) ++bad;
    }
    const double fraction = static_cast<double>(bad) / (static_cast<double>(wa) * ha);
    std::printf("max channel diff %d, %zu pixels over %d (%.4f%%)\n", maxDiff, bad, tolerance,
                fraction * 100.0);
    return fraction <= maxBad ? 0 : 1;
}

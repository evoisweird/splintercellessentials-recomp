// sinf and cosf for the translated code. The system's differ in the last bit from one processor or version to
// another, which would let the two copies of a match drift apart. These use only plain double arithmetic, which
// gives the same bits on every 64-bit PC. Polynomials: fdlibm's (Sun Microsystems, freely usable).
// Compiled with -ffp-contract=off, see CMakeLists.txt.
#include <cmath>
namespace {
double sine(double x) {
    const double z = x * x;
    return x + x * z * (-1.66666666666666324348e-01 + z * (8.33333333332248946124e-03 + z * (-1.98412698298579493134e-04
         + z * (2.75573137070700676789e-06 + z * (-2.50507602534068634195e-08 + z * 1.58969099521155010221e-10)))));
}
double cosine(double x) {
    const double z = x * x;
    return 1.0 - 0.5 * z + z * z * (4.16666666666666019037e-02 + z * (-1.38888888888741095749e-03 + z * (2.48015872894767294178e-05
         + z * (-2.75573143513906633035e-07 + z * (2.08757232129817482790e-09 + z * -1.13596475577881948265e-11)))));
}
// The sine of a + quarters * 90 degrees
float turn(float a, int quarters) {
    double x = a;
    if (!(std::fabs(x) < 1e30)) return std::fabs(x) < 1e39 ? 0.0f : a - a;          // not a number for infinity
    if (std::fabs(x) > 1e6) x = std::fmod(x, 6.28318530717958647692);                // exact by definition
    const double n = std::floor(x * 0.636619772367581343076 + 0.5);
    const double rest = (x - n * 1.57079632673412561417e+00) - n * 6.07710050650619224932e-11;
    const int q = (static_cast<int>(static_cast<long long>(n) & 3) + quarters) & 3;
    const double v = q & 1 ? cosine(rest) : sine(rest);
    return static_cast<float>(q & 2 ? -v : v);
}
}
#define OURS extern "C" __attribute__((visibility("hidden")))
OURS float sinf(float a) noexcept { return a == 0.0f ? a : turn(a, 0); }
OURS float cosf(float a) noexcept { return turn(a, 1); }
OURS void sincosf(float a, float *s, float *c) noexcept { *s = a == 0.0f ? a : turn(a, 0); *c = turn(a, 1); }

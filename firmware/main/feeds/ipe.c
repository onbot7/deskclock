#include "ipe.h"

#include <math.h>

int ipe_mmi(float mag, double epi_km)
{
    const double h = 14.0, rt = 30.0;
    double m = mag, r = sqrt(epi_km * epi_km + h * h), lr = log10(r);
    double b = r > rt ? log10(r / rt) : 0.0;
    double v = 12.27 + 2.270 * (m - 6) + 0.1304 * (m - 6) * (m - 6) - 1.30 * lr - 0.0007070 * r +
               1.95 * b - 0.577 * m * lr;
    int i = (int)floor(v + 0.5);
    return i < 1 ? 1 : (i > 12 ? 12 : i);
}

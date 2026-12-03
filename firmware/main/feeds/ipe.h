#pragma once
/* Shaking intensity at a distance: Atkinson & Wald (2007) intensity
 * prediction equation, California coefficients, from "Did You Feel It?"
 * data. MMI = c1 + c2(M-6) + c3(M-6)^2 + c4 logR + c5 R + c6 B + c7 M logR,
 * R = sqrt(D^2 + h^2), B = max(0, log(R/Rt)). Rounded, clamped to I..XII. */
int ipe_mmi(float mag, double epi_km);

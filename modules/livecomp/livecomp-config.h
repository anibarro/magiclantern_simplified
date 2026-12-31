#ifndef LIVECOMP_CONFIG_H
#define LIVECOMP_CONFIG_H
#define LIVECOMP_BUILD_ID "LCM71 low-battery stop option"
#ifdef LC_HWX                /* make LC_HWX=1: research build, not the product */
#undef LIVECOMP_BUILD_ID
#define LIVECOMP_BUILD_ID "LCX13 hardware-merge lab"
#endif
#endif

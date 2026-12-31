#ifndef LIVECOMP_CONFIG_H
#define LIVECOMP_CONFIG_H
#define LIVECOMP_BUILD_ID "LCM73 v1.0"
#ifdef LC_HWX                /* make LC_HWX=1: research build, not the product */
#undef LIVECOMP_BUILD_ID
#define LIVECOMP_BUILD_ID "LCX18 hardware-merge lab"
#endif
#endif

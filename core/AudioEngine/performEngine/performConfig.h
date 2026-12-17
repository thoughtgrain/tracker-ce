#ifndef AUDIOENGINE_PERFORMENGINE_CONFIG_H_
#define AUDIOENGINE_PERFORMENGINE_CONFIG_H_

// The perform engine and Perform moves ship on Tracker+ and Mini first (plan §7). The Original's
// CPU headroom for them hasn't been measured, so its build doesn't compile them at all. Host
// builds (tests/perform-engine) get them so the DSP stays testable.
#if defined(PLATFORM_IMX) || !defined(__arm__)
#define FEATURE_PERFORM 1
#endif

#endif

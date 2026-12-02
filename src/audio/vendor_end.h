/**
 * @file audio/vendor_end.h
 * @brief Turns the warnings that vendor_begin.h turned off back on.
 */

#ifdef _WIN32
#undef AlphaBlend
#endif
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
